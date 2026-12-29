# SPDX-License-Identifier: GPL-3.0-or-later
"""Patrones de las pantallas fuera del juego (título, créditos, récords, menús, mensajes), del juego del jugador.

El juego las dibuja con cuatro primitivas en la pantalla del Amiga; aquí se convierten a patrones del VDP al construir
la ROM, y el controlador (port/menu.c) solo pone entradas de plano y sprites:
  - logotipo ($C966, 208x54): entero ($7DE2, x 48, y 20) o reducido ($8092, zoom z de 1 a 15, con la máscara de
    $8724 + 2z: se quedan las columnas y filas cuyo bit 15 - (n % 16) vale 1). Cada zoom es una imagen fija en la
    rejilla de la pantalla: celdas propias y su trozo de plano.
  - letra de 16x22 ($9A36, $B0 bytes cada una; tabla de caracteres $86D2): entera ($7F12, sobre un plano) o reducida
    ($7F64, sprites: un patrón por letra y zoom).
  - letra de 16x16 ($B666, 128 bytes; tabla $86FC), filas de la tabla de récords ($8B6A).
  - estrellas ($854C): un píxel del color c (sprite de 1x1 celda).
Formato de las letras: 2 columnas de celdas (en el orden de los sprites: columna a columna), 4 planos por fila.
"""

LOGO, LOGO_ANCHO, LOGO_ALTO = 0xC966, 208, 54
MASCARAS = 0x8724
LETRA22, TABLA22 = 0x9A36, 0x86D2
LETRA16, TABLA16 = 0xB666, 0x86FC
COLOR_ESTRELLA = 0x8614


def palabra(m, a):
    return m[a] << 8 | m[a + 1]


def pixeles(m, a, palabras):
    """Píxeles de una fila en el formato del juego: por cada 16 píxeles, las 4 palabras de los planos 0-3."""
    fila = []
    for w in range(palabras):
        p = [palabra(m, a + 8 * w + 2 * k) for k in range(4)]
        for b in range(15, -1, -1):
            fila.append(sum(((p[k] >> b) & 1) << k for k in range(4)))
    return fila


def mascara(m, z):
    return palabra(m, MASCARAS + 2 * z)


def queda(mask, n):
    return (mask >> (15 - (n & 15))) & 1


def tabla(m, a):
    s = []
    while m[a]:
        s.append(m[a])
        a += 1
    return bytes(s)


def celda(img, x0, y0):
    """Celda 8x8 de una imagen (lista de filas de índices) en 4 bits por píxel; fuera de la imagen, 0."""
    out = bytearray()
    for y in range(y0, y0 + 8):
        fila = img[y] if 0 <= y < len(img) else []
        for x in range(x0, x0 + 8, 2):
            a = fila[x] if 0 <= x < len(fila) else 0
            b = fila[x + 1] if 0 <= x + 1 < len(fila) else 0
            out.append(a << 4 | b)
    return bytes(out)


def sprite_celdas(img, cw, ch):
    """Celdas de un sprite de cw x ch en el orden del VDP (columna a columna)."""
    return b"".join(celda(img, 8 * c, 8 * r) for c in range(cw) for r in range(ch))


# --- degradado suave ---
# El juego pinta los dos degradados de las letras (y del logotipo) con cinco colores de dos filas cada uno. Como en el
# port de PC, la segunda fila de cada pareja lleva el color a medio camino del siguiente. Los pasos ya son de un nivel
# de los 8 de la consola, así que ese color no existe: se alternan dos cuya media es justo él y con casi el mismo
# brillo (del color p de arriba y el q de abajo: rojo y azul de q con el verde de p, y al revés), que se nota mucho
# menos que alternar p y q. Son 16 colores más: salen de las líneas de paleta 1-3, que los menús no usaban; cada celda
# lleva la suya. Solo lo que está quieto y entero (planos): lo reducido sigue como en el juego.
CADENAS = ((4, 5, 6, 8, 7), (12, 13, 15, 3, 2))
PARES = [(a, b) for c in CADENAS for a, b in zip(c, c[1:])]
MEDIO = 16      # tinta 16 + 2k + fase: pareja k; fase 0 = rojo y azul de abajo y verde de arriba, 1 = al revés
# Tintas de las líneas 1-3 (elegidas para que quepan las de todas las celdas).
LINEAS = (
    (0, 4, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19, 20, 21, 23),
    (0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 13, 15, 22, 23, 26, 27),
    (0, 1, 2, 3, 4, 7, 8, 10, 11, 12, 13, 15, 28, 29, 30, 31),
)


def suavizar(img):
    out = [list(f) for f in img]
    for y in range(1, len(img) - 1):
        for x, v in enumerate(img[y]):
            if v and img[y - 1][x] == v and (v, img[y + 1][x]) in PARES:
                out[y][x] = MEDIO + 2 * PARES.index((v, img[y + 1][x])) + ((x + y // 2) & 1)
    return out


def tinta_ab(t):
    """Un color a medias que no cabe: el de arriba o el de abajo, alternados."""
    return t if t < MEDIO else PARES[(t - MEDIO) // 2][t & 1]


def celda_linea(img, x0, y0):
    """(patrón, línea de paleta) de la celda, en la línea donde más tintas suyas haya."""
    px = [[img[y][x] if y < len(img) and x < len(img[y]) else 0 for x in range(x0, x0 + 8)] for y in range(y0, y0 + 8)]
    if not any(map(any, px)):
        return bytes(32), 0
    mejor = None
    for n, lin in enumerate(LINEAS):
        ab = [[t if t in lin else tinta_ab(t) for t in f] for f in px]
        if all(t in lin for f in ab for t in f):
            falta = sum(t != u for f, g in zip(px, ab) for t, u in zip(f, g))
            if mejor is None or falta < mejor[0]:
                mejor = falta, n + 1, [[lin.index(t) for t in f] for f in ab]
    if mejor is None:                               # ninguna: la del juego
        return celda([[tinta_ab(t) for t in f] for f in px], 0, 0), 0
    return celda(mejor[2], 0, 0), mejor[1]


def logo_imagen(m, z):
    """La pantalla (200 filas de 320) con el logotipo con zoom z (16 = entero), como la dejan $8092 / $7DE2."""
    pant = [[0] * 320 for _ in range(200)]
    filas = [pixeles(m, LOGO + y * 104, 13) for y in range(LOGO_ALTO)]
    mk = mascara(m, z)
    x0 = 160 + ((-106 * z) >> 4)    # (el juego, -112: 6 puntos a la izquierda del centro)
    y = 100 + ((-80 * z) >> 4)
    for r in range(LOGO_ALTO):
        if not queda(mk, r):
            continue
        x = x0
        for c in range(LOGO_ANCHO):
            if queda(mk, c):
                if 0 <= x < 320 and 0 <= y < 200:
                    pant[y][x] = filas[r][c]
                x += 1
        y += 1
    return pant


def logo_planos(m):
    """Por zoom 1-16: (celdas, fila0, filas, col0, cols, entradas) con entradas = celda local + 1 (0 = vacía)."""
    out = []
    for z in range(1, 17):
        pant = logo_imagen(m, z)
        if z == 16:
            pant = suavizar(pant)
        usadas = [(r, c) for r in range(25) for c in range(40) if any(map(any, (f[8 * c:8 * c + 8] for f in pant[8 * r:8 * r + 8])))]
        r0, r1 = min(r for r, _ in usadas), max(r for r, _ in usadas) + 1
        c0, c1 = min(c for _, c in usadas), max(c for _, c in usadas) + 1
        unicas, indice, entradas = [], {}, []
        for r in range(r0, r1):
            for c in range(c0, c1):
                t, lin = celda_linea(pant, 8 * c, 8 * r) if z == 16 else (celda(pant, 8 * c, 8 * r), 0)
                if not any(t):
                    entradas.append(0)
                    continue
                if t not in indice:
                    indice[t] = len(unicas)
                    unicas.append(t)
                entradas.append(lin << 13 | (indice[t] + 1))
        out.append((unicas, r0, r1 - r0, c0, c1 - c0, entradas))
    return out


def letra22(m, g):
    return [pixeles(m, LETRA22 + 0xB0 * g + 8 * y, 1) for y in range(22)]


def letra16(m, g):
    return [pixeles(m, LETRA16 + 128 * g + 8 * y, 1) for y in range(16)]


def letra_zoom(img, mk):
    filas = [f for r, f in enumerate(img) if queda(mk, r)]
    return [[v for c, v in enumerate(f) if queda(mk, c)] for f in filas]


def generar(m, carpeta):
    """Escribe los binarios en carpeta y devuelve las líneas de ensamblador (sección .rodata) que los describen."""
    t22, t16 = tabla(m, TABLA22), tabla(m, TABLA16)
    n22, n16 = len(t22), len(t16)
    datos = {}
    datos["menu_letras22"] = b"".join(sprite_celdas(letra22(m, g), 2, 3) for g in range(n22))
    # las mismas para los planos, con el degradado suave: cada celda con su línea de paleta
    suaves = [celda_linea(suavizar(letra22(m, g)), 8 * c, 8 * r) for g in range(n22) for c in range(2) for r in range(3)]
    datos["menu_letras22s"] = b"".join(t for t, _ in suaves)
    datos["menu_letras16"] = b"".join(sprite_celdas(letra16(m, g), 2, 2) for g in range(n16))
    datos["menu_puntos"] = b"".join(celda([[c]], 0, 0) for c in range(1, 16))
    # letras reducidas: por zoom, cw x ch celdas por letra
    zoom = bytearray()
    zinfo = []
    for z in range(1, 16):
        mk = mascara(m, z)
        h = sum(queda(mk, r) for r in range(22))
        cw, ch = (z + 7) // 8, max(1, (h + 7) // 8)
        zinfo.append((len(zoom), cw, ch))
        for g in range(n22):
            zoom += sprite_celdas(letra_zoom(letra22(m, g), mk), cw, ch)
    datos["menu_zoom"] = bytes(zoom)
    logos = logo_planos(m)
    lc = bytearray()
    le = bytearray()
    linfo = []
    for unicas, r0, nr, c0, nc, entradas in logos:
        linfo.append((len(lc) // 32, len(unicas), len(le) // 2, r0, nr, c0, nc))
        lc += b"".join(unicas)
        le += b"".join(e.to_bytes(2, "big") for e in entradas)
    datos["menu_logo_celdas"] = bytes(lc)
    datos["menu_logo_entradas"] = bytes(le)
    for k, v in datos.items():
        (carpeta / (k + ".bin")).write_bytes(v)
    mapa = lambda t: [t.index(c) + 1 if c in t else 0 for c in range(256)]
    t = ["    .section .rodata", "    .even",
         "    .globl menu_letras22, menu_letras16, menu_puntos, menu_zoom, menu_zoom_info, menu_logo_celdas",
         "    .globl menu_logo_entradas, menu_logo_info, menu_mapa22, menu_mapa16, menu_color_estrella",
         "    .globl menu_cuentas, menu_letras22s, menu_linea22, menu_paletas", "menu_cuentas:", "    .word %d, %d" % (n22, n16)]
    t.append("menu_zoom_info:")         # por zoom 1-15: desplazamiento (largo), ancho y alto en celdas
    for off, cw, ch in zinfo:
        t.append("    .long 0x%X" % off)
        t.append("    .byte %d, %d" % (cw, ch))
    t.append("menu_logo_info:")         # por zoom 1-16: primera celda, celdas, primera entrada, fila, filas, col, cols
    for v in linfo:
        t.append("    .word %s" % ", ".join(str(x) for x in v))
    for nombre, tb in (("menu_mapa22", t22), ("menu_mapa16", t16)):
        t.append("%s:" % nombre)         # carácter -> letra + 1 (0 = no está)
        mp = mapa(tb)
        t.extend("    .byte %s" % ", ".join(str(v) for v in mp[i:i + 16]) for i in range(0, 256, 16))
    t.append("menu_linea22:")            # línea de paleta de cada celda de menu_letras22s
    t.extend("    .byte %s" % ", ".join(str(n) for _, n in suaves[i:i + 6]) for i in range(0, len(suaves), 6))
    t.append("menu_paletas:")            # líneas 1-3: colores del juego de donde salen rojo y azul (<< 4) y verde
    for lin in LINEAS:
        rv = [(v, v) if v < MEDIO else PARES[(v - MEDIO) // 2][::1 if v & 1 else -1] for v in lin]
        t.append("    .byte %s" % ", ".join(str(a << 4 | b) for a, b in rv))
    t.append("menu_color_estrella:")
    t.append("    .byte %s" % ", ".join(str(m[COLOR_ESTRELLA + i]) for i in range(8)))
    for k in datos:
        t.append("    .balign 2")
        t.append("%s:" % k)
        t.append('    .incbin "%s"' % (carpeta / (k + ".bin")).as_posix())
    resumen = "menús: %d+%d letras, zoom %d KB, logotipo %d celdas (%s)" % (
        n22, n16, len(zoom) // 1024, len(lc) // 32, " ".join(str(v[1]) for v in linfo))
    return t, resumen
