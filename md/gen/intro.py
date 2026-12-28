# SPDX-License-Identifier: GPL-3.0-or-later
"""La intro del disco 1 (logotipos de Imageworks y The Bitmap Brothers, el de Xenon 2) para la Mega Drive.

Se usa la intro del jugador (intro.bin, ya descifrada por el importador del port de PC, cargada en $400). Su código
de secuencia se ejecuta tal cual, movido a la ROM; lo que dibujaba en la pantalla del Amiga lo hace port/intro.c con
planos y sprites del VDP:
  - $C80 cambio de pantallas, $CD4 / $CE2 imagen entera de 4 planos, $D1A imagen reducida (zoom de 32 tamaños de un
    logotipo o una letra de 2 planos), $E6C borrado, $F56 línea de letras de 16x16: se sustituyen por un jmp al
    controlador;
  - el resto (secuencia, fundidos de paleta, espera del disparo) se queda, con sus direcciones cambiadas: variables
    ($B00-$FFF) a la RAM en SOMBRA + dirección (abs.w), textos ($149E-$1527: la intro los corta y los repone) a la
    RAM, código a la ROM, registros del Amiga a HW_BASE, la música ($B010 / $B02C) y la salida al juego ($64194) al
    controlador. Las direcciones de los gráficos ($1528-$B00F) se quedan: el controlador las reconoce.
Al construir se preparan los patrones de lo que se ve entero: las letras (sprites de 16x16), el cuadro de arriba
($7550, 320x94: plano B) y los logotipos de 4 planos (sprites o plano A). Lo reducido se calcula en la consola, en cada
imagen, al tamaño de ese instante.

Todo sale de la copia del jugador: se escribe solo en la carpeta de construcción.
"""
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import reensamblar  # noqa: E402  (decodificador y posición de los campos)
import recomp  # noqa: E402

BASE = 0x400
COPIA_HASTA = 0x39E0           # código, textos, letra y logotipos de 2 planos
ENTRADA = 0x125C               # $1254 empieza con un resto de la protección (eori.l a $24): se salta
VARS = (0xB00, 0x1000)         # variables (abs.w) -> SOMBRA + dirección
TEXTOS = (0x149E, 0x1528)      # textos y tabla de letras -> SOMBRA + dirección (se cortan y reponen)
GRAFICOS = (0x1528, 0xB010)
PANTALLAS = (0x70000, 0x78000)
LETRA, TABLA_LETRAS = 0x1528, 0x150B
NLETRAS = 28
# Rutinas que se sustituyen (entrada -> símbolo del controlador)
SUSTITUTOS = {0xC80: "intro_e_cambio", 0xCD4: "intro_e_entero", 0xCE2: "intro_e_entero4", 0xD1A: "intro_e_zoom",
              0xE6C: "intro_e_borrar", 0xF56: "intro_e_texto"}
# Llamadas fuera de la intro
FUERA = {0xB010: "intro_e_musica", 0xB01E: "intro_e_nada", 0xB02C: "intro_e_nada", 0x64194: "intro_e_salir"}
# Código que se queda (se recorre instrucción a instrucción)
TRAMOS = [(0xC4A, 0xC4C), (0xEBA, 0xF56), (0xF9E, 0x1254), (ENTRADA, 0x149E)]
# Imágenes de 4 planos (las de 2 planos de los logotipos están en (2p - $1C28) * 2 + $39E0): dirección, ancho, alto
LOGOS = [(0x1C28, 96, 75), (0x2330, 80, 81), (0x2984, 80, 103), (0x3190, 64, 133)]
CUADRO = (0x7550, 320, 94)


def logo4(a2):
    return (a2 - 0x1C28) * 2 + 0x39E0


def w16(m, a):
    return m[a - BASE] << 8 | m[a - BASE + 1]


def filas_4p(m, a, w, h):
    g = (w + 15) // 16
    img = []
    for y in range(h):
        fila = []
        for k in range(g):
            p = [w16(m, a + (y * g + k) * 8 + 2 * q) for q in range(4)]
            for b in range(15, -1, -1):
                fila.append(sum(((p[q] >> b) & 1) << q for q in range(4)))
        img.append(fila[:w])
    return img


def filas_2p(m, a, w, h):
    g = (w + 15) // 16
    img = []
    for y in range(h):
        fila = []
        for k in range(g):
            p = [w16(m, a + (y * g + k) * 4 + 2 * q) for q in range(2)]
            for b in range(15, -1, -1):
                fila.append(((p[0] >> b) & 1) | (((p[1] >> b) & 1) << 1))
        img.append(fila[:w])
    return img


def celda(img, x0, y0):
    out = bytearray()
    for y in range(y0, y0 + 8):
        fila = img[y] if y < len(img) else []
        for x in range(x0, x0 + 8, 2):
            a = fila[x] if x < len(fila) else 0
            b = fila[x + 1] if x + 1 < len(fila) else 0
            out.append(a << 4 | b)
    return bytes(out)


def bandas(img, w, h):
    """Celdas en el orden de port/intro.c: bandas de 4 filas de celdas; en cada una, columna a columna (así un trozo
    de hasta 4x4 celdas es un sprite: columna a columna, como los lee el VDP)."""
    cw, ch = (w + 7) // 8, (h + 7) // 8
    out = bytearray()
    for b in range(0, ch, 4):
        hb = min(4, ch - b)
        for cx in range(cw):
            for cy in range(b, b + hb):
                out += celda(img, cx * 8, cy * 8)
    return bytes(out), cw, ch


def generar(intro_bin, obj):
    """Devuelve (líneas de ensamblador de las tablas, arreglos para después de enlazar, resumen)."""
    m = bytearray(Path(intro_bin).read_bytes())
    assert len(m) > GRAFICOS[1] - BASE, "intro.bin demasiado corto"
    assert bytes(m[TABLA_LETRAS - BASE:TABLA_LETRAS - BASE + NLETRAS]) == b"ABCDEFGHIJKLMNOPQRSTUVWXYZpc", \
        "esta intro.bin no es la de la versión PAL SPS 0297"
    img = recomp.Image("intro", BASE, bytes(m))
    blob = bytearray(m[:COPIA_HASTA - BASE])
    arreglos = []                       # (desplazamiento en el bloque, bytes, clase, valor)
    for a, s in SUSTITUTOS.items():
        blob[a - BASE:a - BASE + 2] = b"\x4E\xF9"
        arreglos.append((a - BASE + 2, 4, "sim", s))
    raros = []
    for lo, hi in TRAMOS:
        a = lo
        while a < hi:
            ins = recomp.instruction(img, a)
            assert ins is not None, "intro: no sé decodificar $%X" % a
            d, _ = ins
            _, campos = reensamblar.fields_of(img, a, d.length)
            for off, n, val, cls in campos:
                p = a - BASE + off
                if cls == "pcrel":
                    continue
                if n == 2:
                    if VARS[0] <= val < VARS[1]:
                        blob[p:p + 2] = (val | 0x8000).to_bytes(2, "big")
                    else:
                        raros.append((a, val))
                    continue
                if BASE <= val < TEXTOS[0]:
                    arreglos.append((p, 4, "codigo", val - BASE))
                elif TEXTOS[0] <= val < TEXTOS[1]:
                    arreglos.append((p, 4, "ram", val))
                elif GRAFICOS[0] <= val < GRAFICOS[1] or val in PANTALLAS:
                    pass
                elif 0xDFF000 <= val < 0xDFF200:
                    arreglos.append((p, 4, "hw", val - 0xDFF000))
                elif 0xBFE001 <= val <= 0xBFEF01 and (val & 0xFF) == 1:
                    arreglos.append((p, 4, "hw", 0x200 + ((val >> 8) & 0xF)))
                elif val in FUERA:
                    arreglos.append((p, 4, "sim", FUERA[val]))
                else:
                    raros.append((a, val))
            a += d.length
    if raros:
        raise SystemExit("intro: direcciones que no sé mover: " + ", ".join("$%X en $%X" % (v, a) for a, v in raros))
    (obj / "intro_codigo.bin").write_bytes(blob)

    # Patrones enteros: letras (2x2 celdas), cuadro, logotipos de 4 planos
    letras = bytearray()
    for k in range(NLETRAS):
        g = filas_2p(m, LETRA + 64 * k, 16, 16)
        cel, _, _ = bandas(g, 16, 16)
        letras += cel
    enteras = bytearray()
    tabla = []                          # (2 planos o 0, 4 planos, ancho, alto, celdas desde, columnas, filas)
    for a2, w, h in LOGOS:
        cel, cw, ch = bandas(filas_4p(m, logo4(a2), w, h), w, h)
        tabla.append((a2, logo4(a2), w, h, len(enteras) // 32, cw, ch))
        enteras += cel
    a4, w, h = CUADRO
    cel, cw, ch = bandas(filas_4p(m, a4, w, h), w, h)
    tabla.append((0, a4, w, h, len(enteras) // 32, cw, ch))
    enteras += cel
    (obj / "intro_letras.bin").write_bytes(letras)
    (obj / "intro_enteras.bin").write_bytes(enteras)

    t = ["    .section .rodata", "    .even",
         "    .globl intro_codigo, intro_letras, intro_enteras, intro_tabla, intro_ntabla, intro_celdas_enteras",
         "    .globl intro_esparcir",
         "intro_codigo:", '    .incbin "%s"' % (obj / "intro_codigo.bin").as_posix(), "    .even",
         "intro_letras:", '    .incbin "%s"' % (obj / "intro_letras.bin").as_posix(), "    .even",
         "intro_enteras:", '    .incbin "%s"' % (obj / "intro_enteras.bin").as_posix(), "    .even",
         "intro_esparcir:"]
    for b in range(256):                # cada byte de un plano en 8 bytes de 0 o 1 (port/intro.c: preparar)
        t.append("    .byte " + ",".join(str((b >> (7 - i)) & 1) for i in range(8)))
    t.append("intro_tabla:")
    for e in tabla:
        t.append("    .word 0x%X, 0x%X, %d, %d, %d, %d, %d" % e)
    t += ["intro_ntabla: .word %d" % len(tabla), "intro_celdas_enteras: .word %d" % (len(enteras) // 32)]
    resumen = "intro: código %d bytes, %d arreglos; letras %d celdas, imágenes enteras %d celdas (%d KB en total)" % (
        len(blob), len(arreglos), len(letras) // 32, len(enteras) // 32,
        (len(blob) + len(letras) + len(enteras)) // 1024)
    return t, arreglos, resumen


def aplicar(rom, base, arreglos, sym, sombra, hw):
    """Pone las direcciones de después de enlazar en el código de la intro (en la ROM desde base)."""
    for p, n, cls, v in arreglos:
        if cls == "sim":
            x = sym[v]
        elif cls == "codigo":
            x = base + v
        elif cls == "ram":
            x = sombra + v
        else:
            x = hw + v
        rom[base + p:base + p + n] = x.to_bytes(n, "big")
