#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Prueba del programa del Z80 de la música grabada (md/port/musica.s80) con un Z80 imitado al ciclo.

Ensambla el programa con unas posiciones de prueba (cerca del final de un banco, para ver el cambio de banco y el
bucle enseguida), lo ejecuta con un YM2612 que solo tiene el temporizador A y el DAC, el registro de banco de la
ventana, el mapa de la ROM (ranuras 5-7) y una ROM de prueba (un byte distinto en cada posición), y hace de 68000:
órdenes de tocar y parar, el veto del bus (AVISO/ACK) dos veces por imagen y el mapa de las páginas.

Comprueba:
- que salen al DAC los bytes de la ROM en orden, desde la posición pedida, y que al final del bucle se sigue en su
  principio (ni bytes perdidos ni repetidos, salvo silencio si el anillo se vacía);
- que con el bus vedado (desde que el 68000 ve su AVISO en ACK hasta que lo quita) no se lee la ventana;
- la separación entre escrituras al DAC (ideal 134,4 ciclos), con una espera por lectura de la ventana dada;
- la cola de escrituras al FM (efectos): el 68000 deja --fm escrituras en cada imagen y tienen que llegar todas, en
  orden, sin que ninguna muestra vaya a otro registro que el DAC; se dice cuánto tardan.

uso: python -I z80_musica.py [--espera-bus 3] [--segundos 3] [--doble] [--sjasm RUTA]
"""
import argparse
import math
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
SJASM = ROOT.parent / "deps-md" / "sgdk" / "bin" / "sjasm.exe"
FUENTE = ROOT / "md" / "port" / "musica.s80"

PERIODO_TA = 8 * 1008 / 15          # ciclos del Z80 entre desbordamientos (8 muestras FM)


def ensamblar(sjasm, consts, doble=False):
    src = FUENTE.read_text(encoding="utf-8")
    if doble:                           # lo que hace el 68000 con las muestras de la tienda (musica.c, poner_trozo)
        src, n = re.subn(r"^(P_COP[123]: ld ix,COPIA)\b", r"\g<1>2", src, flags=re.M)
        assert n == 3
    for k, v in consts.items():
        src, n = re.subn(r"^(%s\s+equ\s+)\S+" % k, r"\g<1>%s" % v, src, flags=re.M)
        assert n == 1, k
    d = Path(tempfile.mkdtemp())
    (d / "m.s80").write_text(src, encoding="utf-8")
    r = subprocess.run([str(sjasm), "m.s80", "m.bin", "m.lst"], cwd=d, capture_output=True, text=True)
    if "Errors: 0" not in r.stdout:
        sys.exit(r.stdout + r.stderr)
    simb = {}
    for l in (d / "m.lst").read_text(encoding="latin-1").splitlines():
        m = re.match(r"^\s*\d+\s+([0-9A-F]{4})\s(?:(?:[0-9A-F]{2} ){0,4})\s*([A-Za-z_][A-Za-z0-9_]*):", l)
        if m:
            simb[m.group(2)] = int(m.group(1), 16)
    return (d / "m.bin").read_bytes(), simb


class Z80:
    """Lo justo para musica.s80 (las instrucciones que usa)."""

    def __init__(self, maq):
        self.m = maq
        self.r = dict(a=0, f=0, b=0, c=0, d=0, e=0, h=0, l=0)
        self.alt = dict(a=0, f=0, b=0, c=0, d=0, e=0, h=0, l=0)
        self.ix = self.iy = 0
        self.sp = 0
        self.pc = 0
        self.t = 0.0
        self.paradas = 0

    # banderas: S Z - H - P N C (solo se usan Z, C y S)
    def fl(self, v, c=None):
        f = self.r["f"] & 1 if c is None else (1 if c else 0)
        if v & 0x80: f |= 0x80
        if (v & 0xFF) == 0: f |= 0x40
        self.r["f"] = f

    def rd(self, a):
        return self.m.leer(a & 0xFFFF, self)

    def wr(self, a, v):
        self.m.escribir(a & 0xFFFF, v & 0xFF, self)

    def imm(self):
        v = self.rd(self.pc); self.pc = (self.pc + 1) & 0xFFFF; return v

    def imm16(self):
        lo = self.imm(); return lo | (self.imm() << 8)

    def par(self, p):
        r = self.r
        return {"bc": (r["b"] << 8) | r["c"], "de": (r["d"] << 8) | r["e"], "hl": (r["h"] << 8) | r["l"],
                "sp": self.sp, "af": (r["a"] << 8) | r["f"]}[p]

    def poner(self, p, v):
        r = self.r
        if p == "sp": self.sp = v & 0xFFFF; return
        hi, lo = {"bc": "bc", "de": "de", "hl": "hl", "af": "af"}[p]
        r[hi] = (v >> 8) & 0xFF; r[lo] = v & 0xFF

    def push(self, v):
        self.sp = (self.sp - 2) & 0xFFFF; self.wr(self.sp, v); self.wr(self.sp + 1, v >> 8)

    def pop(self):
        v = self.rd(self.sp) | (self.rd(self.sp + 1) << 8); self.sp = (self.sp + 2) & 0xFFFF; return v

    def cond(self, cc):
        f = self.r["f"]
        return [not (f & 0x40), bool(f & 0x40), not (f & 1), bool(f & 1)][cc]

    def paso(self):
        R = "bcdehl_a"
        r = self.r
        o = self.imm()
        if o in (0xDD, 0xFD):
            p = self.imm()
            ixn = "ix" if o == 0xDD else "iy"
            if p == 0x21: setattr(self, ixn, self.imm16()); return 14
            if p == 0x2A:
                a = self.imm16(); setattr(self, ixn, self.rd(a) | (self.rd(a + 1) << 8)); return 20
            if p == 0xE9: self.pc = getattr(self, ixn); return 8
            if p == 0x22:
                a = self.imm16(); v = getattr(self, ixn); self.wr(a, v); self.wr(a + 1, v >> 8); return 20
            if p == 0x36:
                d = self.imm(); d = d - 256 if d > 127 else d; n = self.imm()
                self.wr(getattr(self, ixn) + d, n); return 19
            if p in (0x7E, 0x71):     # ld a,(iy+d) / ld (iy+d),c
                d = self.imm(); d = d - 256 if d > 127 else d
                if p == 0x7E: self.r["a"] = self.rd(getattr(self, ixn) + d)
                else: self.wr(getattr(self, ixn) + d, self.r["c"])
                return 19
            if p == 0x23: setattr(self, ixn, (getattr(self, ixn) + 1) & 0xFFFF); return 10
            if p == 0x2C:             # inc iyl (sin tocar el byte alto)
                v = getattr(self, ixn); lo = (v + 1) & 0xFF
                setattr(self, ixn, (v & 0xFF00) | lo); self.fl(lo); return 8
            raise RuntimeError("DD/FD %02X en %04X" % (p, self.pc))
        if o == 0xCB:
            p = self.imm(); reg = "bcdehl_a"[p & 7]; bit = (p >> 3) & 7
            if reg == "_": raise RuntimeError("CB (hl)")
            if 0x80 <= p < 0xC0: r[reg] &= ~(1 << bit) & 0xFF; return 8
            if p >= 0xC0: r[reg] |= 1 << bit; return 8
            raise RuntimeError("CB %02X" % p)
        if o == 0xED:
            p = self.imm()
            if p == 0x44:
                v = (-r["a"]) & 0xFF; self.fl(v, r["a"] != 0); r["a"] = v; return 8
            raise RuntimeError("ED %02X" % p)
        if o == 0x00: return 4
        if o == 0xF3: return 4
        if o == 0x76: raise RuntimeError("halt")
        if 0x40 <= o <= 0x7F:
            s, d = o & 7, (o >> 3) & 7
            v = self.rd(self.par("hl")) if s == 6 else r[R[s]]
            if d == 6: self.wr(self.par("hl"), v)
            else: r[R[d]] = v
            return 7 if 6 in (s, d) else 4
        if 0x80 <= o <= 0xBF:
            s = o & 7; v = self.rd(self.par("hl")) if s == 6 else r[R[s]]
            self.alu((o >> 3) & 7, v); return 7 if s == 6 else 4
        if o in (0xC6, 0xD6, 0xE6, 0xEE, 0xF6, 0xFE):
            self.alu((o >> 3) & 7, self.imm()); return 7
        if (o & 0xC7) == 0x04:      # inc r
            d = (o >> 3) & 7
            if d == 6: raise RuntimeError("inc (hl)")
            v = (r[R[d]] + 1) & 0xFF; r[R[d]] = v; self.fl(v); return 4
        if (o & 0xC7) == 0x05:      # dec r
            d = (o >> 3) & 7
            v = (r[R[d]] - 1) & 0xFF; r[R[d]] = v; self.fl(v); return 4
        if (o & 0xC7) == 0x06:      # ld r,n
            d = (o >> 3) & 7; n = self.imm()
            if d == 6: self.wr(self.par("hl"), n); return 10
            r[R[d]] = n; return 7
        if o in (0x01, 0x11, 0x21, 0x31):
            self.poner(["bc", "de", "hl", "sp"][o >> 4], self.imm16()); return 10
        if o in (0x03, 0x13, 0x23, 0x0B, 0x1B, 0x2B):
            pr = ["bc", "de", "hl"][(o >> 4) & 3]
            self.poner(pr, self.par(pr) + (1 if o & 8 == 0 else -1)); return 6
        if o == 0x0A: r["a"] = self.rd(self.par("bc")); return 7
        if o == 0x1A: r["a"] = self.rd(self.par("de")); return 7
        if o == 0x02: self.wr(self.par("bc"), r["a"]); return 7
        if o == 0x12: self.wr(self.par("de"), r["a"]); return 7
        if o == 0x3A: r["a"] = self.rd(self.imm16()); return 13
        if o == 0x32: self.wr(self.imm16(), r["a"]); return 13
        if o == 0x2A:
            a = self.imm16(); self.poner("hl", self.rd(a) | (self.rd(a + 1) << 8)); return 16
        if o == 0x22:
            a = self.imm16(); v = self.par("hl"); self.wr(a, v); self.wr(a + 1, v >> 8); return 16
        if o == 0x0F:
            a = r["a"]; c = a & 1; r["a"] = ((a >> 1) | (c << 7)) & 0xFF; r["f"] = (r["f"] & 0xFE) | c; return 4
        if o == 0x07:
            a = r["a"]; c = a >> 7; r["a"] = ((a << 1) | c) & 0xFF; r["f"] = (r["f"] & 0xFE) | c; return 4
        if o == 0xD9:
            for k in "bcdehl": r[k], self.alt[k] = self.alt[k], r[k]
            return 4
        if o == 0x08:
            for k in "af": r[k], self.alt[k] = self.alt[k], r[k]
            return 4
        if o == 0x18:
            d = self.imm(); self.pc = (self.pc + (d - 256 if d > 127 else d)) & 0xFFFF; return 12
        if o in (0x20, 0x28, 0x30, 0x38):
            d = self.imm()
            if self.cond((o >> 3) & 3):
                self.pc = (self.pc + (d - 256 if d > 127 else d)) & 0xFFFF; return 12
            return 7
        if o == 0x10:
            d = self.imm(); r["b"] = (r["b"] - 1) & 0xFF
            if r["b"]:
                self.pc = (self.pc + (d - 256 if d > 127 else d)) & 0xFFFF; return 13
            return 8
        if o == 0xC3: self.pc = self.imm16(); return 10
        if o == 0xCD:
            a = self.imm16(); self.push(self.pc); self.pc = a; return 17
        if o in (0xC4, 0xCC, 0xD4, 0xDC):
            a = self.imm16()
            if self.cond((o >> 3) & 3):
                self.push(self.pc); self.pc = a; return 17
            return 10
        if o in (0xC2, 0xCA, 0xD2, 0xDA):
            a = self.imm16()
            if self.cond((o >> 3) & 3): self.pc = a
            return 10
        if o == 0xC9: self.pc = self.pop(); return 10
        if o in (0xC0, 0xC8, 0xD0, 0xD8):
            if self.cond((o >> 3) & 3):
                self.pc = self.pop(); return 11
            return 5
        if o in (0xC5, 0xD5, 0xE5, 0xF5):
            self.push(self.par(["bc", "de", "hl", "af"][(o >> 4) - 0xC])); return 11
        if o in (0xC1, 0xD1, 0xE1, 0xF1):
            self.poner(["bc", "de", "hl", "af"][(o >> 4) - 0xC], self.pop()); return 10
        raise RuntimeError("instrucción %02X en %04X" % (o, (self.pc - 1) & 0xFFFF))

    def alu(self, op, v):
        r = self.r; a = r["a"]
        if op == 0:
            s = a + v; r["a"] = s & 0xFF; self.fl(s, s > 0xFF)
        elif op == 2:
            s = a - v; r["a"] = s & 0xFF; self.fl(s, s < 0)
        elif op == 3:
            s = a - v - (r["f"] & 1); r["a"] = s & 0xFF; self.fl(s, s < 0)
        elif op == 4:
            r["a"] = a & v; self.fl(r["a"], False)
        elif op == 5:
            r["a"] = a ^ v; self.fl(r["a"], False)
        elif op == 6:
            r["a"] = a | v; self.fl(r["a"], False)
        elif op == 7:
            s = a - v; self.fl(s, s < 0)
        else:
            raise RuntimeError("alu %d" % op)


class Maquina:
    def __init__(self, ram, rom, espera_bus):
        self.ram = ram
        self.rom = rom
        self.espera_bus = espera_bus
        self.banco = 0              # registro de 9 bits de la ventana
        self.ranura = list(range(8))
        self.ym_dir = 0
        self.aviso_ta = False
        self.prox_ta = PERIODO_TA
        self.dac = []               # (ciclo, byte)
        self.lecturas_rom = []      # (ciclo, posición en el fichero)
        self.fm = []                # (ciclo, registro, valor): escrituras al FM que no son el DAC ni el temporizador
        self.extra = 0

    def leer(self, a, z):
        if a < 0x2000: return self.ram[a]
        if 0x4000 <= a < 0x4004:
            self.tic(z.t)
            return 1 if self.aviso_ta else 0
        if a >= 0x8000:
            dir68 = (self.banco << 15) | (a & 0x7FFF)
            slot = dir68 >> 19
            pos = (self.ranura[slot] << 19) | (dir68 & 0x7FFFF)
            self.lecturas_rom.append((z.t, pos))
            self.extra += self.espera_bus
            return self.rom[pos] if pos < len(self.rom) else 0xFF
        raise RuntimeError("lectura de %04X" % a)

    def escribir(self, a, v, z):
        if a < 0x2000: self.ram[a] = v; return
        if a in (0x4000, 0x4002): self.ym_dir = v + (0x100 if a == 0x4002 else 0); return
        if a in (0x4001, 0x4003):
            if self.ym_dir == 0x27 and v & 0x10:
                self.tic(z.t); self.aviso_ta = False
            elif self.ym_dir == 0x2A:
                self.dac.append((z.t, v))
            elif self.ym_dir != 0x27:
                self.fm.append((z.t, self.ym_dir, v))
            return
        if a == 0x6000:
            self.banco = (self.banco >> 1) | ((v & 1) << 8); return
        raise RuntimeError("escritura de %04X" % a)

    def tic(self, t):
        while t >= self.prox_ta:
            self.aviso_ta = True
            self.prox_ta += PERIODO_TA


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--espera-bus", type=float, default=3.0, help="ciclos de más por lectura de la ventana")
    ap.add_argument("--segundos", type=float, default=3.0)
    ap.add_argument("--parada", type=float, default=25.0, help="ciclos que el 68000 para al Z80 cada vez que pide el bus")
    ap.add_argument("--orden", type=int, default=1, choices=(1, 2), help="1 = desde el principio, 2 = desde el bucle")
    ap.add_argument("--veto-largo", type=float, default=0.0,
                    help="segundos de un veto largo a partir de 1 s (el anillo se vacía: silencio y sigue donde iba)")
    ap.add_argument("--fm", type=int, default=12, help="escrituras al FM que deja el 68000 en cada imagen")
    ap.add_argument("--doble", action="store_true", help="a media tasa: cada byte de la ROM sale dos veces (COPIA2)")
    ap.add_argument("--sjasm", default=str(SJASM))
    args = ap.parse_args()

    # ROM de prueba de 8 MB: byte = mezcla de la posición (que no se repita en mucho trecho)
    rom = bytearray(8 << 20)
    for i in range(0, len(rom), 4096):
        blk = bytes(((j * 2654435761) >> 13) & 0xFF for j in range(i, i + 4096))
        rom[i:i + 4096] = blk
    # Posiciones: la música desde $3F8000 (página 7, último banco antes de los 4 MB: cambia a la página 8, que hay que
    # mapear), bucle desde $3FC000 hasta $40C000 (cruza bancos y páginas), en múltiplos de 256.
    INI, NIV, FIN = 0x3F8000, 0x3FC000, 0x40C000
    def ba(p): return p >> 15, 0x8000 | (p & 0x7FFF)
    def fin_ba(p):  # la posición tras el último byte: el banco del último byte; dirección tras él (#0000 si acaba)
        b = (p - 1) >> 15; return b, (0x8000 + ((p - 1) & 0x7FFF) + 1) & 0xFFFF
    consts = {"INI_B": ba(INI)[0], "INI_A": "#%04X" % ba(INI)[1], "NIV_B": ba(NIV)[0], "NIV_A": "#%04X" % ba(NIV)[1],
              "FIN_B": fin_ba(FIN)[0], "FIN_A": "#%04X" % fin_ba(FIN)[1]}
    prog, simb = ensamblar(args.sjasm, consts, args.doble)
    ram = bytearray(0x2000)
    ram[:len(prog)] = prog
    VARS = 0x0D00
    for p in range(16): ram[VARS + 16 + p] = 0xFF
    m = Maquina(ram, rom, args.espera_bus)
    z = Z80(m)
    mapa = {5: 5, 6: 6, 7: 7}            # ranura -> página

    def poner_mapa(pags):
        for p in pags:
            if p < 5 or p in mapa.values():
                continue
            libre = [s for s in (5, 6, 7) if mapa[s] not in pags][0]
            ram[VARS + 16 + mapa[libre]] = 0xFF
            mapa[libre] = p
            m.ranura[libre] = p
            ram[VARS + 16 + p] = libre
    for s, p in mapa.items(): ram[VARS + 16 + p] = s
    for p in range(5): ram[VARS + 16 + p] = p

    def sig_pag(k):
        return (NIV >> 19) if k == ((FIN - 1) >> 19) else k + 1

    seq = 0
    prot = 0
    linea = 3546895 / 50 / 313           # ciclos del Z80 por línea (PAL)
    imagen = linea * 313
    t_fin = args.segundos * 3546895
    eventos = []                          # (ciclo, qué)
    # tocar desde el principio al poco; cada imagen: veto en la línea 183, se quita en la 260
    eventos.append((20000, "tocar"))
    largo = (3546895.0, 3546895.0 * (1 + args.veto_largo)) if args.veto_largo else None
    k = 0
    while k * imagen < t_fin:
        for t, q in ((k * imagen + 183 * linea, "vedar"), (k * imagen + 260 * linea, "quitar")):
            if not largo or not (largo[0] - imagen <= t <= largo[1] + imagen):
                eventos.append((t, q))
        k += 1
    if largo:
        eventos += [(largo[0], "vedar"), (largo[1], "quitar")]
    eventos.sort()
    ei = 0
    veto_desde = None
    vetos = []                            # (desde que el 68000 ve ACK, hasta que lo quita)
    esperando_ack = None
    FMCOLA = 0x0E00
    fm_esc = 0                            # entrada siguiente que escribe el 68000
    fm_n = 0                              # escrituras puestas en la cola
    fm_puestas = []                       # (ciclo, registro, valor)
    fm_llena = 0
    while z.t < t_fin:
        while ei < len(eventos) and eventos[ei][0] <= z.t:
            _, q = eventos[ei]; ei += 1
            z.t += args.parada            # el bus pedido un rato (el Z80 parado)
            z.paradas += 1
            if q == "quitar" and args.fm and z.t > 40000:
                # en la misma petición del bus que musica_imagen: mirar el hueco de la última y, por entrada, valor
                # y registro (move.b (a1)+,(a0)+: unos 5,5 ciclos del Z80 cada uno)
                nfm = args.fm
                z.t += 5 + 11 * nfm
                for _ in range(nfm):
                    if ram[FMCOLA + fm_esc]:
                        fm_llena += 1
                        break
                    reg, val = 0x30 + fm_n % 0x80, fm_n & 0xFF
                    ram[FMCOLA + fm_esc + 1] = val
                    ram[FMCOLA + fm_esc] = reg
                    fm_esc = (fm_esc + 2) & 0xFF
                    fm_puestas.append((z.t, reg, val))
                    fm_n += 1
            if q == "tocar":
                pag = (INI if args.orden == 1 else NIV) >> 19
                poner_mapa([pag, sig_pag(pag)])
                ram[VARS + 1] = args.orden
                seq = (seq + 1) & 0x0F
            elif q == "vedar":
                prot = 1
                esperando_ack = (seq << 4) | 1
            elif q == "quitar":
                prot = 0
                if veto_desde is not None:
                    vetos.append((veto_desde, z.t))
                veto_desde = None
                esperando_ack = None
                k_pag = ram[VARS + 3] >> 4
                poner_mapa([k_pag, sig_pag(k_pag)])
            ram[VARS + 0] = (seq << 4) | prot
        if esperando_ack is not None and ram[VARS + 2] == esperando_ack:
            veto_desde = z.t
            esperando_ack = None
        m.extra = 0
        c = z.paso()
        z.t += c + m.extra
    # Comprobaciones
    dac = m.dac
    # bytes esperados: desde INI hasta FIN, luego desde NIV...
    esperado = []
    p = INI if args.orden == 1 else NIV
    while len(esperado) < len(dac) + 10:
        esperado.extend([rom[p]] * (2 if args.doble else 1)); p += 1
        if p == FIN: p = NIV
    # el principio es silencio (#80) hasta que el anillo tiene 8 páginas
    vals = [v for _, v in dac]
    i0 = 0
    while i0 < len(vals) and vals[i0] == 0x80 and vals[i0:i0 + 8] != bytes(esperado[:8]):
        i0 += 1
    bien = 0
    j = 0
    mal = None
    intercalado = 0
    for v in vals[i0:]:
        if v == esperado[j]:
            bien += 1; j += 1
        elif v == 0x80 and args.veto_largo:
            intercalado += 1
        else:
            mal = (i0 + bien, v, esperado[j]); break
    print("DAC: %d escrituras; silencio al principio %d; luego %d bytes en orden%s" % (
        len(vals), i0, bien, "" if mal is None else " y el primero distinto en la escritura %d (%02X, esperaba %02X)" % mal))
    if args.veto_largo:
        print("silencio intercalado (veto largo): %d bytes (%.0f ms)" % (intercalado, intercalado / 26.39))
    print("vueltas del bucle: %.2f (bucle de %d bytes)" % (max(0, bien - (FIN - INI)) / (FIN - NIV), FIN - NIV))
    # cola del FM
    if args.fm:
        recibidas = [(r, v) for _, r, v in m.fm if r < 0x100 and r not in (0x2B, 0x24, 0x25)]
        tr = [t for t, r, v in m.fm if r < 0x100 and r not in (0x2B, 0x24, 0x25)]
        puestas = [(r, v) for _, r, v in fm_puestas]
        n = min(len(recibidas), len(puestas))
        orden = recibidas[:n] == puestas[:n]
        lat = sorted((tr[i] - fm_puestas[i][0]) / 3546.895 for i in range(n))
        print("FM: %d puestas, %d hechas (%s), cola llena %d veces; tardanza media %.2f ms, máxima %.2f ms" % (
            len(puestas), len(recibidas), "en orden" if orden else "DESORDENADAS", fm_llena,
            sum(lat) / max(1, len(lat)), lat[-1] if lat else 0))
        if lat:
            print("  tardanza: percentil 50 %.2f ms, 90 %.2f, 99 %.2f; más de 20 ms: %d (la primera puesta en el ciclo %d)" % (
                lat[len(lat) // 2], lat[len(lat) * 9 // 10], lat[len(lat) * 99 // 100], sum(1 for x in lat if x > 20),
                fm_puestas[0][0]))
    # lecturas de la ventana con el bus vedado
    malas = sum(1 for t, _ in m.lecturas_rom for a, b in vetos if a <= t < b)
    print("lecturas de la ROM con el bus vedado: %d (de %d; %d vetos)" % (malas, len(m.lecturas_rom), len(vetos)))
    # separación
    ts = [t for t, _ in dac[i0 + 100:]]
    d = [b - a for a, b in zip(ts, ts[1:])]
    if d:
        from collections import Counter
        hist = Counter(round(x) for x in d)
        media = (ts[-1] - ts[0]) / (len(ts) - 1)
        print("separación: media %.3f ciclos (ideal 134.4), mínima %d, máxima %d" % (media, min(d), max(d)))
        print("  las más frecuentes:", ", ".join("%d: %d" % kv for kv in sorted(hist.most_common(8))))
        lejos = sum(1 for x in d if abs(x - 134.4) > 12)
        print("  a más de 12 ciclos de 134,4: %d de %d (%.3f %%)" % (lejos, len(d), 100 * lejos / len(d)))
        # error de fase respecto a una rejilla ideal (la media)
        err = [t - (ts[0] + k * 134.4) for k, t in enumerate(ts)]
        e0 = sum(err) / len(err)
        desv = (sum((e - e0) ** 2 for e in err) / len(err)) ** 0.5
        print("  desviación de la rejilla ideal: %.1f ciclos (típica)" % desv)
        # Lo que se oye: el YM2612 saca el DAC una vez por muestra de FM (67,2 ciclos del Z80, la rejilla del timer
        # A), en un instante fijo pero desconocido de ella (fase f). Cada muestra nuestra debe durar 2 ranuras; si una
        # escritura cae al otro lado del instante de salida, una muestra dura 1 y la vecina 3 (o se pierde una).
        RAN = PERIODO_TA / 8
        malas_f = []
        for f in range(0, 68, 2):
            ran = [math.ceil((t - f) / RAN) for t in ts]
            malas_f.append(sum(1 for a, b in zip(ran, ran[1:]) if b - a != 2) / (len(ran) - 1))
        print("  muestras que no duran 2 ranuras del YM: peor fase %.3f %%, media %.3f %%, mejor %.3f %%" % (
            100 * max(malas_f), 100 * sum(malas_f) / len(malas_f), 100 * min(malas_f)))
        # Fase según Nuked-OPN2 (el YM toma el DAC 14 ciclos tras el aviso; la escritura llega unos 4 después de
        # empezar a contar y este imitador cuenta desde el principio de la instrucción, unos 6 antes): f = 4.
        nuk = []
        for f in (0, 4, 8):
            ran = [math.ceil((t - f) / RAN) for t in ts]
            nuk.append(100 * sum(1 for a, b in zip(ran, ran[1:]) if b - a != 2) / (len(ran) - 1))
        print("  con la fase de Nuked-OPN2 (f = 4; y 0 / 8 por si acaso): %.3f %% (%.3f / %.3f)" % (nuk[1], nuk[0], nuk[2]))


if __name__ == "__main__":
    main()
