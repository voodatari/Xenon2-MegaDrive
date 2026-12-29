#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Gráficos del juego en el formato del VDP de la Mega Drive (se ejecuta en el PC del jugador, desde sus discos).

- Capa lejana de cada nivel ([$54E00] del módulo): imagen fija de 320x192 a 2 planos intercalados (80 B por línea)
  que el juego copia en bucle. Sale como celdas de 8x8 sin repetir (se aprovechan los volteos H/V del VDP) y una
  tabla de 40x24 entradas de plano.

Formato de una celda del VDP: 8 filas de 4 bytes, dos píxeles por byte (el de la izquierda en el nibble alto).
Entrada de plano: bit 15 prioridad, 14-13 paleta, 12 volteo V, 11 volteo H, 10-0 número de celda.
"""

MODULE_BASE = 0x54E00
FAR_W, FAR_H = 320, 192


def be32(b, o):
    return int.from_bytes(b[o:o + 4], "big")


def cell_bytes(px):
    """px: 8 filas de 8 índices (0-15) -> 32 bytes del VDP."""
    out = bytearray()
    for row in px:
        for x in range(0, 8, 2):
            out.append((row[x] << 4) | row[x + 1])
    return bytes(out)


def flips(px):
    """Las cuatro variantes (sin volteo, H, V, HV) con sus bits de entrada de plano."""
    h = tuple(r[::-1] for r in px)
    return [(px, 0), (h, 0x0800), (px[::-1], 0x1000), (h[::-1], 0x1800)]


class Celdas:
    """Conjunto de celdas sin repetir. La celda 0 es la vacía (transparente)."""

    def __init__(self):
        self.lista = [tuple(tuple(0 for _ in range(8)) for _ in range(8))]
        self.indice = {self.lista[0]: (0, 0)}

    def entrada(self, px):
        px = tuple(tuple(r) for r in px)
        if px in self.indice:
            n, f = self.indice[px]
            return n | f
        n = len(self.lista)
        self.lista.append(px)
        for v, f in flips(px):
            self.indice.setdefault(v, (n, f))
        return n

    def datos(self):
        return b"".join(cell_bytes(c) for c in self.lista)


def capa_lejana(mod, lo=None):
    """mod: imagen del módulo (empieza en $54E00), o cualquier memoria con lo = desplazamiento de la imagen.
    Devuelve (celdas, tabla de 40x24 palabras)."""
    if lo is None:
        lo = (be32(mod, 0) & 0xFFFFFF) - MODULE_BASE
    cel = Celdas()
    tabla = []
    for cy in range(FAR_H // 8):
        for cx in range(FAR_W // 8):
            px = []
            for y in range(8):
                o = lo + (cy * 8 + y) * 80 + cx
                b0, b1 = mod[o], mod[o + 40]
                px.append([((b0 >> (7 - x)) & 1) | (((b1 >> (7 - x)) & 1) << 1) for x in range(8)])
            tabla.append(cel.entrada(px))
    return cel, tabla


# ---- tiles de 16x16 del mapa ------------------------------------------------------------------------------------
# Un número de tile del mapa n da la dirección banco + 16 * (n & $7FFF) ([$54E08] del módulo; $18B6 hace lsl.l #4 en
# $1916/$1960): positivo = tile opaco (16 filas x 4 planos intercalados, 128 B), negativo = tile con máscara
# (16 filas x (máscara + 4 planos), 160 B).
#
# El color 0 opaco (todo el tile opaco; en los de máscara, máscara 1 con color 0) no puede ser el índice 0 del VDP
# (transparente): esa celda usa una línea de paleta que repite la 0 salvo un índice que vale COLOR00.
TRANSP, NEGRO = 16, 17


def celdas_px(px, w, h):
    return [[fila[cx:cx + 8] for fila in px[cy:cy + 8]] for cy in range(0, h, 8) for cx in range(0, w, 8)]


def mejor_trio(celdas):
    """Índices (1-15) que las líneas de paleta 1-3 cambian por COLOR00: los tres que menos celdas con negro opaco
    usan a la vez."""
    import itertools
    usos = [frozenset(p for r in c for p in r if p < 16) for c in celdas if any(p == NEGRO for r in c for p in r)]
    mejor = min(itertools.combinations(range(1, 16), 3), key=lambda t: sum(1 for u in usos if all(z in u for z in t)))
    return mejor


def tile_px(mem, base, mascara):
    """16x16 índices (0-15), TRANSP o NEGRO. base: dirección del tile en mem."""
    px = []
    for y in range(16):
        if mascara:
            w = [int.from_bytes(mem[base + (y * 5 + k) * 2:base + (y * 5 + k) * 2 + 2], "big") for k in range(5)]
            m, planos = w[0], w[1:]
        else:
            planos = [int.from_bytes(mem[base + (y * 4 + p) * 2:base + (y * 4 + p) * 2 + 2], "big") for p in range(4)]
            m = 0xFFFF
        fila = []
        for x in range(16):
            bit = 15 - x
            if not (m >> bit) & 1:
                fila.append(TRANSP)
            else:
                c = sum(((planos[p] >> bit) & 1) << p for p in range(4))
                fila.append(c if c else NEGRO)
        px.append(fila)
    return px


def celda_vdp(px8, trio):
    """8x8 con TRANSP/NEGRO -> (8x8 índices del VDP, línea de paleta, píxeles con el color equivocado).
    La línea k (1-3) es la paleta con el índice trio[k-1] cambiado por COLOR00."""
    linea, z, mal = 0, 0, 0
    if any(p == NEGRO for r in px8 for p in r):
        cuenta = {k: sum(1 for r in px8 for p in r if p == trio[k - 1]) for k in (1, 2, 3)}
        linea = min(cuenta, key=lambda k: cuenta[k])
        mal = cuenta[linea]
        z = trio[linea - 1]
    out = tuple(tuple(0 if p == TRANSP else (z if p == NEGRO else p) for p in r) for r in px8)
    return out, linea, mal


CIFRAS = 0x1981E                         # 8x8, 0-9 (residente): 4 planos de un byte por línea


def cifras_marcador(mem, trio):
    """Las 10 cifras de la puntuación como las deja el marcador (escena.c): 8 filas de celda y la línea de paleta << 13
    (la primera, 1-3, cuyo índice cambiado no sale en la cifra)."""
    out = []
    for n in range(10):
        px = [[sum(((mem[CIFRAS + n * 32 + y * 4 + p] >> (7 - x)) & 1) << p for p in range(4)) for x in range(8)]
              for y in range(8)]
        usados = {v for f in px for v in f}
        linea = next((k for k in (1, 2, 3) if trio[k - 1] not in usados), 0)
        z = trio[linea - 1] if linea else 0
        out.append([sum((v or z) << (28 - 4 * x) for x, v in enumerate(f)) for f in px] + [linea << 13])
    return out


class TilesNivel:
    """Tiles del mapa de un nivel: celdas sin repetir y, por tile, sus 4 entradas de plano (arriba izq., arriba der.,
    abajo izq., abajo der.; número de celda desde 1, volteos y línea de paleta)."""

    def __init__(self, mem, banco, tids):
        self.tids = sorted(set(t for t in tids if t))
        self.px = {t: tile_px(mem, banco + 16 * (t & 0x7FFF), t < 0) for t in self.tids}
        self.trio = mejor_trio([c for t in self.tids for c in celdas_px(self.px[t], 16, 16)])
        self.cel = Celdas()
        self.entradas = {}
        self.mal = 0
        for t in self.tids:
            e = []
            for c8 in celdas_px(self.px[t], 16, 16):
                c, linea, mal = celda_vdp(c8, self.trio)
                self.mal += mal
                n = self.cel.entrada(c)
                e.append(n | (linea << 13) if n else 0)
            self.entradas[t] = e

    def tabla(self, celda):
        """Tabla directa con 20 * (número de orden del tile + 1) (0 = no está): 4096 palabras, los opacos por tid / 2 y
        los de máscara 2048 más allá (los números son todos impares y menores que 4096: el banco empieza en 16 bytes y
        sus tiles ocupan 128 o 160). Y 10 palabras por tile: primera y última fila en las que vale, sus 4 entradas del
        plano A (celda = la de la VRAM del sitio 1; con prioridad alta) y de dónde se sube cada una (variante de su
        sitio << 10 | celda desde 0 en datos())."""
        puesto = {c: i for i, c in enumerate(self.orden)}
        directa, junto = [0] * 4096, []
        for i, tid in enumerate(self.tids):
            assert tid & 1 and not tid & 0x7000
            directa[((tid & 0xFFF) >> 1) + (2048 if tid < 0 else 0)] = 20 * (i + 1)
            e = self.entradas[tid]
            junto += self.filas[tid]
            junto += [0x8000 | (v & ~0x7FF) | self.sitio[v & 0x7FF] + celda - 1 if v else 0 for v in e]
            junto += [self.variante[v & 0x7FF] << 10 | puesto[v & 0x7FF] if v else 0 for v in e]
        assert 20 * len(self.tids) < 0x8000 and self.sitios + celda < 0x800
        return directa, junto

    def datos(self):
        return b"".join(cell_bytes(self.cel.lista[c]) for c in self.orden)


# Filas del mapa que separan a dos celdas que comparten sitio en la VRAM: 13 visibles, 3 que aún guarda el plano A y
# margen (el jugador puede hacer retroceder el mapa).
SEPARA = 20


def tiles_mapa(mem, banco, mapa, extra=None, palabras=6000):
    """TilesNivel con el reparto de la VRAM: no hace falta tener a la vez las celdas de todo el mapa. Cada celda tiene
    un sitio fijo (1..sitios), que comparten las que salen en filas alejadas; el controlador (mapa_escribir_fila) sube
    las de una fila cuando entra en pantalla. extra: {tile: (primera, última fila)} de los que pone el juego en marcha; los
    sitios que solo hacen falta para ellos (detrás de sitios_base) quedan libres hasta que se ve su última fila
    (umbral; -1 si no hay)."""
    extra = extra or {}
    tids = [int.from_bytes(mem[mapa + 2 * i:mapa + 2 * i + 2], "big", signed=True) for i in range(palabras)]
    t = TilesNivel(mem, banco, tids + sorted(extra))
    rango = {}                          # celda -> [primera, última fila], de sus tiles enteros
    filas = {}
    for i, tid in enumerate(tids):
        if tid:
            f = filas.setdefault(tid, [i // 20, i // 20])
            f[1] = i // 20
    for tid, (a, b) in extra.items():
        f = filas.setdefault(tid, [a, b])
        f[0], f[1] = min(f[0], a), max(f[1], b)
    t.umbral = max((b for _, b in extra.values()), default=-1)
    for tid, (a, b) in filas.items():
        for e in t.entradas[tid]:
            if e:
                r = rango.setdefault(e & 0x7FF, [a, b])
                r[0], r[1] = min(r[0], a), max(r[1], b)
    # en el orden en que entran (el mapa se recorre de la última fila a la primera), en el primer sitio libre: las de
    # una fila quedan casi siempre seguidas, en la ROM y en la VRAM, y se suben en pocas copias
    t.orden = sorted(rango, key=lambda c: (-rango[c][1], c))
    ultima, t.sitio, t.variante, usos = [], {}, {}, []
    for c in t.orden:
        lo, hi = rango[c]
        s = next((s for s, u in enumerate(ultima) if u - hi >= SEPARA), len(ultima))
        if s == len(ultima):
            ultima.append(0)
            usos.append(0)
        ultima[s] = lo
        t.sitio[c], t.variante[c] = s + 1, usos[s]
        usos[s] += 1
    assert max(usos) < 63 and len(t.orden) < 1024
    t.sitios = len(ultima)
    t.sitios_base = max(t.sitio[c] for c in t.orden if rango[c][1] > t.umbral)
    # filas en las que se puede usar cada tile (todas sus celdas tienen allí su sitio)
    t.filas = {tid: (max([rango[e & 0x7FF][0] for e in t.entradas[tid] if e] or [0]),
                     min([rango[e & 0x7FF][1] for e in t.entradas[tid] if e] or [299])) for tid in t.tids}
    return t
