#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Junta los mapas de accesos de todas las partidas (medicion/salida/accesos, 80 MB) en accesos.zip.

El reubicador necesita saber qué direcciones lee o escribe cada instrucción del juego. Los mapas solo llevan eso
(marcas y direcciones), ningún byte del juego, así que el fichero va en el repositorio y el jugador no tiene que jugar
las partidas. Hay que rehacerlo si se graban partidas nuevas.

uso: python -I herramientas/constructor/empaquetar_accesos.py [CARPETA_DE_MAPAS]
"""
import array
import sys
import zipfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(ROOT / "md" / "gen"))
import reubicar  # noqa: E402

origen = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "medicion" / "salida" / "accesos"
game, mods, game_pc, mods_pc = reubicar.load_access_maps(origen)


def pcs(d, n):
    a = array.array("I", bytes(4 * n))
    for i, v in d.items():
        a[i] = v
    if sys.byteorder != "little":
        a.byteswap()
    return a.tobytes()


rangos = sorted({line for f in origen.glob("*.acc.rangos") for line in f.read_text(encoding="ascii").splitlines()})
destino = HERE / "accesos.zip"
with zipfile.ZipFile(destino, "w", zipfile.ZIP_LZMA) as z:
    def meter(nombre, datos):
        z.writestr(zipfile.ZipInfo(nombre, (2026, 1, 1, 0, 0, 0)), datos, zipfile.ZIP_LZMA)

    meter("todo.acc", bytes(game))
    meter("todo.acc.pc", pcs(game_pc, len(game)))
    for m in sorted(mods):
        meter("todo.acc.m%d" % m, bytes(mods[m]))
        meter("todo.acc.m%d.pc" % m, pcs(mods_pc[m], len(mods[m])))
    meter("todo.acc.rangos", "".join(r + "\n" for r in rangos).encode("ascii"))
print("%s: %d KB" % (destino, destino.stat().st_size // 1024))
