#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compara el juego reubicado (banco.exe --modo md) con el original (--modo amiga) partida a partida.

Ejecuta las dos versiones con el mismo guion, vuelca la "vista Amiga" de la memoria cada N frames y compara lo que el
juego guarda en RAM: variables bajas, islas del residente, bloque de objetos, mapa de trabajo y las islas del módulo
cargado (sin las zonas que solo guardan píxeles: estrellas, copia del marcador). Un puntero cuenta como igual si, deshecha la reubicación, apunta al mismo sitio. No se comparan la pila
(los huecos por debajo del puntero de pila dependen de en qué instrucción cae cada interrupción), el motor de sonido
(se sustituirá), el búfer del sector 0 ni las pantallas.

uso: python -I herramientas/banco68k/comparar.py [--cada N] [--frames F] [--tmp DIR] partida [partida...]
     (partidas de ../Xenon2-Enhanced-Recomp/tests/replays, sin .txt; "todas" = todas)
Necesita out/banco68k/banco.exe y out/md/{rom_banco.bin,mapa_banco.txt,informe_reubicacion.txt}.
"""
import argparse
import os
import re
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
EXE = ROOT / "out" / "banco68k" / "banco.exe"
ASSETS = ROOT.parent / "build" / "recompdata" / "assets"
REPLAYS = ROOT.parent / "Xenon2-Enhanced-Recomp" / "tests" / "replays"
MD = ROOT / "out" / "md"
SECTOR_MOD = {11: "level1", 250: "level2", 514: "level3", 799: "level4", 1154: "level5", 1476: "level6"}
SOUND = (0x19F9E, 0x1BB80)
STACK = (0x43400, 0x435FC)
# Tabla de estrellas (48 x 6 bytes, $22DA y $8552): solo se dibuja. Con velocidad negativa (fin del nivel 1) el
# original lee sus incrementos fuera de la tabla de $22B8, sobre el código de delante, que en la reubicación cambia.
STARS = (0x42FDC, 0x430FC)
# Copia de las líneas del marcador de la pantalla 2 ($95F4 guarda, $9618 devuelve a las dos pantallas): son píxeles.
# En el Amiga mezclan el marcador con lo que pintan los mensajes de menú; en la consola los mensajes aún no se pintan.
HUD_SAVE = (0x4FA, 0x9FA)
# Copia del mapa para el segundo jugador ($6F94 la llena al empezar el nivel, $6E70 la cambia en cada turno): en las
# partidas de un jugador no se lee nunca y la consola no la llena (el controlador la usa para sus escenas).
MAP_2P = (0x3BCAC, 0x3BCAC + 12000)
PIXELS = (MAP_2P, STARS, HUD_SAVE)
SECTOR_BUFFER = (0x49600, 0x49800)   # búfer de la comprobación del disco: antes de la primera lectura tiene basura
MOD_BASE = 0x54E00
SHOP_SECTOR = 1476
MAP_END = 0x80000
# Fin del nivel 5: el original pone $FFFF en la primera palabra de sus dos tablas de sucesos; la reubicación (que las
# tiene en ROM) cambia en su lugar los punteros de la cabecera (+$14, +$38) para que apunten al $FFFF del final.
SKIP = {1154: [(MOD_BASE + 0x14, MOD_BASE + 0x18), (MOD_BASE + 0x38, MOD_BASE + 0x3C)]}


class Mapa:
    def __init__(self, mapa, informe):
        self.tramos = []
        self.vistas = {}            # sector -> [(dst, dst_fin, amiga)] de las islas en RAM
        for line in Path(mapa).read_text(encoding="ascii").splitlines():
            w = line.split()
            if w and w[0] == "tramo":
                self.tramos.append(tuple(int(x, 16) for x in w[1:4]))
            elif w[:1] == ["carga"] and w[2] == "vista":
                lo, hi, dst = (int(x, 16) for x in w[3:6])
                if dst >= 0xFF0000:
                    self.vistas.setdefault(int(w[1]), []).append((dst, dst + hi - lo, lo))
        self.rom = {}
        for line in Path(informe).read_text(encoding="utf-8").splitlines():
            m = re.match(r"(level\d): en ROM \$([0-9A-F]+)-\$([0-9A-F]+)", line)
            if m:
                self.rom[m.group(1)] = (int(m.group(2), 16), int(m.group(3), 16))

    def unmap(self, v, sector):
        v = v & 0xFFFFFF
        for lo, hi, d in self.tramos:
            if d <= v < d + (hi - lo):
                return lo + v - d
        for d, e, a in self.vistas.get(sector, ()):
            if d <= v < e:
                return a + v - d
        for b, e in self.rom.values():
            if b <= v < e:
                return MOD_BASE + v - b
        return None

    def regions(self, sector, a=None, m=None):
        r = [(a, a + e - d) for d, e, a in self.vistas.get(sector, ())]
        for lo, hi, d in self.tramos:
            if (lo >= SOUND[0] and hi <= SOUND[1]) or (lo, hi) == SECTOR_BUFFER:
                continue
            if lo == MOD_BASE and sector == SHOP_SECTOR:      # la tienda no tiene cabecera: ahí hay código
                continue
            if hi == MAP_END:
                # mapa de trabajo: solo desde que el nivel lo ha copiado (cabecera +4 apunta a él); antes, en el
                # Amiga ahí está el final del módulo recién cargado
                wm = int.from_bytes(a[MOD_BASE + 4:MOD_BASE + 8], "big") & 0xFFFFFF if a is not None else 0
                wmd = int.from_bytes(m[MOD_BASE + 4:MOD_BASE + 8], "big") & 0xFFFFFF if m is not None else 0
                if sector == SHOP_SECTOR or not (lo <= wm < hi) or not (d <= wmd < d + (hi - lo)):
                    continue
                lo = wm
            for p0, p1 in PIXELS:
                if lo <= p0 and hi >= p1:
                    r.append((lo, p0))
                    lo = p1
            if lo < STACK[1] and hi > STACK[0]:
                if lo < STACK[0]:
                    r.append((lo, STACK[0]))
                continue
            r.append((lo, hi))
        return r


def compare(mp, a, m, sector):
    diffs = []
    skip = SKIP.get(sector, [])
    for lo, hi in mp.regions(sector, a, m):
        x = lo
        while x < hi:
            if a[x] == m[x] or any(s0 <= x < s1 for s0, s1 in skip):
                x += 1
                continue
            ok = False
            for base in (x & ~1, (x & ~1) - 2):
                va = int.from_bytes(a[base:base + 4], "big")
                vm = int.from_bytes(m[base:base + 4], "big")
                u = mp.unmap(vm, sector)
                if u is not None and u == va & 0xFFFFFF:
                    ok = True
                    x = base + 4
                    break
            if not ok:
                diffs.append(x)
                x += 1
    diffs.sort()
    groups = []
    for x in diffs:
        if groups and x <= groups[-1][1] + 4:
            groups[-1][1] = x
        else:
            groups.append([x, x])
    return groups


def loads_by_frame(log):
    out = []
    for line in Path(log).read_text(encoding="utf-8", errors="replace").splitlines():
        m = re.match(r"carga frame=(\d+) sector=(\d+)", line)
        if m and int(m.group(2)) in SECTOR_MOD:
            out.append((int(m.group(1)), int(m.group(2))))
    return out


def steps_of(stdout):
    m = re.search(r"pasos de lógica (\d+)", stdout)
    return int(m.group(1)) if m else -1


CONSOLA = None   # (rom, mapa, ciclos) con --consola: la ROM completa de Mega Drive con su controlador


def run(name, every, frames, tmp, mp):
    guion = REPLAYS / (name + ".txt")
    fr = list(range(every, frames, every))
    vol_a = ["--volcar-cada", "%d:%s" % (every, tmp / ("a_" + name))]
    vol_m = ["--volcar-cada", "%d:%s" % (every, tmp / ("m_" + name))]
    base = [str(EXE), "--assets", str(ASSETS), "--guion", str(guion), "--frames", str(frames)]
    la, lm = tmp / ("a_%s.log" % name), tmp / ("m_%s.log" % name)
    ra = subprocess.run(base + ["--modo", "amiga", "--registro", str(la)] + vol_a, capture_output=True, text=True,
                        encoding="utf-8", errors="replace")
    if CONSOLA:
        modo_m = ["--consola", "--rom", str(CONSOLA[0]), "--mapa", str(CONSOLA[1]), "--ciclos", str(CONSOLA[2]),
                  "--ganchos", str(CONSOLA[0].parent / "ganchos.txt")]
    else:
        modo_m = ["--modo", "md", "--rom", str(MD / "rom_banco.bin"), "--mapa", str(MD / "mapa_banco.txt")]
    rm = subprocess.run(base + modo_m + ["--registro", str(lm)] + vol_m, capture_output=True, text=True, encoding="utf-8",
                        errors="replace")
    sa, sm = steps_of(ra.stdout), steps_of(rm.stdout)
    errs = re.search(r"errores de acceso (\d+)", rm.stdout)
    loads = loads_by_frame(la)
    first = None
    for f in fr:
        pa, pm = tmp / ("a_%s_%d.bin" % (name, f)), tmp / ("m_%s_%d.bin" % (name, f))
        if not pa.exists():
            break
        if not pm.exists():
            if first is None:
                first = (f, [], b"", b"")
            break
        sector = None
        for lf, s in loads:
            if lf <= f:
                sector = s
        g = compare(mp, pa.read_bytes(), pm.read_bytes(), sector)
        a, m = pa.read_bytes(), pm.read_bytes()
        pa.unlink()
        pm.unlink()
        if g and first is None:
            first = (f, g, a, m)
    for f in fr:
        for p in (tmp / ("a_%s_%d.bin" % (name, f)), tmp / ("m_%s_%d.bin" % (name, f))):
            if p.exists():
                p.unlink()
    print("%-15s pasos amiga %5d md %5d  errores md %s  %s" % (
        name, sa, sm, errs.group(1) if errs else "?",
        "estado igual en %d volcados" % len(fr) if first is None else "primer estado distinto en el frame %d" % first[0]))
    if first:
        f, g, a, m = first
        for lo, hi in g[:12]:
            print("      $%06X-$%06X  amiga %s  md %s" % (lo, hi, a[lo:hi + 1][:12].hex(), m[lo:hi + 1][:12].hex()))
        if len(g) > 12:
            print("      ... %d zonas más" % (len(g) - 12))
    return first is None and sa == sm


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cada", type=int, default=100)
    ap.add_argument("--frames", type=int, default=6000)
    ap.add_argument("--tmp", default=None)
    ap.add_argument("--consola", action="store_true", help="comparar la ROM completa (out/md/x2md.bin)")
    ap.add_argument("--ciclos", type=int, default=454, help="ciclos de CPU por línea en --consola")
    ap.add_argument("--rom", default=None,
                    help="con --consola, otra ROM (p. ej. out/md_exacto/x2md.bin, de construir.py --exacto)")
    ap.add_argument("partidas", nargs="+")
    a = ap.parse_args()
    global CONSOLA, MD
    if a.consola:
        CONSOLA = (Path(a.rom) if a.rom else MD / "x2md.bin", MD / "consola" / "mapa_banco.txt", a.ciclos)
        MD = MD / "consola"
    names = a.partidas
    if names == ["todas"]:
        names = sorted(p.stem for p in REPLAYS.glob("*.txt"))
    tmp = Path(a.tmp) if a.tmp else Path(tempfile.mkdtemp(prefix="x2cmp_"))
    tmp.mkdir(parents=True, exist_ok=True)
    mp = Mapa(MD / "mapa_banco.txt", MD / "informe_reubicacion.txt")
    ok = sum(run(n, a.cada, a.frames, tmp, mp) for n in names)
    print("%d de %d partidas iguales" % (ok, len(names)))


if __name__ == "__main__":
    main()
