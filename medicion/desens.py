#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Desensamblado legible de un tramo del código del juego (para estudiar rutinas). No guarda nada.

uso: python -I medicion/desens.py --assets DIR [--module game|level1..6] DESDE HASTA
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "herramientas", "recomp"))
import recomp  # noqa: E402

SZ = {1: ".b", 2: ".w", 4: ".l"}


def reg(k, n):
    return ("a%d" % n if n < 7 else "sp") if k == "a" else "d%d" % n


def ea(e):
    if e is None:
        return None
    k = e.kind
    if k == "dn": return "d%d" % e.reg
    if k == "an": return reg("a", e.reg)
    if k == "ind": return "(%s)" % reg("a", e.reg)
    if k == "post": return "(%s)+" % reg("a", e.reg)
    if k == "pre": return "-(%s)" % reg("a", e.reg)
    if k == "d16": return "%d(%s)" % (e.disp, reg("a", e.reg))
    if k == "idx": return "%d(%s,%s%s)" % (e.disp, reg("a", e.reg), reg(e.xk, e.xn), ".l" if e.xs == 4 else ".w")
    if k == "absw": return "$%X.w" % (e.val & 0xFFFFFF)
    if k == "absl": return "$%X.l" % (e.val & 0xFFFFFF)
    if k == "pcd": return "$%X(pc)" % e.val
    if k == "pcx": return "$%X(pc,%s%s)" % (e.val, reg(e.xk, e.xn), ".l" if e.xs == 4 else ".w")
    if k == "imm": return "#$%X" % e.val
    return repr(e)


def text(i):
    op = i.op
    if i.cc is not None and op in ("bcc", "dbcc", "scc"):
        op = op[:-2] + recomp.m68kdec.CC[i.cc]
    s = op + (SZ.get(i.size, "") if i.size and op not in ("bra", "bsr") and not op.startswith("b") else "")
    ops = [x for x in (ea(i.src), ea(i.dst)) if x]
    if i.target is not None:
        ops.append("$%X" % (i.target & 0xFFFFFF))
    if i.mask is not None:
        ops.insert(0, "#%04X" % i.mask)
    return "%-8s %s" % (s, ",".join(ops))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True)
    ap.add_argument("--module", default="game")
    ap.add_argument("start", type=lambda x: int(x, 16))
    ap.add_argument("end", type=lambda x: int(x, 16))
    args = ap.parse_args()
    imgs = recomp.load_images(args.assets)
    img = imgs[args.module]
    a = args.start
    while a < args.end:
        ins = recomp.instruction(img, a)
        if ins is None:
            print("%06X  dc.w $%04X" % (a, img.w16(a) or 0))
            a += 2
            continue
        d, _ = ins
        print("%06X  %s" % (a, text(recomp.decode_operands(img, a, d.length))))
        a += d.length


if __name__ == "__main__":
    main()
