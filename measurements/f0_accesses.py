#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fase 0: accesos estáticos a memoria del código del juego.

Descubre el código igual que el recompilador (semillas + saltos + barrido + punteros) en la imagen residente y en los
6 módulos de disco 2, y anota cada operando de dirección absoluta (abs.w / abs.l), relativo al PC, y cada dirección
que se toma con lea/pea o un inmediato que cae en la memoria del Amiga. Clasifica lecturas, escrituras y "dirección
tomada" por zona de memoria.

No guarda datos del juego: solo direcciones y recuentos (salida en measurements/output/, ignorada por git).

uso: python -I measurements/f0_accesses.py --assets ../build/recompdata/assets [--out measurements/output]
"""
import argparse
import collections
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools", "recomp"))
import recomp  # noqa: E402

# Operaciones que solo leen su destino (o ninguno).
READ_ONLY_DST = {"cmp", "cmpi", "cmpa", "cmpm", "tst", "btst", "chk", "jmp", "jsr", "lea", "pea"}
CHIP_END = 0x80000

# Zonas del mapa de memoria del Amiga (Enhanced Recomp, docs/re-notes/memory-map.md).
ZONES = [
    (0x000000, 0x000400, "vectores"),
    (0x000400, 0x009658, "codigo+vars residentes"),
    (0x009658, 0x019F9E, "datos residentes"),
    (0x019F9E, 0x01BB80, "motor de sonido"),
    (0x01BB80, 0x01C400, "muestras (cabeceras)"),
    (0x01C400, 0x03FC00, "graficos"),
    (0x03FC00, 0x044000, "tablas/pila"),
    (0x044000, 0x054E00, "pantallas/buffers"),
    (0x054E00, 0x080000, "modulo de nivel"),
    (0x0BFD000, 0x0BFF000, "CIA"),
    (0x0DFF000, 0x0DFF200, "custom"),
]


def zone(a):
    for lo, hi, name in ZONES:
        if lo <= a < hi:
            return name
    return "otra"


def operands(ins):
    """(ea, escrito?) de los operandos de memoria de una instrucción decodificada por m68kdec."""
    out = []
    op = ins.op
    if ins.src is not None:
        out.append((ins.src, False))
    if ins.dst is not None:
        out.append((ins.dst, op not in READ_ONLY_DST))
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True)
    ap.add_argument("--out", default=os.path.join(HERE, "output"))
    args = ap.parse_args()

    imgs = recomp.load_images(args.assets)
    names = [m for m in recomp.MODULES if m in imgs and m != "intro"]
    seed_file = os.path.join(HERE, "..", "tools", "recomp", "seeds",
                             "1ca85d734896572f954c156085846032c3efb8b7.txt")
    seeds = recomp.collect_seeds(imgs, "disk", seed_file)
    modules = {}
    for name in names:
        resident = modules["game"].code if name.startswith("level") else ()
        modules[name] = recomp.Module(imgs[name], resident)
        modules[name].reach(seeds[name])
    for name in names:
        modules[name].sweep()
    for name in names:
        others = [imgs[name]] if name == "game" else [imgs[name], imgs["game"]]
        modules[name].pointers(others)

    report = {}
    for name in names:
        mod, img = modules[name], imgs[name]
        reads, writes, taken, pcrel_w = collections.Counter(), collections.Counter(), collections.Counter(), []
        insn_bytes = 0
        for pc in sorted(mod.code):
            d, _ = mod.code[pc]
            insn_bytes += d.length
            ins = recomp.decode_operands(img, pc, d.length)
            for ea, written in operands(ins):
                if ea.kind in ("absw", "absl"):
                    a = ea.val & 0xFFFFFF
                    if ins.op in ("lea", "pea"):
                        taken[a] += 1
                    elif ins.op in ("jmp", "jsr"):
                        pass
                    elif written:
                        writes[a] += 1
                    else:
                        reads[a] += 1
                elif ea.kind in ("pcd", "pcx"):
                    if ins.op in ("lea", "pea"):
                        taken[ea.val] += 1
                    elif written:
                        pcrel_w.append(pc)  # imposible en 68000; aviso si aparece
                    else:
                        reads[ea.val] += 1
                elif ea.kind == "imm" and ins.size == 4 and 0x400 <= ea.val < CHIP_END:
                    taken[ea.val] += 1  # posible puntero en un inmediato (move.l #x,...)

        def by_zone(c):
            z = collections.Counter()
            for a in c:
                z[zone(a)] += 1
            return dict(z)

        report[name] = {
            "instrucciones": len(mod.code),
            "bytes_de_codigo": insn_bytes,
            "dir_escritas": len(writes),
            "dir_leidas": len(reads),
            "dir_tomadas": len(taken),
            "escritas_por_zona": by_zone(writes),
            "leidas_por_zona": by_zone(reads),
            "tomadas_por_zona": by_zone(taken),
            "escritas": sorted("%06x" % a for a in writes),
            "tomadas": sorted("%06x" % a for a in taken),
            "pcrel_escritura": ["%06x" % a for a in pcrel_w],
        }
        r = report[name]
        print("%-7s %5d instr, %6d B de código | escribe %4d dir, lee %4d, toma %4d" % (
            name, r["instrucciones"], r["bytes_de_codigo"], r["dir_escritas"], r["dir_leidas"], r["dir_tomadas"]))
        for k in ("escritas_por_zona", "tomadas_por_zona"):
            print("        %s: %s" % (k, ", ".join("%s=%d" % kv for kv in sorted(r[k].items()))))

    os.makedirs(args.out, exist_ok=True)
    with open(os.path.join(args.out, "f0_accesses.json"), "w", newline="\n") as f:
        json.dump(report, f, indent=1)


if __name__ == "__main__":
    main()
