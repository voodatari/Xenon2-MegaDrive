#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Junta los mapas de accesos de todas las partidas (measurements/output/accesses, 80 MB) en accesses.zip.

El reubicador necesita saber qué direcciones lee o escribe cada instrucción del juego. Los mapas solo llevan eso
(marcas y direcciones), ningún byte del juego, así que el fichero va en el repositorio y el jugador no tiene que jugar
las partidas. Hay que rehacerlo si se graban partidas nuevas.

uso: python -I tools/builder/pack_accesses.py [CARPETA_DE_MAPAS]
"""
import array
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(ROOT / "md" / "gen"))
import relocate  # noqa: E402

origen = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "measurements" / "output" / "accesses"
game, mods, game_pc, mods_pc = relocate.load_access_maps(origen)


def pcs(d, n):
    a = array.array("I", bytes(4 * n))
    for i, v in d.items():
        a[i] = v
    if sys.byteorder != "little":
        a.byteswap()
    return a.tobytes()


rangos = sorted({line for f in origen.glob("*.acc.ranges") for line in f.read_text(encoding="ascii").splitlines()})
destino = HERE / "accesses.zip"
with zipfile.ZipFile(destino, "w", zipfile.ZIP_LZMA) as z:
    def meter(nombre, datos):
        z.writestr(zipfile.ZipInfo(nombre, (2026, 1, 1, 0, 0, 0)), datos, zipfile.ZIP_LZMA)

    meter("all.acc", bytes(game))
    meter("all.acc.pc", pcs(game_pc, len(game)))
    for m in sorted(mods):
        meter("all.acc.m%d" % m, bytes(mods[m]))
        meter("all.acc.m%d.pc" % m, pcs(mods_pc[m], len(mods[m])))
    meter("all.acc.ranges", "".join(r + "\n" for r in rangos).encode("ascii"))
print("%s: %d KB" % (destino, destino.stat().st_size // 1024))
