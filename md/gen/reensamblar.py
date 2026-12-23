#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reensamblado del juego para la Mega Drive (primer paso: ida y vuelta exacta).

Convierte la imagen residente y los módulos de disco 2 en fuente de GNU as: cada instrucción conserva sus bytes y su
tamaño, pero cada campo que es una dirección absoluta (abs.w, abs.l) o un inmediato largo que cae en la memoria del
Amiga sale como símbolo (A_xxxxxx / P_xxxxxx). Los símbolos se definen en mapa_<módulo>.inc; con el mapa identidad, el
ensamblado debe dar exactamente los bytes originales (--comprobar). Mover variables a la RAM de la Mega Drive o reubicar
un módulo será cambiar el mapa.

El fuente generado contiene el código del juego: se escribe solo en out/gen/ (ignorada por git), en el PC del jugador.

uso: python -I md/gen/reensamblar.py --assets DIR [--out out/gen] [--comprobar]
"""
import argparse
import collections
import json
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(ROOT / "herramientas" / "recomp"))
import m68kdec  # noqa: E402
import recomp  # noqa: E402

SEEDS = ROOT / "herramientas" / "recomp" / "seeds" / "1ca85d734896572f954c156085846032c3efb8b7.txt"
SGDK_BIN = Path(os.environ.get("X2MD_SGDK", ROOT.parent / "deps-md" / "sgdk")) / "bin"
CHIP_END = 0x80000

# ----------------------------------------------------------------------------------------------------------------
# Posición de cada campo de operando dentro de la instrucción: se intercepta la lectura de m68kdec.

_fields = {}
_orig_ea = m68kdec._ea


def _ea_spy(rd, mode, reg, size):
    start = rd.pc
    e = _orig_ea(rd, mode, reg, size)
    _fields[id(e)] = (start - rd.start, rd.pc - start)
    return e


m68kdec._ea = _ea_spy


def discover(imgs, names):
    seeds = recomp.collect_seeds(imgs, "disk", str(SEEDS))
    mods = {}
    for n in names:
        mods[n] = recomp.Module(imgs[n], mods["game"].code if n != "game" else ())
        mods[n].reach(seeds[n])
    for n in names:
        mods[n].sweep()
    for n in names:
        mods[n].pointers([imgs[n]] if n == "game" else [imgs[n], imgs["game"]])
    return mods


def fields_of(img, pc, length):
    """[(desplazamiento, bytes, valor, clase)] de los campos de dirección de la instrucción. clase: 'abs' (abs.w/abs.l),
    'imm' (inmediato largo en la memoria del Amiga: posible puntero), 'pcrel' (relativo al PC: solo se anota)."""
    _fields.clear()
    ins = recomp.decode_operands(img, pc, length)
    out = []
    for e in (ins.src, ins.dst):
        if e is None or id(e) not in _fields:
            continue
        off, n = _fields[id(e)]
        if e.kind == "absw":
            out.append((off, 2, e.val & 0xFFFFFF, "abs"))
        elif e.kind == "absl":
            out.append((off, 4, e.val & 0xFFFFFFFF, "abs"))
        elif e.kind == "imm" and n == 4 and 0x400 <= e.val < CHIP_END and ins.op not in ("andi", "ori", "eori"):
            out.append((off, 4, e.val, "imm"))
        elif e.kind in ("pcd", "pcx"):
            out.append((off, n, e.val, "pcrel"))
    return ins, out


def sym(value, cls):
    return ("A_%06X" if cls == "abs" else "P_%06X") % (value & 0xFFFFFF)


def generate(name, img, mod, out_dir):
    """Escribe <name>.s y mapa_<name>.inc (identidad). Devuelve estadísticas."""
    data = img.data
    lines = ["| %s: generado por md/gen/reensamblar.py a partir de la copia del jugador. No distribuir." % name,
             "    .include \"mapa_%s.inc\"" % name, "    .text"]
    symbols = {}
    stats = collections.Counter()
    pcrel = []
    a = img.base
    pending = []  # bytes de datos sueltos

    def flush():
        for i in range(0, len(pending), 16):
            lines.append("    .byte " + ",".join("0x%02X" % b for b in pending[i:i + 16]))
        pending.clear()

    while a < img.end:
        if a in mod.code:
            d, _ = mod.code[a]
            flush()
            ins, fl = fields_of(img, a, d.length)
            raw = data[a - img.base:a - img.base + d.length]
            covered = {}
            for off, n, val, cls in fl:
                if cls == "pcrel":
                    pcrel.append((a, val))
                    continue
                covered[off] = (n, val, cls)
            parts, o = [], 0
            while o < d.length:
                if o in covered:
                    n, val, cls = covered[o]
                    s = sym(val, cls)
                    symbols[s] = val
                    stats[cls + ("w" if n == 2 else "l")] += 1
                    parts.append(("    .word %s & 0xFFFF" % s) if n == 2 else ("    .long %s" % s))
                    o += n
                else:
                    parts.append("    .word 0x%04X" % ((raw[o] << 8) | raw[o + 1]))
                    o += 2
            lines.append("L_%06X:" % a)
            lines.extend(parts)
            stats["instr"] += 1
            a += d.length
        else:
            pending.append(data[a - img.base])
            a += 1
    flush()
    (out_dir / ("%s.s" % name)).write_text("\n".join(lines) + "\n", encoding="ascii", newline="\n")
    inc = ["| mapa identidad de %s (A_ = campo de direccion, P_ = inmediato que podria ser puntero)" % name]
    for s in sorted(symbols):
        inc.append("    .equ %s, 0x%X" % (s, symbols[s]))
    (out_dir / ("mapa_%s.inc" % name)).write_text("\n".join(inc) + "\n", encoding="ascii", newline="\n")
    stats["simbolos"] = len(symbols)
    stats["pcrel"] = len(pcrel)
    return stats, symbols, pcrel


def assemble_and_compare(name, img, out_dir):
    env = dict(os.environ, PATH=str(SGDK_BIN) + os.pathsep + os.environ.get("PATH", ""))
    obj, binf = out_dir / ("%s.o" % name), out_dir / ("%s.bin" % name)
    r = subprocess.run([str(SGDK_BIN / "as.exe"), "-m68000", "-I", str(out_dir), "-o", str(obj),
                        str(out_dir / ("%s.s" % name))], capture_output=True, text=True, env=env)
    if r.returncode:
        return "as falló: " + r.stderr[:2000]
    subprocess.run([str(SGDK_BIN / "objcopy.exe"), "-O", "binary", "-j", ".text", str(obj), str(binf)], check=True,
                   env=env)
    got = binf.read_bytes()
    if got == img.data:
        return "idéntico (%d bytes)" % len(got)
    n = min(len(got), len(img.data))
    first = next((i for i in range(n) if got[i] != img.data[i]), n)
    return "DISTINTO: %d frente a %d bytes, primera diferencia en $%X" % (len(got), len(img.data), img.base + first)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True)
    ap.add_argument("--out", default=str(ROOT / "out" / "gen"))
    ap.add_argument("--comprobar", action="store_true", help="ensamblar con el mapa identidad y comparar con el original")
    args = ap.parse_args()
    out_dir = Path(args.out)
    out_dir.mkdir(parents=True, exist_ok=True)
    imgs = recomp.load_images(args.assets)
    names = [m for m in recomp.MODULES if m in imgs and m != "intro"]
    mods = discover(imgs, names)
    resumen = {}
    for n in names:
        stats, symbols, pcrel = generate(n, imgs[n], mods[n], out_dir)
        line = "%-7s %5d instr, campos: abs.w %4d, abs.l %4d, imm %3d; %4d símbolos; %4d relativos al PC" % (
            n, stats["instr"], stats["absw"], stats["absl"], stats["imml"], stats["simbolos"], stats["pcrel"])
        if args.comprobar:
            line += " | " + assemble_and_compare(n, imgs[n], out_dir)
        print(line)
        resumen[n] = {"stats": dict(stats), "pcrel": ["%06X->%06X" % p for p in pcrel]}
    with open(out_dir / "resumen.json", "w", newline="\n") as f:
        json.dump(resumen, f, indent=1)


if __name__ == "__main__":
    main()
