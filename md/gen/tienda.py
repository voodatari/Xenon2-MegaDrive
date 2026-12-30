#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""La tienda (módulo 6 del disco 2) con el hardware del VDP: lo que su código dibuja en la pantalla del Amiga se lleva
a planos y sprites. Se ejecuta en el PC del jugador desde sus discos (lo llama construir.py); no guarda nada del juego
en el repositorio.

- Fondo (plano B): lo que la tienda dibuja al empezar ($54E32-$54EB6: rejilla de casillas, marcos y paneles), las
  persianas cerradas de las casillas (como sprites, 5 por línea más la puerta del vendedor pasan de 320 puntos) y la
  cara del vendedor ($56912: frente, boca y barbilla). La boca tiene 4 imágenes: el mapa del plano cambia sus filas.
- Sprites: el resto de bobs de la tienda, cada objeto ya puesto sobre el fondo de su casilla (una casilla = un sprite,
  si no, cinco casillas en una línea llenan los 320 puntos de sprites de la línea), las persianas en cada posición
  (sus tiras de $56912 ya recortadas), el ruido de las casillas vacías y el punto del final.
- Letras de 8x8 ($63FEE) y cifras del dinero ($1981E), en el formato de los tiles: la consola las pone en el plano A.

Los gráficos se leen de la ROM reubicada (las direcciones del módulo son las de la consola: Amiga + base - $54E00).
"""
from pathlib import Path

MOD6 = None          # base del módulo 6 en la ROM (consola.json)
W, H = 320, 200


def ini(base):
    global MOD6
    MOD6 = base


def md(a):
    """Dirección del Amiga -> de la consola (el módulo 6 está en la ROM en MOD6)."""
    return a - 0x54E00 + MOD6 if a >= 0x54E00 else a


def palabra(m, a):
    return m[a] << 8 | m[a + 1]


def larga(m, a):
    return palabra(m, a) << 16 | palabra(m, a + 2)


def s16(v):
    return v - 0x10000 if v & 0x8000 else v


# ---- dibujo como el Amiga (índices de color; None = transparente) ------------------------------------------------

def bob_px(m, a):
    """(hx, hy, ancho, alto, píxeles[y][x] con None donde la máscara es 0)."""
    hx, hy, ancho, alto = s16(palabra(m, a)), s16(palabra(m, a + 2)), palabra(m, a + 4), palabra(m, a + 6) + 1
    pb = (ancho + 15) // 16 * 2
    d = a + 8
    px = []
    for j in range(alto):
        r = d + j * 5 * pb
        fila = []
        for i in range(ancho):
            b, c = 7 - (i & 7), i >> 3
            if (m[r + 4 * pb + c] >> b) & 1:
                fila.append(sum(((m[r + k * pb + c] >> b) & 1) << k for k in range(4)))
            else:
                fila.append(None)
        px.append(fila)
    return hx, hy, ancho, alto, px


def pegar(img, x0, y0, px, recorte=W):
    for j, fila in enumerate(px):
        y = y0 + j
        if not 0 <= y < H:
            continue
        for i, v in enumerate(fila):
            x = x0 + i
            if v is not None and 0 <= x < recorte:
                img[y * W + x] = v


def bob(m, img, a, x, y):
    hx, hy, _, _, px = bob_px(m, a)
    pegar(img, x - hx, y - hy, px)


def copia(m, img, a, off, palabras, lineas):
    """$55200: palabras x lineas de la imagen a (4 planos por palabra) en el desplazamiento off de la pantalla."""
    y0, x0 = off // 160, (off % 160) * 8
    for j in range(lineas):
        for wd in range(palabras):
            v = [palabra(m, a + 2 * k) for k in range(4)]
            a += 8
            for i in range(16):
                img[(y0 + j) * W + x0 + wd * 16 + i] = sum(((v[k] >> (15 - i)) & 1) << k for k in range(4))


def tira_px(m, a, lineas):
    """$56912: 7 palabras por línea (x 208-319); se quedan x 215-310 (96 puntos), opacos."""
    out = []
    for j in range(lineas):
        fila = []
        for wd in range(7):
            v = [palabra(m, a + 2 * k) for k in range(4)]
            a += 8
            for i in range(16):
                fila.append(sum(((v[k] >> (15 - i)) & 1) << k for k in range(4)))
        out.append(fila[7:103])
    return out


# Lo que dibuja la tienda al empezar y la cara (Amiga)
REJILLA = (0x5BDBC, 0x5C0EC)
PIEZAS = 0x55224
BOB_2J = (0x5CD4C, 0xC1, 0xBC)
CARA = (0x5F43E, 9, 52)                  # frente: (imagen, y, líneas)
BOCA = (0x601CE, 61, 34, 1904)           # 4 imágenes seguidas
BARBILLA = (0x5FF9E, 95, 10)
TIRA_X = 215
PERSIANA = 0x59F88                       # casilla cerrada (estado -9): 32x28 opacos, sin sprite
FONDO_CASILLA = 0x57924                  # $56ABA: fondo de las casillas con objeto
LETRAS = 0x63FEE                         # 8x8, desde ' '
CIFRAS = 0x1981E                         # 8x8, 0-9 (residente)


def fondo(m, boca=0, dos=False):
    img = [0] * (W * H)
    for y in range(0, 0xA4, 0x29):
        for x in range(0, 0xCD, 0x29):
            for g in REJILLA:
                bob(m, img, md(g), x, y)
    a = md(PIEZAS)
    while larga(m, a):
        copia(m, img, larga(m, a), palabra(m, a + 4), palabra(m, a + 6) + 1, palabra(m, a + 8) + 1)
        a += 10
    for y in range(0, 0xA4, 0x29):              # (los paneles pisan la última columna; un sprite opaco tapa las abiertas)
        for x in range(0, 0xCD, 0x29):
            bob(m, img, md(PERSIANA), x + 4, y + 4)
    if dos:
        bob(m, img, md(BOB_2J[0]), BOB_2J[1], BOB_2J[2])
    for src, y, n in (CARA, BARBILLA):
        for j, fila in enumerate(tira_px(m, md(src), n)):
            img[(y + j) * W + TIRA_X:(y + j) * W + TIRA_X + 96] = fila
    for j, fila in enumerate(tira_px(m, md(BOCA[0]) + boca * BOCA[3], BOCA[2])):
        img[(BOCA[1] + j) * W + TIRA_X:(BOCA[1] + j) * W + TIRA_X + 96] = fila
    # el panel (x 215-310, líneas 114-182) siempre está borrado en negro o tapado por su persiana (un sprite)
    for y in range(114, 183):
        img[y * W + TIRA_X:y * W + TIRA_X + 96] = [0] * 96
    return img


# ---- tiles -------------------------------------------------------------------------------------------------------

def celda_img(img, cx, cy, ancho=W):
    return tuple(img[(cy * 8 + j) * ancho + cx * 8 + i] for j in range(8) for i in range(8))


def celda_bytes(px):
    return bytes((px[k] << 4) | px[k + 1] for k in range(0, 64, 2))


def volteos(px):
    h = tuple(px[j * 8 + 7 - i] for j in range(8) for i in range(8))
    v = tuple(px[(7 - j) * 8 + i] for j in range(8) for i in range(8))
    hv = tuple(px[(7 - j) * 8 + 7 - i] for j in range(8) for i in range(8))
    return ((px, 0), (h, 0x800), (v, 0x1000), (hv, 0x1800))


class Celdas:
    """Tiles sin repetir (con volteos). Índice 0 = la celda vacía."""

    def __init__(self):
        self.lista = [tuple([0] * 64)]
        self.idx = {self.lista[0]: 0}

    def entrada(self, px):
        for p, f in volteos(px):
            if p in self.idx:
                return self.idx[p] | f
        self.idx[px] = len(self.lista)
        self.lista.append(px)
        return self.idx[px]


# ---- sprites -----------------------------------------------------------------------------------------------------

class Grafico:
    """Imagen de un sprite: píxeles (None transparente), desplazamiento del rectángulo respecto al punto de anclaje."""

    def __init__(self, px, dx, dy):
        self.px, self.dx, self.dy = px, dx, dy
        self.h = len(px)
        self.w = max(len(f) for f in px) if px else 0
        self.opaco = all(v is not None for f in px for v in f) and all(len(f) == self.w for f in px)

    def colores(self):
        return {v for f in self.px for v in f if v is not None}


def compuesto(m, item):
    """Objeto sobre el fondo de su casilla, como lo dibuja $569BC: el fondo en (x, y), el objeto centrado."""
    _, _, bw, bh, bpx = bob_px(m, md(FONDO_CASILLA))
    hx, hy, iw, ih, ipx = bob_px(m, item)
    ox, oy = -((iw >> 1) - 16), -((ih >> 1) - 14)
    x0, y0 = min(0, ox), min(0, oy)
    x1, y1 = max(bw, ox + iw), max(bh, oy + ih)
    px = [[None] * (x1 - x0) for _ in range(y1 - y0)]
    for j, f in enumerate(bpx):
        for i, v in enumerate(f):
            px[j - y0][i - x0] = v
    for j, f in enumerate(ipx):
        for i, v in enumerate(f):
            if v is not None:
                px[oy + j - y0][ox + i - x0] = v
    return Grafico(px, x0, y0)


def ruido(semilla):
    """Ruido de una casilla vacía ($56C10: 32x28, color 7 o fondo)."""
    s = semilla * 2654435761 & 0xFFFFFFFF
    px = []
    for _ in range(28):
        fila = []
        for _ in range(32):
            s = (s * 1103515245 + 12345) & 0xFFFFFFFF
            fila.append(7 if (s >> 16) & 1 else 0)
        px.append(fila)
    return Grafico(px, 0, 0)


def piezas(g):
    """Trozos de hasta 32x32 (dx, dy, ancho en celdas, alto en celdas), sin los vacíos."""
    out = []
    for by in range(0, g.h, 32):
        for bx in range(0, g.w, 32):
            cw, ch = min(4, (g.w - bx + 7) // 8), min(4, (g.h - by + 7) // 8)
            if any(g.px[y][x] is not None for y in range(by, min(g.h, by + 32))
                   for x in range(bx, min(len(g.px[y]), bx + 32))):
                out.append((bx, by, cw, ch))
    return out


def celdas_pieza(g, bx, by, cw, ch, opaco0):
    """Bytes de las celdas de un trozo (columnas de arriba abajo, el orden del VDP)."""
    out = bytearray()
    for c in range(cw):
        for r in range(ch):
            px = []
            for j in range(8):
                y = by + r * 8 + j
                for i in range(8):
                    x = bx + c * 8 + i
                    v = g.px[y][x] if y < g.h and x < len(g.px[y]) else None
                    px.append(0 if v is None else (opaco0 if v == 0 else v))
            out += celda_bytes(px)
    return bytes(out)


def generar(rom, base6, carpeta):
    """(líneas de ensamblador, resumen). rom: la ROM reubicada (el juego y los módulos en sus sitios)."""
    ini(base6)
    m = rom
    carpeta = Path(carpeta)
    # ---- fondo y variantes
    imgs = [fondo(m, k) for k in range(4)] + [fondo(m, 0, True)]
    cel = Celdas()
    mapas = [[cel.entrada(celda_img(img, cx, cy)) for cy in range(25) for cx in range(40)] for img in imgs]
    base = mapas[0]
    parches = [[(i, v) for i, v in enumerate(mp) if v != base[i]] for mp in mapas[1:]]
    # ---- sprites
    graf = {}                                   # clave -> Grafico
    claves_txt = Path(__file__).with_name("claves_tienda.txt")
    bobs = sorted({int(l.split()[0], 16) for l in claves_txt.read_text(encoding="utf-8").splitlines()
                   if l.strip() and not l.startswith("#")})
    objetos = sorted({int(l.split()[0], 16) for l in claves_txt.read_text(encoding="utf-8").splitlines()
                      if l.strip() and not l.startswith("#") and "objeto" in l})
    def razonable(a6):
        hx, hy, w, h = s16(palabra(m, a6)), s16(palabra(m, a6 + 2)), palabra(m, a6 + 4), palabra(m, a6 + 6) + 1
        return 0 < w <= 112 and 0 < h <= 200 and -96 <= hx <= 96 and -96 <= hy <= 96
    bobs = [a for a in bobs if razonable(md(a))]
    objetos = [a for a in objetos if razonable(md(a))]
    for a in bobs:
        a6 = md(a)
        hx, hy, w, h, px = bob_px(m, a6)
        graf[a6] = Grafico(px, -hx, -hy)
    for a in objetos:
        graf[md(a) | 0x01000000] = compuesto(m, md(a))
    # la puerta del vendedor (mitad de arriba y de abajo) y la persiana del panel, enteras: la consola las desliza
    for a, n in ((0x61F8E, 40), (0x6284E, 40), (0x6310E, 68)):
        graf[md(a) | n << 24 | 0x80000000] = Grafico(tira_px(m, md(a), n), 0, 0)
    ruidos = [ruido(i) for i in range(8)]
    # casillas abriéndose o cerrándose: dos "ranuras" de la VRAM que la consola compone en cada imagen (persiana
    # subida lo que toque y ruido debajo). Aquí solo cuentan sus colores, para elegir su línea de paleta.
    persiana = bob_px(m, md(PERSIANA))[4]
    ranura = Grafico([[0, 7] + persiana[0][2:]] + persiana[1:], 0, 0)
    punto = Grafico([[5, 7, 7, 5], [7, 7, 7, 7], [5, 7, 7, 5]], 0, 0)
    # trío de colores para el negro opaco: los tres menos usados (sin el 0) entre los sprites que lo necesitan
    from collections import Counter
    uso = Counter()
    for g in graf.values():
        uso.update(v for f in g.px for v in f if v is not None)
    trio = sorted(range(1, 16), key=lambda c: (uso[c], c))[:3]
    claves = sorted(graf)
    lista = [graf[k] for k in claves] + ruidos + [ranura, ranura] + [punto]
    gid_t, pz_t, datos = [], [], bytearray()
    sin_linea = 0
    compuestos = {id(graf[k]) for k in claves if k & 0x01000000 and not k & 0x80000000}
    for g in lista:
        linea = 0
        cols = g.colores()
        if 0 in cols:
            for k in (1, 2, 3):
                if trio[k - 1] not in cols:
                    linea = k
                    break
            else:
                sin_linea += 1
        opaco0 = trio[linea - 1] if linea else 0
        if g is ranura:
            assert linea, "ranura sin negro opaco"
            opaco_ranura = opaco0
        c0 = len(datos) // 32
        p0 = len(pz_t)
        for bx, by, cw, ch in piezas(g):
            off = len(datos) // 32 - c0
            datos += celdas_pieza(g, bx, by, cw, ch, opaco0)
            assert -128 <= g.dx + bx < 128 and -128 <= g.dy + by < 128 and off < 256
            pz_t.append((g.dx + bx, g.dy + by, (cw - 1) << 2 | (ch - 1), off))
        ncel = len(datos) // 32 - c0
        assert ncel <= 255 and g.w <= 255 and g.h <= 255
        # bit 1: objeto sobre el fondo de su casilla (port/tienda.c le da un sitio fijo en la VRAM)
        casilla = 2 if id(g) in compuestos and ncel == 16 else 0
        gid_t.append((c0, ncel, len(pz_t) - p0, p0, g.w, g.h, (1 if g.opaco else 0) | casilla, linea, g.dx, g.dy))
    # la persiana y 4 ruidos, por columnas de 8 puntos (28 filas de 4 bytes): trozos de esto van a las ranuras
    def columnas(px):
        return b"".join(bytes(((px[y][x] or opaco_ranura) << 4) | (px[y][x + 1] or opaco_ranura)
                              for x in range(8 * c, 8 * c + 8, 2)) for c in range(4) for y in range(28))
    (carpeta / "tienda_persiana.bin").write_bytes(b"".join(columnas(p) for p in [persiana] + [r.px for r in ruidos[:4]]))
    # ---- letras y cifras (filas de 4 bytes: 8 puntos de 4 bits)
    def glifo(a):
        out = bytearray()
        for j in range(8):
            p = [m[a + j * 4 + k] for k in range(4)]
            px = [sum(((p[k] >> (7 - i)) & 1) << k for k in range(4)) for i in range(8)]
            out += bytes((px[i] << 4) | px[i + 1] for i in range(0, 8, 2))
        return bytes(out)
    letras = b"".join(glifo(md(LETRAS) + 32 * c) for c in range(64))
    cifras = b"".join(glifo(CIFRAS + 32 * c) for c in range(10))

    (carpeta / "tienda_fondo.bin").write_bytes(b"".join(celda_bytes(p) for p in cel.lista))
    (carpeta / "tienda_spr.bin").write_bytes(bytes(datos))
    # número de dibujo de cada celda (las iguales, el mismo): de un paso al siguiente una casilla solo cambia unas 4 de
    # sus 16 celdas, y solo esas se suben
    vistas = {}
    (carpeta / "tienda_ids.bin").write_bytes(b"".join(
        vistas.setdefault(bytes(datos[i:i + 32]), len(vistas)).to_bytes(2, "big") for i in range(0, len(datos), 32)))
    t = ["    .section .rodata", "    .even",
         "    .globl tienda_fondo_n, tienda_fondo_mapa, tienda_parches, tienda_trio, tienda_ngid, tienda_claves",
         "    .globl tienda_clave_gid, tienda_hash, tienda_gid, tienda_piezas, tienda_letras, tienda_digitos, tienda_nclaves",
         "    .globl tienda_fondo_celdas, tienda_spr_celdas, tienda_persiana, tienda_spr_ids",
         "tienda_fondo_n: .word %d" % len(cel.lista),
         "tienda_trio: .byte %d, %d, %d, 0" % tuple(trio),
         "tienda_nclaves: .word %d" % len(claves),
         "tienda_ngid: .word %d" % len(lista),
         "tienda_fondo_mapa:"]
    t += ["    .word " + ", ".join("0x%X" % v for v in base[i:i + 20]) for i in range(0, 1000, 20)]
    # parches: boca 1-3 y dos jugadores; cada uno: .word n, luego n pares (índice, entrada)
    t.append("tienda_parches:")
    for p in parches:
        t.append("    .word %d" % len(p))
        t += ["    .word %d, 0x%X" % iv for iv in p]
    t.append("tienda_claves:")
    t += ["    .long 0x%X" % k for k in claves]
    t.append("tienda_clave_gid:")
    t += ["    .word %d" % i for i in range(len(claves))]
    # de clave a imagen sin buscar: tabla de 1024 sitios (el producto y el número de bits, como en port/tienda.c)
    hsh = [0xFFFF] * 1024
    assert len(claves) < 768
    for i, k in enumerate(claves):
        h = ((((k & 0xFFFF) ^ (k >> 16)) * 0x9E37) & 0xFFFF) >> 6
        while hsh[h] != 0xFFFF:
            h = (h + 1) & 1023
        hsh[h] = i
    t.append("tienda_hash:")
    t += ["    .word " + ", ".join("0x%X" % v for v in hsh[i:i + 16]) for i in range(0, 1024, 16)]
    t.append("tienda_gid:")             # celda, ncel, npz, pz, ancho, alto, opaco, línea, dx, dy (12 bytes)
    t += ["    .word %d\n    .byte %d, %d\n    .word %d\n    .byte %d, %d, %d, %d, %d, %d" % g for g in gid_t]
    t.append("tienda_piezas:")
    t += ["    .byte %d, %d, %d, %d" % p for p in pz_t]
    t.append("tienda_letras:")
    t += ["    .byte " + ", ".join(str(b) for b in letras[i:i + 32]) for i in range(0, len(letras), 32)]
    t.append("tienda_digitos:")
    t += ["    .byte " + ", ".join(str(b) for b in cifras[i:i + 32]) for i in range(0, len(cifras), 32)]
    t += ["    .balign 2", "tienda_spr_ids:", '    .incbin "%s"' % (carpeta / "tienda_ids.bin").as_posix()]
    t += ["    .balign 4096", "tienda_persiana:", '    .incbin "%s"' % (carpeta / "tienda_persiana.bin").as_posix()]
    t += ["    .balign 2", "tienda_fondo_celdas:", '    .incbin "%s"' % (carpeta / "tienda_fondo.bin").as_posix(),
          "    .balign 2", "tienda_spr_celdas:", '    .incbin "%s"' % (carpeta / "tienda_spr.bin").as_posix()]
    assert len(lista) <= 400, "port/tienda.c: NGID"
    mayor = max(g[1] for g in gid_t)
    resumen = ("tienda: fondo %d celdas (bocas %s, 2 jugadores %d), %d sprites en %d celdas (el mayor %d), "
               "trío %s, %d sin negro opaco" % (len(cel.lista), [len(p) for p in parches[:3]], len(parches[3]),
                                                len(lista), len(datos) // 32, mayor, trio, sin_linea))
    return t, resumen, imgs
