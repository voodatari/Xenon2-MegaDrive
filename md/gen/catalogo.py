#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Catálogo de patrones de los objetos: los gráficos que el juego dibuja con sus rutinas de bobs y los tiles de sus
bloques, ya en el formato de los sprites del VDP, para que la consola solo tenga que copiarlos por DMA (convertirlos
mientras se juega no cabe en el tiempo de la consola).

Se ejecuta en el PC del jugador desde sus discos (lo llama construir.py). Qué convertir: las direcciones de
claves_graficos.txt (sacadas de las partidas grabadas en el banco) y todo lo que en los datos del juego tiene forma de
gráfico (enumerar) o sigue a un tile con máscara conocido (tiles_vecinos), en normal y en destello. Lo que no esté lo
convierte el controlador mientras se juega: 20.000-50.000 ciclos por banda.

La conversión es la misma de escena.c (banda_subir), bit a bit:
- clave: bits 0-23 dirección (gráfico o tile), 24-26 banda (gráficos), 27-28 modo (0 normal, 1 destello, 2 detrás: sus
  patrones son los del normal y aquí no se guarda), 29 tile, 30 tile con máscara;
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


def enumerar(mem, ini, fin):
    """{dirección: alto} de todo lo que tiene forma de gráfico de bob: cabecera (anclaje, ancho, alto - 1) con valores
    posibles y, en cada fila, máscara sin píxeles más allá del ancho y planos sin píxeles fuera de la máscara. (Lo
    cumplen los 838 gráficos de las partidas grabadas; lo que se cuele de más solo ocupa ROM.)"""
    out = {}
    for a in range(ini, fin - 18, 2):
        ancho, alto = s16(mem, a + 4), s16(mem, a + 6) + 1
        if not (0 < ancho <= 32 and 0 < alto <= 224 and -64 <= s16(mem, a) <= 96 and -64 <= s16(mem, a + 2) <= 224):
            continue
        pb = (ancho + 15) // 16 * 2
        if a + 8 + 5 * pb * alto > fin:
            continue
        sobra = (1 << (pb * 8 - ancho)) - 1
        algo = 0
        for q in range(a + 8, a + 8 + 5 * pb * alto, 5 * pb):
            m = int.from_bytes(mem[q + 4 * pb:q + 5 * pb], "big")
            p = 0
            for k in range(4):
                p |= int.from_bytes(mem[q + k * pb:q + (k + 1) * pb], "big")
            if m & sobra or p & ~m:
                break
            algo |= m
        else:
            if algo:
                out[a] = alto
    return out


def tiles_vecinos(mem, claves, fin):
    """Claves de los tiles con máscara seguidos (160 bytes) a los conocidos: los de las animaciones que no han salido en
    las partidas. Un tile vale si sus planos no tienen píxeles fuera de su máscara."""
    def vale(a):
        algo = 0
        for q in range(a, a + 160, 10):
            m = mem[q] << 8 | mem[q + 1]
            p = 0
            for k in range(2, 10, 2):
                p |= mem[q + k] << 8 | mem[q + k + 1]
            if p & ~m:
                return False
            algo |= m
        return algo != 0
    vistos = {k & 0xFFFFFF for k in claves if k >> 29 == 3}
    pend = list(vistos)
    while pend:
        a = pend.pop()
        for b in (a - 160, a + 160):
            if b not in vistos and 0x400 <= b <= fin - 160 and vale(b):
                vistos.add(b)
                pend.append(b)
    return {a | 3 << 29 for a in vistos}


def claves_nivel(mem, conocidas, mapa, residente, modulo):
    """Todas las claves de un nivel: las conocidas, los tiles del mapa, los gráficos de residente y modulo ({dirección: alto}) en normal y
    destello, y los tiles vecinos (en destello solo los que llevan los objetos: los conocidos)."""
    out = {k & ~(1 << 28) for k in conocidas}
    out |= {k & ~(3 << 27) for k in out} | {k | 1 << 27 for k in out}
    out |= mapa
    for d in (residente, modulo):
        for a, alto in d.items():
            for n in range((alto + 31) // 32):
                out |= {a | n << 24, a | n << 24 | 1 << 27}
    return out | tiles_vecinos(mem, out, len(mem))


def leer_claves(path):
    """{dirección de la capa lejana del nivel: [claves]}"""
    por_nivel = {}
    for linea in open(path, encoding="utf-8"):
        linea = linea.split("#")[0].split()
        if len(linea) == 2:
            por_nivel.setdefault(int(linea[0], 16), set()).add(int(linea[1], 16))
    return {k: sorted(v) for k, v in por_nivel.items()}


MAGIA = 0x4AFC


def huecos_originales(mem, claves, cabeceras, otros, indices):
    """Trozos [desde, hasta) de la ROM con los píxeles de los gráficos de las claves: con sus patrones en el catálogo
    nadie los lee, y se aprovechan para guardar patrones. Se respetan las cabeceras (anclaje y tamaño) y los tiles: la
    colisión con el decorado ($2D52) lee sus máscaras. otros: más trozos sin uso (construir.py). Los primeros 10 bytes de
    los píxeles de los gráficos de indices (Catalogo.indices), para su anotación. Devuelve los trozos y [(dirección,
    anotación)]: lo que objetos.s calcularía cada vez: MAGIA, dispersión de la clave (escena.c, clave_dispersion), tamaño
    del sprite << 8, 4 * sitio en el catálogo y palabras de sus patrones."""
    usa = bytearray(len(mem) + 1)
    for a, b in otros:
        usa[a:b] = b"\1" * (b - a)
    for k in claves:
        a = k & 0xFFFFFF
        if not k >> 29 & 1 and convertir(mem, k & ~(3 << 27), (1, 2, 3)):
            b = a + 8 + 5 * ((s16(mem, a + 4) + 15) // 16 * 2) * (s16(mem, a + 6) + 1)
            usa[a + 8:b] = b"\1" * (b - a - 8)
    for k in claves:
        if k >> 29 & 1:
            a = k & 0xFFFFFF
            usa[a:a + 160] = bytes(160)
    for a in cabeceras:
        usa[a:a + 8] = bytes(8)
    notas = []
    for a, i in sorted(indices.items()):
        if all(usa[a + 8:a + 18]):
            usa[a + 8:a + 18] = bytes(10)
            an, al = (s16(mem, a + 4) + 7) >> 3, (s16(mem, a + 6) + 8) >> 3
            h = ((a & 0xFFFF) >> 1 ^ (a & 0xFFFF) >> 8 ^ a >> 16 ^ a >> 21) & 0xFF
            notas.append((a + 8, b"".join(x.to_bytes(2, "big") for x in (
                MAGIA, h, ((an - 1) << 2 | (al - 1)) << 8, 4 * i, an * al * 16))))
    out, a = [], usa.find(1)
    while a >= 0:
        b = usa.find(0, a)
        if b - a >= 32:
            out.append((a + 1 & ~1, b & ~1))
        a = usa.find(1, b)
    return out, notas


class Catalogo:
    """Patrones de todos los niveles sin repetir (datos) y, por nivel, claves ordenadas con (patrón, línea)."""

    def __init__(self):
        self.datos = bytearray()
        self.sitio = {}                         # patrón -> dónde está: "0x..." en la ROM o "catalogo + 0x..."
        self.niveles = {}

    def repartir(self, huecos):
        """Sitio de cada patrón: los mayores primero, en el hueco más justo; lo que no quepa, en datos. Devuelve lo que
        hay que escribir en la ROM: [(dirección, patrón)]."""
        import bisect
        libres = sorted((b - a, a) for a, b in huecos)
        escribir = []
        for pat in sorted(self.sitio, key=lambda p: (-len(p), p)):
            i = bisect.bisect_left(libres, (len(pat), 0))
            if i == len(libres):
                self.sitio[pat] = "catalogo + 0x%X" % len(self.datos)
                self.datos += pat
                continue
            n, a = libres.pop(i)
            self.sitio[pat] = "0x%X" % a
            escribir.append((a, pat))
            if n - len(pat) >= 32:
                bisect.insort(libres, (n - len(pat), a + len(pat)))
        return escribir

    def destello(self, far):
        """Lo que hay entre un gráfico de una banda y su destello en el catálogo de un nivel."""
        return sum(1 for k, _ in self.niveles[far] if isinstance(k, str) or k < 1 << 27)

    def indices(self, mem):
        """{gráfico de una banda: sitio en el catálogo} de los que están en el mismo sitio en todos sus niveles."""
        out, mal = {}, set()
        for far, tabla in self.niveles.items():
            sitio = {k: i for i, (k, _) in enumerate(tabla)}
            d = self.destello(far)
            for k, i in sitio.items():
                if isinstance(k, str) or k >= 1 << 24 or s16(mem, k + 6) > 31:
                    continue
                if sitio.get(k | 1 << 27) != i + d or out.setdefault(k, i) != i:
                    mal.add(k)
        return {k: i for k, i in out.items() if k not in mal}

    def nivel(self, far, mem, claves, trio, rom_fin, rayos=()):
        """rayos: (nombre, gráfico) de los que están en la ROM detrás del juego, por orden de dirección."""
        tabla = []
        for k in claves:
            if (k & 0xFFFFFF) >= rom_fin:
                continue
            r = convertir(mem, k, trio)
            if r is None:
                continue
            self.sitio[r[0]] = None
            tabla.append((k, r))
        i = sum(1 for k, _ in tabla if k < 1 << 24)     # detrás de los demás gráficos normales de una banda
        for nombre, g in rayos:
            r = convertir(g, 0, trio)
            self.sitio[r[0]] = None
            tabla.insert(i, (nombre, r))
            i += 1
        self.niveles[far] = tabla
        return len(tabla)
