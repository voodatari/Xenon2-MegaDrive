#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Fase 0: ¿caben los gráficos de cada nivel en el VDP?

Entradas (todas locales, salidas de la copia de pruebas del port de PC; nada se guarda en el repo):
  - volcado de la chip RAM durante el nivel (X2_DUMPAT): el mapa de tiles en uso está en [$54E04] (12 000-12 360 B);
  - el módulo del nivel (disc2.bin): gráficos de tiles en [$54E08] del módulo;
  - registro de dibujo por paso (X2_STEP_LOG con --modern interp): blits de la capa lejana y de los objetos.

Mide:
  1. Tiles del mapa completo: tiles de 16x16 distintos, celdas de 8x8 distintas (también con volteo H/V, como permite
     el VDP), celdas con color 0 opaco (necesitan una entrada de paleta aparte) y colores por celda.
  2. Capa lejana: altura del mapa de bits de 2 planos que copia $1832/$185A y celdas de 8x8 distintas.
  3. Objetos: tamaños, fotogramas gráficos distintos, sprites del VDP por imagen y por línea si cada objeto fuera
     sprites (máx. 32x32 cada uno; límites H40: 80 por imagen, 20 por línea, 320 px de sprite por línea).

uso: python -I medicion/f0_graficos.py --assets DIR --level N --ram VOLCADO --steps REGISTRO
"""
import argparse
import collections
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "herramientas", "recomp"))
import recomp  # noqa: E402

MODULE_BASE = 0x54E00


def be16(b, o):
    return (b[o] << 8) | b[o + 1]


def be32(b, o):
    return int.from_bytes(b[o:o + 4], "big")


def tile_pixels(mod, gfx, tid):
    """16x16 índices de color (0-15), o 16 = transparente (máscara 0); 17 marca color 0 opaco en tiles con máscara."""
    px = [[0] * 16 for _ in range(16)]
    if tid > 0:  # opaco: 16 filas x 4 planos x 1 palabra, intercalado
        base = gfx + 2 * tid - MODULE_BASE
        for y in range(16):
            planes = [be16(mod, base + (y * 4 + p) * 2) for p in range(4)]
            for x in range(16):
                bit = 15 - x
                px[y][x] = sum(((planes[p] >> bit) & 1) << p for p in range(4))
    else:  # con máscara: 16 filas x (máscara + 4 planos)
        base = gfx + 2 * (tid & 0x7FFF) - MODULE_BASE
        for y in range(16):
            words = [be16(mod, base + (y * 5 + k) * 2) for k in range(5)]
            for x in range(16):
                bit = 15 - x
                if not (words[0] >> bit) & 1:
                    px[y][x] = 16
                else:
                    c = sum(((words[1 + p] >> bit) & 1) << p for p in range(4))
                    px[y][x] = 17 if c == 0 else c
    return px


def cells_of(px, w, h):
    out = []
    for cy in range(0, h, 8):
        for cx in range(0, w, 8):
            out.append(tuple(tuple(px[cy + y][cx + x] for x in range(8)) for y in range(8)))
    return out


def canon(cell):
    v = [cell, tuple(r[::-1] for r in cell), cell[::-1], tuple(r[::-1] for r in cell[::-1])]
    return min(v)


def measure_map(mod, ram):
    mp = be32(ram, 0x54E04) & 0xFFFFFF
    gfx = be32(mod, 8) & 0xFFFFFF
    size = 0x80000 - mp
    ids = [int.from_bytes(ram[mp + 2 * i:mp + 2 * i + 2], "big", signed=True) for i in range(size // 2)]
    rows = len(ids) // 20
    distinct = sorted({t for t in ids if t != 0})
    cells, cells_flip, opaque0, colors = set(), set(), 0, collections.Counter()
    for t in distinct:
        for c in cells_of(tile_pixels(mod, gfx, t), 16, 16):
            cells.add(c)
            cells_flip.add(canon(c))
    for c in cells_flip:
        flat = [p for r in c for p in r]
        if 17 in flat:
            opaque0 += 1
        colors[len({p for p in flat if p < 16 or p == 17})] += 1
    masked = sum(1 for t in distinct if t < 0)
    return {"mapa": "$%X" % mp, "filas": rows, "graficos": "$%X" % gfx, "tiles16": len(distinct),
            "con_mascara": masked, "celdas8": len(cells), "celdas8_volteo": len(cells_flip),
            "celdas_color0_opaco": opaque0,
            "vacias": sum(1 for t in ids if t == 0), "casillas": len(ids)}


BOB_PCS = range(0x1280, 0x1500)  # blit_bob_* ($128E/$129A, $1368, $1438): candidatos a sprites del VDP


def parse_steps(path, level):
    """Por paso del nivel `level` ($E04, marcado con líneas "L fotograma nivel"): blits (pc, caller, obj, w, h, apt,
    bpt, y, x, lwm)."""
    step, steps, cur = None, [], None
    with open(path) as f:
        for line in f:
            if line.startswith("L "):
                cur = int(line.split()[2])
            elif line.startswith("S "):
                step = []
                if cur == level:
                    steps.append(step)
            elif line.startswith("B ") and step is not None:
                p = line.split()
                step.append((int(p[1], 16), int(p[2], 16), int(p[3], 16), int(p[10]), int(p[11]), int(p[12], 16),
                             int(p[13], 16), int(p[24]), int(p[25]), int(p[9], 16)))
    return steps


def sprites_for(w, h):
    return ((w + 31) // 32) * ((h + 31) // 32)


def measure_draw(steps):
    far = set()
    obj_frames = {}
    per_step_sprites, per_line_sprites, per_line_px, big = [], [], [], collections.Counter()
    sizes = collections.Counter()
    tiled_sizes, tiled_unaligned, tiled_steps = collections.Counter(), 0, 0
    for st in steps:
        objs = collections.defaultdict(list)
        tiled = collections.defaultdict(list)
        for (pc, caller, obj, w, h, apt, bpt, y, x, lwm) in st:
            if pc in (0x1832, 0x185A):
                far.update(range(apt, apt + h * w * 2, 80))
            elif obj and pc in BOB_PCS:
                objs[obj].append((pc, w, h, apt, bpt, y, x, lwm))
            elif obj:
                tiled[obj].append((x, y, w, h))
        n_spr, lines_n, lines_px = 0, [0] * 256, [0] * 256
        for obj, bl in objs.items():
            x0 = min(b[6] for b in bl)
            y0 = min(b[5] for b in bl)
            x1 = max(b[6] + b[1] * 16 - (16 if b[7] == 0 else 0) for b in bl)
            y1 = max(b[5] + b[2] for b in bl)
            w, h = max(x1 - x0, 1), max(y1 - y0, 1)
            if h > 200 or w > 400:
                continue  # dibujo de pantalla completa (no es un objeto)
            sizes[(w, h)] += 1
            key = (bl[0][0], bl[0][4], bl[0][1], bl[0][2])
            obj_frames[key] = (w, h)
            s = sprites_for(w, h)
            n_spr += s
            if w > 32 or h > 32:
                big[(w, h)] += 1
            for yy in range(max(y0, 0), min(y1, 256)):
                lines_n[yy] += (w + 31) // 32
                lines_px[yy] += ((w + 7) // 8) * 8
        if tiled:
            tiled_steps += 1
        for obj, bl in tiled.items():
            x0, y0 = min(b[0] for b in bl), min(b[1] for b in bl)
            x1, y1 = max(b[0] + b[2] * 16 for b in bl), max(b[1] + b[3] for b in bl)
            tiled_sizes[(x1 - x0, y1 - y0)] += 1
            tiled_unaligned += sum(1 for b in bl if b[0] % 16)
        per_step_sprites.append(n_spr)
        per_line_sprites.append(max(lines_n))
        per_line_px.append(max(lines_px))
    far_lines = len(far)

    def dist(v):
        v = sorted(v)
        if not v:
            return "-"
        return "mediana %d, p99 %d, máx %d" % (v[len(v) // 2], v[int(len(v) * 0.99)], v[-1])

    frame_cells = sum(((w + 7) // 8) * ((h + 7) // 8) for (w, h) in obj_frames.values())
    return {"pasos": len(steps), "capa_lejana_lineas": far_lines,
            "objetos_fotogramas_distintos": len(obj_frames), "objetos_celdas_si_todos_residentes": frame_cells,
            "sprites_por_imagen": dist(per_step_sprites), "sprites_por_linea": dist(per_line_sprites),
            "px_sprite_por_linea": dist(per_line_px),
            "pasos_sobre_80_sprites": sum(1 for v in per_step_sprites if v > 80),
            "pasos_sobre_20_por_linea": sum(1 for v in per_line_sprites if v > 20),
            "pasos_sobre_320px_linea": sum(1 for v in per_line_px if v > 320),
            "objetos_grandes": ", ".join("%dx%d:%d" % (k[0], k[1], v) for k, v in big.most_common(8)),
            "objetos_de_tiles_pasos": tiled_steps,
            "objetos_de_tiles_tamanos": ", ".join("%dx%d:%d" % (k[0], k[1], v) for k, v in tiled_sizes.most_common(6)),
            "objetos_de_tiles_blits_fuera_de_rejilla_x": tiled_unaligned}


FAR_LINES = 192  # la capa lejana es una imagen fija de 320x192 a 2 planos que se repite ($17D6, fila inicial $436)


def far_cells(mod):
    """Celdas 8x8 distintas de la capa lejana ([$54E00] del módulo; 2 planos intercalados, 80 B por línea)."""
    lo = be32(mod, 0) & 0xFFFFFF
    cells, empty = set(), 0
    for cy in range(0, FAR_LINES, 8):
        for cx in range(0, 320, 8):
            cell = []
            for y in range(8):
                o = lo + (cy + y) * 80 - MODULE_BASE
                row = []
                for x in range(8):
                    bx = cx + x
                    b0 = (mod[o + bx // 8] >> (7 - bx % 8)) & 1
                    b1 = (mod[o + 40 + bx // 8] >> (7 - bx % 8)) & 1
                    row.append(b0 | (b1 << 1))
                cell.append(tuple(row))
            c = canon(tuple(cell))
            if not any(any(r) for r in c):
                empty += 1
            else:
                cells.add(c)
    return {"capa_lejana_desde": "$%X" % lo, "capa_lejana_celdas_vacias": empty,
            "capa_lejana_celdas8_volteo": len(cells)}


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True)
    ap.add_argument("--level", type=int, required=True)
    ap.add_argument("--ram", required=True)
    ap.add_argument("--steps", required=True)
    args = ap.parse_args()
    imgs = recomp.load_images(args.assets)
    mod = imgs["level%d" % args.level].data
    ram = open(args.ram, "rb").read()
    r = {"nivel": args.level}
    r.update(measure_map(mod, ram))
    steps = parse_steps(args.steps, args.level)
    r.update(far_cells(mod))
    r.update(measure_draw(steps))
    for k, v in r.items():
        print("  %-36s %s" % (k, v))


if __name__ == "__main__":
    main()
