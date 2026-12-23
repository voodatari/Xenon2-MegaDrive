#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Punteros en los datos del juego, medidos en ejecución.

Entrada: registros de lecturas de 32 bits de la CPU (copia de pruebas del port de PC con X2_PTRLOG: líneas
"dirección valor pc nivel", sin repetir). Una lectura cuenta como "de datos estáticos" si los 4 bytes leídos son los
originales de la imagen (residente o algún módulo de disco 2) en esa dirección; así se separa de la RAM que el juego
escribe y se sabe qué módulo estaba cargado.

Clasifica el valor leído (24 bits):
  - modulo: apunta dentro del propio módulo -> hay que reubicarlo con el módulo;
  - residente: apunta al código residente ($400-$9657) -> no cambia (el residente se queda en $400);
  - variable: apunta a RAM del juego (variables bajas, objetos/tablas $3BCAC-$435FF, mapa en uso) -> hay que remapearlo;
  - otro: número u otra cosa.

Y agrupa por instrucción lectora: así se ven las tablas (base, paso) que conviene recorrer enteras sin depender de
que las partidas hayan pasado por todas sus entradas.

Después compara con los candidatos estáticos: cada "largo" par de los datos del módulo que apunta a una dirección par
del módulo, quitando las zonas gráficas (fuentes de blit medidas con --gfx, ficheros "nivel pc canal inicio fin"), la
capa lejana ([$54E00], 15 360 B) y lo que solo se lee con bucles de copia en bloque (el mapa).

uso: python -I medicion/f1_punteros.py --assets DIR [--gfx DIR] REGISTRO.txt [...] [--json salida.json]
"""
import argparse
import collections
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "herramientas", "recomp"))
import recomp  # noqa: E402

MODULE_BASE, CHIP_END, RES_CODE_END = 0x54E00, 0x80000, 0x9658
RAM_RANGES = [(0x400, 0x1000), (0x3BCAC, 0x43600), (0x7C000, 0x80000)]


def kind(v, mod_end):
    a = v & 0xFFFFFF
    if MODULE_BASE <= a < mod_end:
        return "modulo"
    if any(lo <= a < hi for lo, hi in RAM_RANGES):
        return "variable"
    if 0x400 <= a < RES_CODE_END:
        return "residente"
    return "otro"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True)
    ap.add_argument("--json")
    ap.add_argument("--gfx", help="carpeta con los .src de fuentes de blit por nivel")
    ap.add_argument("logs", nargs="+")
    args = ap.parse_args()
    imgs = recomp.load_images(args.assets)
    names = [m for m in recomp.MODULES if m in imgs and m not in ("intro",)]

    def owners(addr, val):
        out = []
        for n in names:
            img = imgs[n]
            o = addr - img.base
            if 0 <= o and o + 4 <= len(img.data) and int.from_bytes(img.data[o:o + 4], "big") == val:
                out.append(n)
        return out

    def insn(pc):
        for n in names:
            if imgs[n].contains(pc):
                i = recomp.instruction(imgs[n], pc)
                if i:
                    return recomp.decode_operands(imgs[n], pc, i[0].length)
        return None

    copy_pcs, sound_pcs = set(), set()

    def is_copy(pc):
        i = insn(pc)
        return (i is not None and i.src is not None and i.dst is not None and i.src.kind in ("post", "pre", "ind")
                and i.dst.kind in ("post", "pre"))

    reads = set()
    for p in args.logs:
        for line in open(p):
            a, v, pc, lv = line.split()
            reads.add((int(a, 16), int(v, 16), int(pc, 16)))

    per = {n: collections.defaultdict(set) for n in names}  # módulo -> clase -> direcciones
    by_pc = collections.defaultdict(set)
    ambiguous = 0
    pcs = {pc for _, _, pc in reads}
    copy_pcs = {pc for pc in pcs if is_copy(pc)}
    sound_pcs = {pc for pc in pcs if 0x19F9E <= pc < 0x1BB80}
    bulk = collections.defaultdict(set)  # módulo -> direcciones leídas por copias en bloque
    for a, v, pc in reads:
        own = owners(a, v)
        if own and pc in copy_pcs:
            for n in own:
                bulk[n].add(a)
            continue
        if pc in sound_pcs:
            continue
        if not own:
            continue  # RAM escrita por el juego
        if len(own) > 1:
            own = [o for o in own if o != "game"] or own
        if len(own) > 1:
            ambiguous += 1  # mismos bytes en varios módulos (cabeceras parecidas): se cuenta en todos
        for n in own:
            k = kind(v, imgs[n].end if n != "game" else 0)
            per[n][k].add(a)
            if k in ("modulo", "variable"):
                by_pc[(n, pc)].add(a)
    print("lecturas largas distintas: %d (ambiguas entre módulos: %d)" % (len(reads), ambiguous))
    print("%-7s %8s %8s %10s %8s" % ("imagen", "modulo", "variable", "residente", "otro"))
    for n in names:
        print("%-7s %8d %8d %10d %8d" % (n, len(per[n]["modulo"]), len(per[n]["variable"]),
                                          len(per[n]["residente"]), len(per[n]["otro"])))
    print()
    print("instrucciones que leen punteros a módulo/variables (imagen, pc: nº direcciones, rango, pasos):")
    rows = []
    for (n, pc), addrs in sorted(by_pc.items(), key=lambda kv: -len(kv[1])):
        s = sorted(addrs)
        steps = collections.Counter(b - a for a, b in zip(s, s[1:]))
        rows.append((n, pc, len(s), s[0], s[-1], steps.most_common(3)))
    for n, pc, cnt, lo, hi, st in rows[:40]:
        print("  %-7s $%06X: %4d  $%06X-$%06X  %s" % (n, pc, cnt, lo, hi, ", ".join("%d×%d" % kv for kv in st)))
    print("  (%d instrucciones en total)" % len(rows))
    print()
    print("copias en bloque descartadas: %d instrucciones; motor de sonido: %d" % (len(copy_pcs), len(sound_pcs)))
    gfx = collections.defaultdict(list)
    if args.gfx:
        for fn in os.listdir(args.gfx):
            if fn.endswith(".src"):
                for line in open(os.path.join(args.gfx, fn)):
                    lv, pc, ch, lo, hi = line.split()
                    gfx[int(lv)].append((int(lo, 16), int(hi, 16)))
    cand = {}
    print("%-7s %10s %10s %12s %12s %12s" % ("módulo", "datos(B)", "excluidos", "estáticos", "dinámicos", "din_no_est"))
    for idx, n in enumerate(names):
        if n == "game":
            continue
        img = imgs[n]
        code = set()
        lvl = idx  # level1 -> 1 ... level6 -> 6
        mods_code = recomp.Module(img)
        excl = bytearray(len(img.data))
        for lo, hi in gfx.get(lvl, []):
            for a in range(max(lo, img.base), min(hi, img.end)):
                excl[a - img.base] = 1
        far = int.from_bytes(img.data[0:4], "big") & 0xFFFFFF
        if img.base <= far < img.end and n != "level6":
            for a in range(far, min(far + 15360, img.end)):
                excl[a - img.base] = 1
        for a in bulk.get(n, ()):
            for k in range(4):
                if a + k < img.end:
                    excl[a + k - img.base] = 1
        st = set()
        for o in range(0, len(img.data) - 3, 2):
            if excl[o] or excl[o + 3]:
                continue
            v = int.from_bytes(img.data[o:o + 4], "big")
            if img.base <= v < img.end and not v & 1:
                st.add(img.base + o)
        dyn = per[n]["modulo"]
        cand[n] = {"estaticos": sorted(st), "dinamicos": sorted(dyn)}
        print("%-7s %10d %10d %12d %12d %12d" % (n, len(img.data), sum(excl), len(st), len(dyn), len(dyn - st)))
    if args.json:
        with open(args.json, "w", newline="\n") as f:
            json.dump({"clases": {n: {k: sorted("%06X" % a for a in v) for k, v in per[n].items()} for n in names},
                       "candidatos": {n: {k: ["%06X" % a for a in v] for k, v in c.items()} for n, c in cand.items()}},
                      f)


if __name__ == "__main__":
    main()
