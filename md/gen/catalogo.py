#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Catálogo de patrones de los objetos: los gráficos que el juego dibuja con sus rutinas de bobs y los tiles de sus
bloques, ya en el formato de los sprites del VDP, para que la consola solo tenga que copiarlos por DMA (convertirlos
mientras se juega no cabe en el tiempo de la consola).

Se ejecuta en el PC del jugador desde sus discos (lo llama construir.py). La lista de qué convertir
(claves_graficos.txt) son solo direcciones, sacadas de las partidas grabadas en el banco; lo que no esté en ella lo
sigue convirtiendo el controlador como antes.

La conversión es la misma de escena.c (banda_subir), bit a bit:
- clave: bits 0-23 dirección (gráfico o tile), 24-26 banda (gráficos), 27-28 modo (0 normal, 1 destello, 2 detrás),
  29 tile, 30 tile con máscara;
- una banda son hasta 32 líneas; columnas de celdas de arriba abajo (el orden de los sprites del VDP);
- el color 0 opaco va con la línea de paleta 1-3 cuyo índice (trio) no sale en la banda; destello = silueta en 7.
"""


def _fuente_fila(mem, f, y, c):
    """8 píxeles (columna de bytes c, fila y): lista de (color, opaco)."""
    d, fila, po, ps, mo = f
    r = d + y * fila + c
    m = 0xFF if mo < 0 else mem[r + mo]
    q = r + po
    p = [mem[q], mem[q + ps], mem[q + 2 * ps], mem[q + 3 * ps]]
    out = []
    for i in range(8):
        b = 7 - i
        if (m >> b) & 1:
            out.append((sum(((p[k] >> b) & 1) << k for k in range(4)), 1))
        else:
            out.append((0, 0))
    return out


def banda(mem, f, modo, y0, y1, ancho_c, alto_c, trio):
    """(bytes de los patrones, línea de paleta)."""
    linea, t = 0, 0
    if modo != 1:
        ceros, hay = False, [False, False, False]
        for y in range(y0, y1):
            for c in range(ancho_c):
                for v, m in _fuente_fila(mem, f, y, c):
                    if m:
                        ceros |= v == 0
                        for k in range(3):
                            hay[k] |= v == trio[k]
        if ceros:
            for k in (3, 2, 1):
                if not hay[k - 1]:
                    linea = k
            if linea:
                t = trio[linea - 1]
    out = bytearray()
    for c in range(ancho_c):
        for r in range(alto_c):
            for i in range(8):
                y = y0 + r * 8 + i
                px = [0] * 8
                if y < y1:
                    for x, (v, m) in enumerate(_fuente_fila(mem, f, y, c)):
                        if modo == 1:
                            px[x] = 7 if m else 0
                        else:
                            px[x] = v | (t if (m and v == 0) else 0)
                out += bytes((px[x] << 4) | px[x + 1] for x in range(0, 8, 2))
    return bytes(out), linea


def s16(mem, a):
    return int.from_bytes(mem[a:a + 2], "big", signed=True)


def convertir(mem, clave, trio):
    """Patrones de una clave, o None si no se puede (fuera de la ROM, cabecera rara)."""
    a = clave & 0xFFFFFF
    modo = (clave >> 27) & 3
    if clave >> 29 & 1:                         # tile de 16x16 del banco del nivel
        if a + 160 > len(mem):
            return None
        f = (a, 10, 2, 2, 0) if clave >> 30 & 1 else (a, 8, 0, 2, -1)
        return banda(mem, f, modo, 0, 16, 2, 2, trio)
    n = (clave >> 24) & 7
    if a & 1 or a + 8 > len(mem):
        return None
    ancho, alto = s16(mem, a + 4), s16(mem, a + 6) + 1
    if not (0 < ancho <= 32 and 0 < alto <= 224):
        return None
    pb = (ancho + 15) // 16 * 2
    if a + 8 + 5 * pb * alto > len(mem):
        return None
    y0 = 32 * n
    if y0 >= alto:
        return None
    y1 = min(alto, y0 + 32)
    f = (a + 8, 5 * pb, 0, pb, 4 * pb)
    return banda(mem, f, modo, y0, y1, (ancho + 7) >> 3, (y1 - y0 + 7) >> 3, trio)


def leer_claves(path):
    """{dirección de la capa lejana del nivel: [claves]}"""
    por_nivel = {}
    for linea in open(path, encoding="utf-8"):
        linea = linea.split("#")[0].split()
        if len(linea) == 2:
            por_nivel.setdefault(int(linea[0], 16), set()).add(int(linea[1], 16))
    return {k: sorted(v) for k, v in por_nivel.items()}


class Catalogo:
    """Patrones de todos los niveles sin repetir (datos) y, por nivel, claves ordenadas con (desplazamiento | línea)."""

    def __init__(self):
        self.datos = bytearray()
        self.sitio = {}
        self.niveles = {}

    def nivel(self, far, mem, claves, trio, rom_fin):
        tabla = []
        for k in claves:
            if (k & 0xFFFFFF) >= rom_fin:
                continue
            r = convertir(mem, k, trio)
            if r is None:
                continue
            pat, linea = r
            if pat not in self.sitio:
                self.sitio[pat] = len(self.datos)
                self.datos += pat
            tabla.append((k, self.sitio[pat] | linea << 24))
        self.niveles[far] = tabla
        return len(tabla)
