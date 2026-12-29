#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Construye la ROM de Xenon 2 para la Mega Drive a partir de los datos del jugador.

Pasos: (1) el reubicador ya dejó la imagen del juego para la consola en out/md/consola (rom_banco.bin y consola.json:
`python -I md/gen/reubicar.py --assets DIR --accesos DIR --consola --out out/md/consola`); (2) aquí se generan las
tablas del controlador (copias iniciales, reglas de carga, bytes originales que algunas instrucciones leen como dato),
se compila el controlador (md/port) con el gcc de SGDK, se juntan las dos partes y se aplican los parches de las
instrucciones que se sustituyen.

Todo lo generado lleva datos del juego: solo en out/ (nunca en el repo).

uso: python -I md/construir.py --assets DIR [--sgdk DIR] [--out DIR] [--mp3 FICHERO]

Con --mp3, la música es la grabada del port de PC (01-Megablast.mp3 de su carpeta music): se pasa a 8 bits a 26,4 kHz
(herramientas/musica/mp3_dac) y va en la ROM desde $280000, que pasa a ser de 8 MB con el mapa de Sega (port/musica.c,
port/musica.s80). Los puntos del bucle salen del ost.txt de esa carpeta (línea "level") o de --bucle.
"""
import argparse
import json
import shutil
import os
import struct
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DEFAULT_SGDK = Path(os.environ.get("X2MD_SGDK", ROOT.parent / "deps-md" / "sgdk"))
PORT = HERE / "port"
GEN = HERE / "gen"
sys.path.insert(0, str(HERE / "gen"))
import graficos  # noqa: E402
import catalogo  # noqa: E402
import menus  # noqa: E402
import tienda  # noqa: E402
import intro  # noqa: E402
import efectos  # noqa: E402

CFLAGS = ["-m68000", "-O2", "-g", "-fomit-frame-pointer", "-ffreestanding", "-fno-builtin", "-nostdlib",
          "-Wall", "-Wextra", "-std=gnu11", "-ffunction-sections", "-fdata-sections"]
CONTROLADOR_ROM_ALIGN = 0x1000      # (antes 64 KB: sobraban 64 KB de ceros antes de la música, en $280000)
ZONA_1P = 0xFF00AC              # copia del mapa del segundo jugador (Amiga $3BCAC, 12000 bytes; ver escena.c)
ORIGINAL = (0x400, 0x9660)      # bytes originales del residente (para los TRAP que leen código como dato)
SECTOR0 = 1                     # sectores del disco 2 que el juego lee tal cual (comprobación del disco)

# Parches: (módulo, dirección del Amiga, bytes que tiene que haber, bytes nuevos)
#   $921A disk_read_sectors -> jmp cargador (se rellena la dirección)
#   $22EE move.w $22B8(pc,d5.w),d5 -> trap #0; nop
#   nivel 3 $5636A tst.w (a1) -> trap #1; nivel 3 $5638C tst.w 0(a1,d3.w) -> trap #2; nop
#   $2048 lea VHPOSR,a0 -> lea contador V del VDP,a0; $2058 cmpi.b #2,(a0) -> cmpi.b #185,(a0): espera del haz antes de
#     cambiar de pantalla. El primer bucle (bit V8 de VPOSR, línea >= 256) se queda: ese bit lo pone la interrupción de
#     línea del controlador. El segundo (línea >= 258) mira el contador del VDP: 185 en PAL V30 (vblank en 240).
#     Mismas instrucciones y ciclos que en el Amiga.
PARCHES = [
    ("game", 0x2048, ("41F9", "HW", 0x006), bytes.fromhex("41F900C00008")),
    ("game", 0x2058, bytes.fromhex("0C10000265FA"), bytes.fromhex("0C1000B965FA")),
    ("game", 0x22EE, bytes.fromhex("3A3B50C8"), bytes.fromhex("4E404E71")),
    ("level3", 0x5636A, bytes.fromhex("4A51"), bytes.fromhex("4E41")),
    ("level3", 0x5638C, bytes.fromhex("4A713000"), bytes.fromhex("4E424E71")),
    # menú principal con cuatro líneas (la cuarta, OPTIONS: port/opciones.s): move.w #2,(sp) -> #3; cmpi.w #3,(sp) -> #4
    ("game", 0x8D6C, bytes.fromhex("3EBC0002"), bytes.fromhex("3EBC0003")),
    ("game", 0x8D88, bytes.fromhex("0C570003"), bytes.fromhex("0C570004")),
    # sin los carteles de carga (ENTERING SHOP, RELOADING LEVEL n y LOADING LEVEL n con su zoom): el cartucho no carga.
    # Al aparecer, solo su pantalla en negro (bsr $6FE8); al irse, nada (detrás ya hay otro bsr $6FE8).
    ("game", 0x9010, bytes.fromhex("6100FC4E"), bytes.fromhex("6100DFD6")),
    ("game", 0x9052, bytes.fromhex("6100FC3C"), bytes.fromhex("4E714E71")),
    ("game", 0x909A, bytes.fromhex("6100FBD4"), bytes.fromhex("6100DF4C")),
    ("game", 0x90FE, bytes.fromhex("6100FBA0"), bytes.fromhex("4E714E71")),
    ("game", 0x9190, bytes.fromhex("6100FADE"), bytes.fromhex("6100DE56")),
    ("game", 0x91E0, bytes.fromhex("6100FABE"), bytes.fromhex("4E714E71")),
    # y durante la carga, la VBL de siempre ($20C2): la de carga ($2098) redibuja el cartel (con su tamaño a 0, divide
    # por cero). Operando de los cuatro move.l #$2098,$6C.
    ("game", 0x8FC0, bytes.fromhex("00002098"), bytes.fromhex("000020C2")),
    ("game", 0x902E, bytes.fromhex("00002098"), bytes.fromhex("000020C2")),
    ("game", 0x90BA, bytes.fromhex("00002098"), bytes.fromhex("000020C2")),
    ("game", 0x91B0, bytes.fromhex("00002098"), bytes.fromhex("000020C2")),
]

# Enganches en las rutinas de dibujo (md/port/enganches.s): (módulo, dirección, bytes que tiene que haber,
# trampolín, ciclos de la instrucción original). 4 bytes -> jsr abs.w; 6 bytes -> jsr abs.l.
GANCHOS = [
    ("game", 0x17D6, ("2079", "CAB", 0), "eng_marco", 20),     # movea.l [cabecera+0].l,a0
    ("game", 0x202E, bytes.fromhex("2e3c00007800"), "eng_espera", 12),   # move.l #$7800,d7: empieza la espera
    ("game", 0x2034, bytes.fromhex("3038841C"), "eng_ocio", 12),     # move.w $41C.w,d0: bucle de la espera
    ("game", 0x205E, bytes.fromhex("20388406"), "eng_cambio", 16),   # move.l $406.w,d0
    ("game", 0x6C16, bytes.fromhex("45f900019a9e"), "eng_panel", 12),  # lea $19A9E,a2: fondo del marcador
    # bsr $107E de las rutinas de bobs, tras cargar d0 = x, d1 = y, a0 = gráfico: $128E (objeto) cae en $129A, y $E90
    # salta ahí con un gráfico suelto; lo mismo en blanco ($1370 -> $137C, $F14)
    ("game", 0x129A, bytes.fromhex("6100fde2"), "eng_grafico", 18),
    ("game", 0x137C, bytes.fromhex("6100fd00"), "eng_grafico_destello", 18),
    ("game", 0x1438, bytes.fromhex("30280020"), "eng_bob_detras", 12),     # objeto detrás del decorado
    # entradas de las rutinas que escriben el marcador (el Amiga lo escribe en las dos pantallas: se ve enseguida)
    ("game", 0x16C6, bytes.fromhex("51f88a6b"), "eng_marcador_energia", 16),   # sf $A6B.w (si hay que dibujar)
    ("game", 0x176E, bytes.fromhex("30388cca"), "eng_marcador_iconos", 12),    # move.w $CCA.w,d0
    # cifra de los puntos (también las que arrastra): adda.l #($53F00-$4B800),a4, que la reubicación deja en 0
    ("game", 0x67D2, bytes.fromhex("d9fc00000000"), "eng_marcador_cifra", 16),
    ("game", 0x668C, bytes.fromhex("4a788428"), "eng_marcador_inicio", 12),    # tst.w $428.w
    ("game", 0x0E8A, bytes.fromhex("4ef9000018b6"), "eng_tiles", 12),     # jmp $18B6: bloque de tiles de un objeto
    ("game", 0x0E96, bytes.fromhex("4ef900001bd0"), "eng_tiles_destello", 12),   # jmp $1BD0: lo mismo, en blanco
    # el bucle de dibujo de los objetos ($366A) llama al objeto a0: se apunta cuál es (interpolación)
    ("game", 0x3672, bytes.fromhex("22680006"), "eng_objeto", 16),       # movea.l 6(a0),a1
    # copia del mapa para el segundo jugador al empezar un nivel y su intercambio al cambiar de jugador: ese sitio es la
    # zona de las escenas (escena.c guarda solo los tiles que cada uno ha cambiado)
    ("game", 0x6F9A, bytes.fromhex("43f9") + ZONA_1P.to_bytes(4, "big"), "eng_copia_mapa", 12),   # lea $3BCAC,a1
    ("game", 0x6EA4, bytes.fromhex("43f9") + ZONA_1P.to_bytes(4, "big"), "eng_cambia_mapa", 12),  # lea $3BCAC,a1
    # bucle del movimiento en curva ($9740): lo mismo en la mitad de ciclos (es lo que más gasta con muchos enemigos)
    ("game", 0x9762, bytes.fromhex("45f9000098f6"), "eng_curva", 12),   # lea $98F6,a2
    # actualización de los objetos en una pasada (mover.s): bucle de las listas, movimiento con su caja y caja; no con
    # --exacto. tst.w (a0); beq; move.l $12(a0),-(sp) / bsr $9740; cmpi.w #4,(a0); bne / movem.l d0-d3/a1,-(sp); movea.l
    ("game", 0x3656, bytes.fromhex("4A50670E2F280012"), "eng_listas", 18),
    ("game", 0x9734, bytes.fromhex("610A0C5000046600"), "eng_mover", 18),
    ("game", 0x34EA, bytes.fromhex("48E7F04022680016"), "eng_caja", 48),
    # movea.l $B4C.w,a1; moveq #0,d1 / tst.w (a1); beq; movem.w $36(a1),d4-d7 / tst.w $430.w; bne; movem.w $36(a0),d0-d3
    ("game", 0x683C, bytes.fromhex("22788B4C7200"), "eng_cuenta", 20),
    ("game", 0x306E, bytes.fromhex("4A5167224CA900F0"), "eng_nave", 8),
    ("game", 0x5550, bytes.fromhex("4A78843066124CA8"), "eng_nave_caja", 12),
    # trabajo del juego hecho de otra forma con el mismo resultado (enganches.s, md/PLAN-FLUIDEZ.md); no con --exacto
    ("game", 0x3554, ("2279", "CAB", 0x38), "eng_sucesos", 20),      # movea.l [$54E38],a1: las tablas de sucesos
    ("game", 0x362E, bytes.fromhex("41F8843C"), "eng_formaciones", 8),  # lea $43C.w,a0: las formaciones
    # bucle de un punto contra las cajas de la lista $B4C ($30DE): lo mismo sin el movem.w de cada registro
    ("game", 0x30F6, bytes.fromhex("4ca900f00036"), "eng_colision", 32),   # movem.w $36(a1),d4-d7
    # ... y el índice por franjas con el que se evita recorrerla entera (enganches.s); no con --exacto
    # bucle de dibujo de las cinco listas de objetos: sus sprites se hacen según se recorren (objetos.s); no con --exacto
    ("game", 0x3606, bytes.fromhex("20788A88"), "eng_dibujo", 16),     # movea.l $A88.w,a0
    ("game", 0x35D4, bytes.fromhex("20788A88"), "eng_idx_no", 16),     # movea.l $A88.w,a0
    ("game", 0x35E4, bytes.fromhex("20788AEA"), "eng_idx_si", 16),     # movea.l $AEA.w,a0
    ("game", 0x95FC, bytes.fromhex("41F884FA"), "eng_idx_guarda", 8),  # lea $4FA.w,a0
    # pantallas fuera del juego (port/menu.c): lo que dibujan sus rutinas se lleva a planos y sprites
    ("game", 0x7EB6, bytes.fromhex("20788406"), "eng_menu_borrar", 16),      # movea.l $406.w,a0: borrar
    ("game", 0x6BD2, bytes.fromhex("41f90004c700"), "eng_menu_borrar_dos", 12),   # lea $4C700,a0: borrar las dos
    ("game", 0x7DE6, bytes.fromhex("20788406"), "eng_menu_logo", 16),        # logotipo entero
    ("game", 0x80A6, bytes.fromhex("22788406"), "eng_menu_imagen", 16),      # movea.l $406.w,a1: reducido
    ("game", 0x7F12, bytes.fromhex("20788406"), "eng_menu_texto", 16),       # línea de 16x22
    ("game", 0x7F64, bytes.fromhex("0c7800108e62"), "eng_menu_zoom", 16),    # cmpi.w #16,$7DDA.w: reducida
    ("game", 0x8B6A, bytes.fromhex("47f90000b666"), "eng_menu_fila16", 12),  # lea $B666,a3: fila de 16x16
    ("game", 0x85A4, bytes.fromhex("22788406"), "eng_menu_punto", 16),       # movea.l $406.w,a1: estrella
    ("game", 0x8FB0, bytes.fromhex("303c1f3f"), "eng_menu_copiar", 8),       # move.w #$1F3F,d0: copia
    # cuerpo de los rayos anchos ($64A0 rellena con la CPU entre sus dos extremos): add.w d1,d1; movea.l $406.w,a0
    ("game", 0x6522, bytes.fromhex("d24120788406"), "eng_rayo", 20),
    # rayo vertical de los enemigos del nivel 5 ($56A10: tapas con $E90 y cuerpo con la CPU): movea.l $406.w,a1
    ("level5", 0x56A5E, bytes.fromhex("22788406"), "eng_rayo_bajo", 16),
    # estrellas de un punto ($233A, tras moverlas con $22DA): movea.l $406.w,a1. Las hace el VDP (escena.c): en la ROM
    # normal el enganche va al principio de $233A y el juego ni las mueve (ver ESTRELLAS_ENTERO)
    ("game", 0x2346, bytes.fromhex("22788406"), "eng_estrellas", 16),
    # la tienda (port/tienda.c): se mira lo que dibuja y sigue igual
    ("level6", 0x54E32, bytes.fromhex("20788406"), "eng_tienda_entrar", 16),   # movea.l $406.w,a0: empieza
    ("level6", 0x54EB6, bytes.fromhex("20788406"), "eng_tienda_hecho", 16),    # copia del dibujo del principio
    ("level6", 0x56756, bytes.fromhex("20788406"), "eng_tienda_marco", 16),    # barras del marco
    ("level6", 0x55198, bytes.fromhex("20788406"), "eng_tienda_vaciar", 16),   # pantalla vacía del final
    ("level6", 0x56CB2, bytes.fromhex("20388c9a"), "eng_tienda_cifras", 16),   # move.l $C9A.w,d0: el dinero
    ("level6", 0x56C02, bytes.fromhex("30290002"), "eng_tienda_ruido", 12),    # move.w 2(a1),d0: ruido
    ("level6", 0x56D94, bytes.fromhex("41f90004c700"), "eng_tienda_letra", 12),   # lea $4C700,a0: una letra
    # menú de opciones y trucos (port/opciones.s)
    ("game", 0x8D48, bytes.fromhex("6100020c"), "eng_opciones_linea", 18),    # bsr $8F56: tras la línea de la música
    ("game", 0x8DB6, bytes.fromhex("301f5240"), "eng_opciones_elegir", 12),   # move.w (sp)+,d0; addq.w #1,d0
    ("game", 0x5D00, bytes.fromhex("4a788ca4"), "eng_inmune", 12),            # tst.w $CA4.w: muerte
    ("game", 0x5D6E, bytes.fromhex("4a788ca4"), "eng_inmune", 12),            # tst.w $CA4.w: daño
    ("game", 0x5E08, bytes.fromhex("30388cde6732"), "eng_inercia", 22),       # move.w $CDE.w,d0; beq (sin mando)
    ("game", 0x7852, bytes.fromhex("6100192a"), "eng_tramo_nivel", 18),      # bsr $917E: partida nueva, carga el nivel
    ("game", 0x785A, bytes.fromhex("6100f738"), "eng_tramo_punto", 18),      # bsr $6F94: prepara el nivel
] + [("level6", a, None, "eng_tienda_tira", 18)       # bsr $56912 (tira de 7 palabras por línea)
     for a in (0x5663A, 0x5664E, 0x5667A, 0x566B8, 0x566DC, 0x5690C)] + \
    [("level6", a, None, "eng_tienda_negro", 18)      # bsr $553F2 (borrado en negro)
     for a in (0x55368, 0x55374, 0x568FC)] + \
    [(m, a, ("33C1" if r == "d1" else "33C2", "HW", 0x96), "eng_dmacon_" + r, 16)   # move.w dN,$DFF096 (sonido.c)
     for m, a, r in (("game", 0x1A130, "d1"), ("game", 0x1A244, "d1"), ("game", 0x1A2E0, "d1"),
                     ("game", 0x1B30E, "d2"), ("game", 0x1B494, "d2"), ("game", 0x1B4FE, "d2"),
                     ("game", 0x1B5B2, "d2"), ("game", 0x1B5C8, "d2"), ("game", 0x1B5EE, "d2"),
                     ("game", 0x1B6C8, "d2"), ("level6", 0x64A6A, "d2"), ("level6", 0x64B10, "d2"),
                     ("level6", 0x64B7A, "d2"), ("level6", 0x64C2E, "d2"), ("level6", 0x64C44, "d2"),
                     ("level6", 0x64C6A, "d2"), ("level6", 0x64D44, "d2"))] + \
    [(m, a, ("33FC%04X" % v, "HW", 0x96), "eng_dmacon_%x" % v, 16)    # move.w #v,$DFF096 (20 ciclos: 16 + el nop)
     for m, a, v in (("game", 0x773E, 0x2F), ("game", 0x1A0C2, 0xF), ("game", 0x1A500, 0xF), ("level6", 0x647F6, 0xF))]
ESTRELLAS_ENTERO = ("game", 0x233A, bytes.fromhex("30388cd8"), "eng_estrellas", 12)    # move.w $CD8.w,d0
BSR_DESTINO = {"eng_tienda_tira": 0x56912, "eng_tienda_negro": 0x553F2}
# Coste para el banco de las instrucciones cambiadas por TRAP (move.w d8(pc,d5.w),d5; tst.w (a1); tst.w 0(a1,d3.w))
COSTE_TRAP = {0x22EE: 14, 0x5636A: 8, 0x5638C: 14}

# Música grabada (--mp3): dónde va en la ROM, enganches de music_init / music_stop (se entra con jmp: ver
# enganches.s) y frecuencia de salida (la del Z80 en PAL: reloj / 2016; en NTSC suena un 0,9 % más aguda).
MUSICA_ROM = 0x280000
MUSICA_TASA = 53203424 / 2016
MUSICA_GANCHOS = [
    ("game", 0x19F9E, bytes.fromhex("48E7F1FE61000058"), "eng_musica_ini", 114),   # movem.l ...,-(sp); bsr $19FFC
    ("game", 0x19FBA, bytes.fromhex("48E70010610000DA"), "eng_musica_fin", 34),    # movem.l a3,-(sp); bsr $1A09A
    # efectos con el FM (port/efectos.c): las órdenes que la VBL del juego lee de $414 (AUD2) y $418 (AUD1)
    ("game", 0x2170, bytes.fromhex("30388414"), "eng_efecto_aud2", 12),   # move.w $414.w,d0
    ("game", 0x2186, bytes.fromhex("30388418"), "eng_efecto_aud1", 12),   # move.w $418.w,d0
]
# La tienda y su controlador de sonido: $647A6 órdenes, $6478A parar (musica.c, efectos.c) y $6477C cada VBL (nada)
MUSICA_GANCHOS += [
    ("level6", 0x647A6, bytes.fromhex("48E7F1FE6100021A"), "eng_tienda_orden", 34),
    ("level6", 0x6478A, bytes.fromhex("48E700106100003E"), "eng_tienda_callar", 34),
]
MUSICA_PARCHES = [("level6", 0x6477C, bytes.fromhex("48E7F1FE"), bytes.fromhex("4E754E71"))]   # rts
# Trabajo del motor de sonido del Amiga que no sirve en la consola (md/PLAN-FLUIDEZ.md):
# - $1B536 espera 512 vueltas (5 142 ciclos) a que Paula pare el canal: dos veces por efecto y una al devolver el canal
#   a la música. No hay Paula: queda d0.w = $FFFF, como el dbf. La ROM de depuración cobra al juego esos ciclos (su
#   partida sigue a la del Amiga).
ESPERA_PAULA = ("game", 0x1B536, bytes.fromhex("303C020051C8FFFE"), bytes.fromhex("303CFFFF4E754E71"))
COSTE_ESPERA_PAULA = 5142
# - Con la música grabada (o sin sonido) la música del Amiga no se oye: la VBL no procesa sus 4 canales ($1A15C: como
#   cuando no suena, va directa al controlador de efectos, $1A14E, que efectos.c necesita). En la ROM de depuración no
#   (la partida sigue a la del Amiga); medir.py descuenta su zona (ajustes.txt).
SIN_MUSICA_AMIGA = ("game", 0x1A15C, bytes.fromhex("67F0"), bytes.fromhex("60F0"))
ZONA_MUSICA_AMIGA = 25          # la zona de medir.py
SALTOS = {"eng_listas", "eng_mover", "eng_caja", "eng_cuenta", "eng_nave", "eng_nave_caja", "eng_musica_ini", "eng_musica_fin", "eng_inercia", "eng_tienda_orden", "eng_tienda_callar"}
ZIG = ROOT.parent / "deps" / "zig" / "zig.exe"

ENV = dict(os.environ)


LEJANA_CELDA = 1                         # la de escena.c: detrás van los tiles del mapa
RAYO_ALTOS = list(range(1, 9)) + [32]


def rayo_filas(juego, base5):
    """Cuerpo de los rayos: la misma línea en todas sus filas, alineada a la izquierda.
    - 0-2: rayos anchos del jugador ($64A0), tabla $663A del juego: 5 palabras largas por ancho (máscara invertida y
      los 4 planos; 8, 12 y 16 puntos).
    - 3: rayo vertical de los enemigos del nivel 5 ($56A10), 12 puntos: inmediatos de $56A7A (máscara), $56A80 (plano
      0), $56A86 (planos 1 y 2) y $56A8C (plano 3) del módulo.
    Gráficos en el formato de los bobs del juego, de 1-8 y 32 líneas, para apuntarlos como trozos (escena.c)."""
    def pal(a):
        return int.from_bytes(juego[a:a + 2], "big")
    filas = []
    for w in range(3):
        v = [pal(0x663A + 20 * w + 4 * i) for i in range(5)]
        filas.append((8 + 4 * w, (v[1], v[2], v[3], v[4], v[0] ^ 0xFFFF)))
    m = base5 - 0x54E00
    filas.append((12, (pal(m + 0x56A82), pal(m + 0x56A88), pal(m + 0x56A88), pal(m + 0x56A8E), pal(m + 0x56A7C))))
    return filas


def jefe5_tiles(juego, base5):
    """{tile: (6, 23)} del cuerpo del jefe del nivel 5, que el juego pone en el mapa al empezar el combate ($55C4A: 18
    filas desde la 6 con 15 tiles de la tabla de $57666). Con sitio fijo, como los del mapa: en la caché de los objetos
    no caben todos a la vez."""
    a = base5 + 0x55C4A - 0x54E00
    tabla = base5 + 0x57666 - 0x54E00
    assert bytes(juego[a:a + 18]) == bytes.fromhex("7E1143F9") + tabla.to_bytes(4, "big") + \
        bytes.fromhex("20C130C1303C000E30D9"), "el mapa del jefe del nivel 5 no es el esperado"
    tids = {int.from_bytes(juego[tabla + i:tabla + i + 2], "big", signed=True) for i in range(0, 2 * 18 * 15, 2)}
    return {t: (6, 23) for t in tids if t}


def rayo_lista(juego, base5):
    """(símbolo, gráfico) de cada trozo, en el orden de rayo_graficos (el de sus direcciones)."""
    out = []
    for w, (ancho, v) in enumerate(rayo_filas(juego, base5)):
        fila = b"".join(x.to_bytes(2, "big") for x in v)
        out.extend(("rayo_%d_%d" % (w, h), bytes((0, 0, 0, 0, 0, ancho, 0, h - 1)) + fila * h) for h in RAYO_ALTOS)
    return out


def rayo_graficos(juego, base5):
    filas = rayo_filas(juego, base5)
    t = ["    .globl rayo_graficos", "    .even", "rayo_graficos:"]
    t.extend("    .long rayo_%d_%d" % (w, h) for w in range(len(filas)) for h in RAYO_ALTOS)
    for w, (ancho, v) in enumerate(filas):
        fila = "    .word 0x%04X, 0x%04X, 0x%04X, 0x%04X, 0x%04X" % v
        for h in RAYO_ALTOS:
            t.append("rayo_%d_%d:" % (w, h))
            t.append("    .word 0, 0, %d, %d" % (ancho, h - 1))
            t.extend([fila] * h)
    return t


def sonido_tablas(bin_dir, obj, cons, ta, z80_bin=None):
    """Lo que necesita port/sonido.c: el programa del Z80 (port/dac.s80, con el sjasm de SGDK), las tablas de volumen
    (((muestra * v) >> 6) + 128 para v = 0..64, indexadas por la muestra como byte sin signo), la de recorte (suma de los 4
    canales -512..511 -> la mitad, recortada a 8 bits, + $80 para el DAC) y dónde está en la ROM cada módulo de nivel
    (la tienda y el final traen muestras propias en el suyo)."""
    fuente = (PORT / "dac.s80").read_text(encoding="utf-8")
    if "TA equ 1024-5" not in fuente:
        raise SystemExit("port/dac.s80: no encuentro TA equ 1024-5")
    (obj / "dac.s80").write_text(fuente.replace("TA equ 1024-5", "TA equ 1024-%d" % ta), encoding="utf-8")
    r = subprocess.run([str(bin_dir / "sjasm.exe"), "dac.s80", "dac.bin", "dac.lst"], cwd=obj, capture_output=True,
                       text=True, env=ENV)
    if r.returncode != 0 or "Errors: 0" not in r.stdout:
        sys.stdout.write(r.stdout + r.stderr)
        raise SystemExit("falló sjasm con port/dac.s80")
    t = ["    .globl sonido_vol, sonido_recorte, z80_programa, z80_programa_fin, sonido_modulos", "sonido_vol:"]
    for v in range(65):
        fila = [(((u - 256 if u >= 128 else u) * v) >> 6) + 128 for u in range(256)]
        t.extend("    .byte %s" % ", ".join(str(x) for x in fila[i:i + 16]) for i in range(0, 256, 16))
    t.append("sonido_recorte:")
    fila = [max(-128, min(127, (s - 512) >> 1)) + 128 for s in range(1024)]
    t.extend("    .byte %s" % ", ".join(str(x) for x in fila[i:i + 16]) for i in range(0, 1024, 16))
    t += ["z80_programa:", '    .incbin "%s"' % (z80_bin or obj / "dac.bin").as_posix(), "z80_programa_fin:",
          "    .even",
          "sonido_modulos:"]
    for nombre, sec in (("level1", 11), ("level2", 250), ("level3", 514), ("level4", 799), ("level5", 1154),
                        ("level6", 1476)):
        base = cons["rom_base"][nombre]
        t.append("    .word %d, 0x%X, 0x%X" % (sec, base >> 16, base & 0xFFFF))
    t.append("    .word 0xFFFF, 0, 0")
    return t


def musica_bucle(mp3, bucle):
    """(hasta, vuelta) en muestras a 44100 Hz: de --bucle "HASTA,VUELTA" o de la línea "level" del ost.txt que hay junto
    al MP3 (la de los niveles; el principio de los niveles es el del bucle)."""
    if bucle:
        h, v = (int(x) for x in bucle.split(","))
        return h, v
    ost = Path(mp3).with_name("ost.txt")
    if ost.exists():
        for linea in ost.read_text(encoding="utf-8", errors="replace").splitlines():
            p = [x.strip() for x in linea.split("#")[0].split(",")]
            if len(p) >= 5 and p[0] == "level" and p[1].lower() == Path(mp3).name.lower():
                ini, h, v = int(p[2]), int(p[3]), int(p[4])
                if ini != v:
                    print("aviso: en %s los niveles empiezan en %d y el bucle vuelve a %d: se usa %d" % (ost, ini, v, v))
                return h, v
    raise SystemExit("no sé dónde está el bucle de %s: falta --bucle HASTA,VUELTA (muestras a 44100 Hz)" % mp3)


def intro_velocidad(f):
    """music/introspeed.txt del port de PC: cuánto más deprisa va la primera parte de la intro con el MP3 (para que
    los logotipos caigan con la música). 1 si no está."""
    if not f.exists():
        return 1.0
    for linea in f.read_text(encoding="utf-8-sig", errors="replace").splitlines():
        linea = linea.split("#")[0].strip()
        if linea:
            try:
                return min(4.0, max(0.25, float(linea)))
            except ValueError:
                return 1.0
    return 1.0


def musica_generar(mp3, bucle, bin_dir, out, obj):
    """Pasa el MP3 a bytes del DAC y ensambla port/musica.s80 con sus posiciones. Devuelve (bytes de la música,
    posición del bucle y del final en la ROM, ganancia en dB)."""
    exe = out.parent / "herramientas" / "mp3_dac.exe"
    fuente = ROOT / "herramientas" / "musica" / "mp3_dac.c"
    if not exe.exists() or exe.stat().st_mtime < fuente.stat().st_mtime:
        if not ZIG.exists():
            raise SystemExit("no encuentro zig en %s (compila herramientas/musica/mp3_dac.c)" % ZIG)
        exe.parent.mkdir(parents=True, exist_ok=True)
        run([ZIG, "cc", "-O2", "-std=c11", "-I", fuente.parent / "third_party" / "minimp3", fuente, "-o", exe])
    hasta, vuelta = musica_bucle(mp3, bucle)
    destino = obj / "musica.bin"
    r = subprocess.run([str(exe), str(mp3), str(destino), "--tasa", "%.4f" % MUSICA_TASA, "--hasta", str(hasta),
                        "--vuelta", str(vuelta), "--alinear", "256"], capture_output=True, text=True, env=ENV)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit("falló mp3_dac con " + str(mp3))
    info = json.loads(r.stdout.strip().splitlines()[-1])
    datos = destino.read_bytes()
    assert len(datos) == info["fin"] and info["nivel"] % 256 == 0 and info["fin"] % 256 == 0, info
    ini, niv, fin = MUSICA_ROM, MUSICA_ROM + info["nivel"], MUSICA_ROM + info["fin"]
    if fin > 8 << 20:
        raise SystemExit("la música ocupa %d bytes: no cabe en una ROM de 8 MB desde $%X" % (len(datos), MUSICA_ROM))
    print("música: %s, %.1f s a %.1f Hz (bucle desde %.1f s), ganancia %+.1f dB, %d recortes; $%06X-$%06X" % (
        Path(mp3).name, info["fin"] / MUSICA_TASA, MUSICA_TASA, info["nivel"] / MUSICA_TASA, info["ganancia_db"],
        info["recortes"], ini, fin))
    # musica.s80: banco de 32 KB y dirección en la ventana del Z80 (FIN: la de detrás del último byte, #0000 si acaba
    # con su banco)
    def ba(p): return p >> 15, 0x8000 | (p & 0x7FFF)
    fb, fa = (fin - 1) >> 15, (0x8000 + ((fin - 1) & 0x7FFF) + 1) & 0xFFFF
    valores = {"INI_B": "%d" % ba(ini)[0], "INI_A": "#%04X" % ba(ini)[1], "NIV_B": "%d" % ba(niv)[0],
               "NIV_A": "#%04X" % ba(niv)[1], "FIN_B": "%d" % fb, "FIN_A": "#%04X" % fa}
    s80 = (PORT / "musica.s80").read_text(encoding="utf-8")
    for k, v in valores.items():
        viejo = [l for l in s80.splitlines() if l.startswith(k + " ") and " equ " in l]
        if len(viejo) != 1:
            raise SystemExit("port/musica.s80: no encuentro %s equ" % k)
        s80 = s80.replace(viejo[0], "%-7s equ %s" % (k, v))
    (obj / "musica.s80").write_text(s80, encoding="utf-8")
    r = subprocess.run([str(bin_dir / "sjasm.exe"), "musica.s80", "musica_z80.bin", "musica_z80.lst"], cwd=obj,
                       capture_output=True, text=True, env=ENV)
    if r.returncode != 0 or "Errors: 0" not in r.stdout:
        sys.stdout.write(r.stdout + r.stderr)
        raise SystemExit("falló sjasm con port/musica.s80")
    z80 = (obj / "musica_z80.bin").read_bytes()
    if len(z80) > 0x0D00:
        raise SystemExit("port/musica.s80: el programa (%d bytes) pisa sus variables (#0D00)" % len(z80))
    return datos, niv, fin, info["ganancia_db"]


def run(cmd):
    r = subprocess.run([str(c) for c in cmd], capture_output=True, text=True, env=ENV)
    if r.returncode:
        sys.stderr.write(r.stdout + r.stderr)
        raise SystemExit("falló: " + " ".join(str(c) for c in cmd[:3]))
    if r.stderr.strip():
        sys.stderr.write(r.stderr)


def elf_cargas(path):
    """Segmentos PT_LOAD de un ELF32 big-endian: [(dirección de carga, bytes)]."""
    b = path.read_bytes()
    assert b[:4] == b"\x7fELF" and b[4] == 1 and b[5] == 2, "no es un ELF32 big-endian"
    phoff, = struct.unpack(">I", b[28:32])
    phentsize, phnum = struct.unpack(">HH", b[42:46])
    out = []
    for i in range(phnum):
        p = b[phoff + i * phentsize: phoff + (i + 1) * phentsize]
        ptype, off, vaddr, paddr, filesz, memsz, flags, align = struct.unpack(">8I", p[:32])
        if ptype == 1 and filesz:
            out.append((paddr, b[off:off + filesz]))
    return out


def elf_simbolos(nm, elf):
    r = subprocess.run([str(nm), str(elf)], capture_output=True, text=True, env=ENV)
    s = {}
    for line in r.stdout.splitlines():
        p = line.split()
        if len(p) == 3:
            s[p[2]] = int(p[0], 16)
    return s


def suma_control(rom):
    s = 0
    for o in range(0x200, len(rom), 2):
        s = (s + ((rom[o] << 8) | rom[o + 1])) & 0xFFFF
    rom[0x18E:0x190] = s.to_bytes(2, "big")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--assets", required=True, help="carpeta con game_0400.bin y disc2.bin (de los discos del jugador)")
    ap.add_argument("--sgdk", default=str(DEFAULT_SGDK))
    ap.add_argument("--consola", default=str(ROOT / "out" / "md" / "consola"))
    ap.add_argument("--out", default=str(ROOT / "out" / "md"))
    ap.add_argument("--depurar", action="store_true", help="controlador con el puerto de depuración del banco")
    ap.add_argument("--exacto", action="store_true",
                    help="el juego hace también el trabajo de su blitter (al ciclo con el Amiga, para comparar)")
    ap.add_argument("--sin-sonido", action="store_true", help="sin mezclar el sonido (para medir lo que cuesta)")
    ap.add_argument("--sin-intro", action="store_true",
                    help="sin la intro del disco 1 aunque esté assets/intro.bin (el banco de pruebas arranca en el juego)")
    ap.add_argument("--sin-gancho", default="", help="enganches que no se ponen, separados por comas (para buscar cuál "
                    "cambia la partida: esa rutina la hace el juego)")
    ap.add_argument("--contador", action="store_true",
                    help="contador de imágenes perdidas bajo el marcador (total y peor paso)")
    ap.add_argument("--mp3", help="música grabada: el MP3 de la canción (01-Megablast.mp3 de la carpeta music del "
                    "port de PC); ROM de 8 MB")
    ap.add_argument("--efectos-prueba", action="store_true",
                    help="con --mp3: sin juego ni música, los 41 efectos uno tras otro cada 2 s (port/efectos.c)")
    ap.add_argument("--bucle", help="con --mp3: HASTA,VUELTA en muestras a 44100 Hz (si no, del ost.txt de su carpeta)")
    ap.add_argument("--ta", type=int, default=5, help="una muestra al DAC cada vez que el temporizador A cuenta N muestras FM "
                    "(5 = 10,6 kHz)")
    args = ap.parse_args()
    if args.depurar:
        CFLAGS.append("-DDEPURAR")
    if args.contador:
        CFLAGS.append("-DCONTADOR")
    if args.sin_sonido or args.exacto:     # la ROM exacta es para comparar la lógica con el Amiga: sin sonido
        CFLAGS.append("-DSIN_SONIDO")
    CFLAGS.append("-DTA_N=%d" % args.ta)
    asflags = ["-Wa,--defsym,EXACTO=1"] if args.exacto else []
    if args.depurar:
        asflags.append("-Wa,--defsym,DEPURAR=1")
    if args.mp3 and args.exacto:
        raise SystemExit("--mp3 y --exacto no van juntos (la ROM exacta no tiene sonido)")
    bin_dir = Path(args.sgdk) / "bin"
    gcc, nm = bin_dir / "gcc.exe", bin_dir / "nm.exe"
    if not gcc.exists():
        raise SystemExit("no encuentro el gcc de SGDK en " + str(bin_dir))
    ENV["PATH"] = str(bin_dir) + os.pathsep + ENV.get("PATH", "")
    cons_dir = Path(args.consola)
    cons = json.loads((cons_dir / "consola.json").read_text(encoding="ascii"))
    juego = bytearray((cons_dir / "rom_banco.bin").read_bytes())
    original = Path(args.assets, "game_0400.bin").read_bytes()
    disco2 = Path(args.assets, "disc2.bin").read_bytes()
    out = Path(args.out)
    obj = out / "obj_port"
    obj.mkdir(parents=True, exist_ok=True)

    ctrl_rom = (cons["rom_fin"] + CONTROLADOR_ROM_ALIGN - 1) & ~(CONTROLADOR_ROM_ALIGN - 1)
    mapa_ram = cons["mapa"][0]
    mapa_size = cons["mapa"][1] - cons["mapa"][0]
    # Zona libre: lo que queda de la zona de islas de los módulos detrás de las de los niveles 1-5 (la tienda la ocupa
    # entera). El controlador la usa solo mientras hay un nivel cargado (escena.c comprueba que le cabe).
    niveles_sec = (11, 250, 514, 799, 1154)
    zona_libre = max(d + n for sec in niveles_sec for _, d, n in cons["cargas"][str(sec)] if d >= cons["cabecera"])
    zona_libre = (zona_libre + 1) & ~1
    consts = {
        "ZONA_LIBRE": zona_libre, "ZONA_LIBRE_FIN": cons["hw"],
        "HW_BASE": cons["hw"], "SOMBRA": cons["sombra"], "JUEGO_PC": cons["inicio_pc"], "JUEGO_SSP": cons["inicio_ssp"],
        "MAPA_RAM": mapa_ram, "MAPA_AMIGA": 0x80000 - mapa_size, "NIVEL3_ROM": cons["rom_base"]["level3"],
        "ORIGINAL_DESDE": ORIGINAL[0], "ORIGINAL_HASTA": ORIGINAL[1], "CABECERA_RAM": cons["cabecera"],
        "MARCADOR_RAM": cons["marcador"], "ZONA_1P": ZONA_1P, "GUARDA_MAPA": ZONA_1P + 12000 - 924, "TIENDA_ROM": cons["rom_base"]["level6"],
    }
    def traducir(a):                # dirección del Amiga -> la de la consola (variables reubicadas)
        for desde, hasta, dest in cons["traducir"]:
            if desde <= a < hasta:
                return dest + a - desde
        return a
    # mover.s y la barra de energía (enganches.s): operandos de instrucciones del juego (ya reubicados)
    operando = lambda a: int.from_bytes(juego[a:a + 4], "big") & 0xFFFFFF
    consts.update({"SUCESO_1": operando(0x3576), "SUCESOS_2": operando(0x3594), "SUCESO_2": operando(0x35B4),
                   "NAVE_CAJA": operando(0x5560), "BARRA_RAM": operando(0x16D8)})
    # efectos.c: el registro de efectos de AUD0 ($1B6D0, 36 bytes por canal), la variable con la rutina de órdenes de
    # sonido de la VBL ($2094) y la del juego ($19FD6, que es código: se ejecuta en la ROM en su dirección, sin
    # traducir; la tienda pone la suya)
    consts.update({"EF_REGISTROS": traducir(0x1B6D0), "EF_DESPACHO": traducir(0x2094), "EF_ORDEN_JUEGO": 0x19FD6})
    (obj / "juego.inc").write_text("".join("    .set %s, 0x%X\n" % kv for kv in consts.items()), encoding="ascii")
    (obj / "juego.h").write_text("#pragma once\n" + "".join("#define %s 0x%XUL\n" % kv for kv in consts.items()),
                                 encoding="ascii")
    # Tablas: copias iniciales, cargas, bytes originales, datos del disco que se leen tal cual.
    (obj / "original.bin").write_bytes(original[ORIGINAL[0] - 0x400:ORIGINAL[1] - 0x400])
    (obj / "disco0.bin").write_bytes(disco2[:SECTOR0 * 512])
    t = ["    .section .rodata", "    .even", "    .globl tabla_init, tabla_cargas, juego_original", "tabla_init:"]
    for src, dst, n in cons["init"]:
        t.append("    .long 0x%X, 0x%X, 0x%X" % (src, dst, n))
    t.append("    .long 0")
    t.append("tabla_cargas:")
    t.append("    .word 0, 1")
    t.append("    .long disco0, 0, 0")
    for sec, entradas in sorted(cons["cargas"].items(), key=lambda kv: int(kv[0])):
        t.append("    .word %d, %d" % (int(sec), len(entradas)))
        for src, dst, n in entradas:
            t.append("    .long 0x%X, 0x%X, 0x%X" % (src, dst, n))
    t.append("    .word -1")
    t.append("    .even")
    t.append("juego_original:")
    t.append('    .incbin "%s"' % (obj / "original.bin").as_posix())
    t.append("    .even")
    t.append("disco0:")
    t.append('    .incbin "%s"' % (obj / "disco0.bin").as_posix())
    # Gráficos de cada nivel (capa lejana y tiles del mapa). La clave es la dirección de la capa lejana que el juego
    # tendrá en su cabecera +0 (plantilla de la carga); el mapa (+4) y el banco de tiles (+8), igual.
    t.append("    .even")
    t.append("    .globl niveles")
    niveles, claves_tiles, mapas, sitios_jefe = [], {}, {}, {}
    base5 = cons["rom_base"]["level5"]
    for sec, entradas in sorted(cons["cargas"].items(), key=lambda kv: int(kv[0])):
        h = entradas[0][0]
        far, mapa, banco = (int.from_bytes(juego[h + o:h + o + 4], "big") & 0xFFFFFF for o in (0, 4, 8))
        if far < 0x400 or far + 192 * 80 > len(juego) or far in [n[0] for n in niveles]:
            continue
        try:
            cel, tabla = graficos.capa_lejana(juego, far)
            til = graficos.tiles_mapa(juego, banco, mapa,
                                      jefe5_tiles(juego, base5) if base5 <= far < cons["rom_base"]["level6"] else None)
        except IndexError:
            continue
        nombre = "nivel_%d" % int(sec)
        directa, junto = til.tabla(LEJANA_CELDA + len(cel.lista) - 1)
        datos = {"fc": cel.datos()[32:], "ft": tabla, "tc": til.datos(), "td": directa, "tj": junto}
        for k, v in datos.items():
            (obj / ("%s_%s.bin" % (nombre, k))).write_bytes(v if isinstance(v, bytes) else
                                                           b"".join(x.to_bytes(2, "big") for x in v))
        # sus tiles, también en el catálogo: el juego pone algunos lejos de donde salen en el mapa (animaciones)
        claves_tiles[far] = {banco + 16 * (tid & 0x7FFF) | 1 << 29 | (tid < 0) << 30 for tid in til.tids}
        mapas[far] = mapa
        assert til.sitios <= 584, "TIL_SITIOS (escena.c)"
        niveles.append((far, nombre, len(cel.lista) - 1, til.sitios, til.trio))
        sitios_jefe[far] = (til.sitios_base, til.umbral)
        print("nivel (sector %s): capa lejana %d celdas, tiles %d (%d celdas en %d sitios), píxeles de color equivocado %d" % (
            sec, len(cel.lista) - 1, len(til.tids), len(til.orden), til.sitios, til.mal))
    # Catálogo de patrones de los objetos (catalogo.py): por nivel, claves ordenadas y dónde están sus patrones.
    cat = catalogo.Catalogo()
    claves = catalogo.leer_claves(GEN / "claves_graficos.txt")
    bases = sorted(cons["rom_base"].values())
    residente = catalogo.enumerar(juego, 0x400, bases[0])
    rayos = rayo_lista(juego, cons["rom_base"]["level5"])
    vistas, cabeceras = set(), set(residente)
    residentes = {k for v in claves.values() for k in v if (k & 0xFFFFFF) < bases[0] and not k >> 29 & 1}
    for far, nombre, nf, nt, trio in niveles:
        mod = max(b for b in bases if b <= far)
        modulo = catalogo.enumerar(juego, mod, min([b for b in bases if b > mod] + [len(juego)]))
        vistas |= claves_tiles[far] | set(claves.get(far, []))
        cabeceras |= set(modulo)
        # (los gráficos residentes, los mismos en todos los niveles: así están en el mismo sitio del catálogo)
        todas = catalogo.claves_nivel(juego, set(claves.get(far, [])) | residentes, claves_tiles[far], residente, modulo)
        n = cat.nivel(far, juego, sorted(todas), trio, len(juego), rayos)
        print("catálogo %s: %d claves" % (nombre, n))
    # patrones en el sitio de los píxeles originales (al montar la ROM: hasta entonces hacen falta los originales)
    # y también en las imágenes de la capa lejana (van convertidas aparte) y, sin el sonido de Paula (con --mp3 los
    # efectos son FM), en las 20 muestras de $1BB80: longitud (4), frecuencia (2) y datos; el juego solo lee eso
    otros = [(n[0], n[0] + 192 * 80) for n in niveles]
    if args.mp3 or args.sin_sonido:
        a = 0x1BB80
        for _ in range(20):
            n = int.from_bytes(juego[a:a + 4], "big")
            assert 0 < n < 0x8000, "muestra rara en $%X" % a
            otros.append((a + 6, a + 6 + n))
            a += 6 + n
    huecos, notas = ([], []) if args.exacto else catalogo.huecos_originales(juego, vistas, cabeceras, otros,
                                                                            cat.indices(juego))
    patrones_rom = cat.repartir(huecos)
    (obj / "huecos.txt").write_text("".join("%X %X\n" % h for h in huecos + [(a, a + len(b)) for a, b in notas]),
                                    encoding="ascii")
    patrones_rom += notas
    print("catálogo: %d gráficos con anotación" % len(notas))
    print("catálogo: %d KB de patrones y %d KB en el sitio de los originales" % (
        len(cat.datos) // 1024, sum(len(p) for _, p in patrones_rom) // 1024))
    (obj / "catalogo.bin").write_bytes(bytes(cat.datos))
    t.append("niveles:")
    for far, nombre, nf, nt, trio in niveles:
        t.append("    .long 0x%X, %s_fc" % (far, nombre))
        t.append("    .word %d" % nf)
        t.append("    .long %s_ft, %s_tc" % (nombre, nombre))
        t.append("    .word %d" % nt)
        t.append("    .long %s_td, %s_tj" % (nombre, nombre))
        t.append("    .byte %d, %d, %d, 0" % trio)
        t.append("    .long %s_cc, %s_cd" % (nombre, nombre))
        t.append("    .word %d" % len(cat.niveles[far]))
        t.append("    .long 0x%X, %s_ci" % (mapas[far], nombre))
        t.append("    .word %d, %d, %d" % (4 * cat.destello(far), *sitios_jefe[far]))
    t.append("    .long 0")
    for far, nombre, nf, nt, trio in niveles:
        t.append("    .even")
        t.append("%s_ci:" % nombre)
        t.extend("    .long " + ", ".join("0x%08X" % v for v in c) for c in graficos.cifras_marcador(juego, trio))
        t.append("%s_cc:" % nombre)
        t.extend("    .long %s" % (k if isinstance(k, str) else "0x%X" % k) for k, _ in cat.niveles[far])
        t.append("%s_cd:" % nombre)
        t.extend("    .long %s + 0x%X" % (cat.sitio[p], linea << 24) for _, (p, linea) in cat.niveles[far])
    # Senos y cosenos de las trayectorias (bytes de $98F6, el coseno 64 más allá) en un long: seno << 16 + coseno (mover.s)
    byte = lambda a: (juego[a] ^ 0x80) - 0x80
    t.append("    .globl mov_tabla")
    t.append("mov_tabla:")
    t.extend("    .long 0x%08X" % (((byte(0x98F6 + i) << 16) + byte(0x98F6 + 64 + i)) & 0xFFFFFFFF) for i in range(256))
    # Interpolación (escena.c): round(d * r / 18) para d = -64..64 (MAXD).
    t.append("    .globl interp_tablas")
    t.append("    .even")
    t.append("interp_tablas:")
    for r in range(19):                 # r/18 de d (escena.c: lo que falta del paso)
        fila = [(1 if d >= 0 else -1) * ((abs(d) * r * 2 + 18) // 36) for d in range(-64, 65)]
        t.extend("    .word %s" % ", ".join(str(v) for v in fila[i:i + 16]) for i in range(0, len(fila), 16))
    t.append("    .balign 32")
    t.append("catalogo:")
    t.append('    .incbin "%s"' % (obj / "catalogo.bin").as_posix())
    for far, nombre, nf, nt, trio in niveles:
        for suf in ("fc", "ft", "tc", "td", "tj"):
            t.append("    .even")
            t.append("%s_%s:" % (nombre, suf))
            t.append('    .incbin "%s"' % (obj / ("%s_%s.bin" % (nombre, suf))).as_posix())
    t.extend(rayo_graficos(juego, cons["rom_base"]["level5"]))
    mt, resumen = menus.generar(juego, obj)
    print(resumen)
    t.extend(mt)
    tt, resumen, _ = tienda.generar(juego, cons["rom_base"]["level6"], obj)
    print(resumen)
    t.extend(tt)
    musica = None
    if args.mp3:
        musica = musica_generar(Path(args.mp3), args.bucle, bin_dir, out, obj)
        CFLAGS.extend(["-DMUSICA", "-DMUSICA_INI=0x%XUL" % MUSICA_ROM, "-DMUSICA_NIV=0x%XUL" % musica[1],
                       "-DMUSICA_FIN=0x%XUL" % musica[2]])
        asflags.append("-Wa,--defsym,MUSICA=1")
        et, resumen = efectos.generar(original)
        print(resumen)
        t.extend(et)
        base6 = cons["rom_base"]["level6"]
        et, tienda_dac, resumen = efectos.tienda_dac(juego[base6:base6 + 126976], base6, musica[2], 8 << 20,
                                                     MUSICA_TASA, musica[3])
        print(resumen)
        t.extend(et)
        if args.efectos_prueba:
            CFLAGS.append("-DEFECTOS_PRUEBA")
    t.extend(sonido_tablas(bin_dir, obj, cons, args.ta, obj / "musica_z80.bin" if musica else None))
    # La intro del disco 1 (gen/intro.py), si el importador la ha dejado junto a los demás datos
    intro_arreglos = None
    intro_bin = Path(args.assets, "intro.bin")
    if intro_bin.exists() and not args.exacto and not args.sin_intro:
        it, intro_arreglos, resumen = intro.generar(intro_bin, obj)
        print(resumen)
        t.extend(it)
        if musica:                      # con el MP3: la primera parte al ritmo de music/introspeed.txt del port de PC
            v = intro_velocidad(Path(args.mp3).with_name("introspeed.txt"))
            CFLAGS.append("-DINTRO_RITMO1=%d" % round(v * 50 / 60 * 65536))
            print("intro: primera parte a %.3fx" % v)
    else:
        t += ["    .section .rodata", "    .even",
              "    .globl intro_codigo, intro_letras, intro_enteras, intro_tabla, intro_ntabla, intro_celdas_enteras",
              "    .globl intro_esparcir",
              "intro_codigo:", "intro_letras:", "intro_enteras:", "intro_tabla:", "intro_esparcir:",
              "intro_ntabla: .word 0", "intro_celdas_enteras: .word 0"]
    (obj / "tablas.s").write_text("\n".join(t) + "\n", encoding="ascii")

    objs = []
    fuentes = sorted(p for p in PORT.iterdir() if p.suffix in (".c", ".s")) + [obj / "tablas.s"]
    for src in fuentes:
        o = obj / (src.stem + ".o")
        if src.suffix == ".c":
            run([gcc, *CFLAGS, "-I", PORT, "-I", obj, "-c", src, "-o", o])
        else:
            run([gcc, "-m68000", "-c", "-x", "assembler", *asflags, "-Wa,-I" + str(obj), "-Wa,-I" + str(PORT), src,
                 "-o", o])
        objs.append(o)
    elf = out / "x2md.elf"
    libgcc = Path(args.sgdk) / "lib" / "libgcc.a"
    run([gcc, "-m68000", "-nostdlib", "-fno-use-linker-plugin", "-T", PORT / "port.ld", "-Wl,--gc-sections",
         "-Wl,-Map," + str(out / "x2md.map"),
         "-Wl,--defsym=CONTROLADOR_ROM=0x%X" % ctrl_rom, "-Wl,--defsym=RAM_LO=0x%X" % cons["ram_lo"],
         "-Wl,--defsym=RAM_HI=0x%X" % cons["ram_hi"], *objs, libgcc, "-o", elf])
    sym = elf_simbolos(nm, elf)

    rom = juego
    fin = len(rom)
    for a, pat in patrones_rom:
        rom[a:a + len(pat)] = pat
    anotados = {a - 8 for a, _ in notas}
    for a in cabeceras:                 # lo que parece una anotación lo es
        assert a in anotados or rom[a + 8:a + 10] != catalogo.MAGIA.to_bytes(2, "big"), "anotación falsa en $%X" % a
    for addr, data in elf_cargas(elf):
        if addr < 0x400:
            assert addr + len(data) <= 0x400, "el arranque no cabe antes de $400"
        elif addr < ctrl_rom:
            raise SystemExit("segmento del controlador en $%06X, dentro del juego" % addr)
        end = addr + len(data)
        if end > len(rom):
            rom.extend(bytes(end - len(rom)))
        rom[addr:end] = data
        fin = max(fin, end)
    # Parches
    jmp = bytes([0x4E, 0xF9]) + sym["cargador"].to_bytes(4, "big")
    parches = [("game", 0x921A, bytes(juego[0x921A:0x9220]), jmp)] + PARCHES + (MUSICA_PARCHES if musica else [])
    sin_musica = (musica or args.sin_sonido) and not args.exacto
    if not args.exacto:
        parches.append(ESPERA_PAULA)
    if sin_musica and not args.depurar:
        parches.append(SIN_MUSICA_AMIGA)
    (out / "ajustes.txt").write_text("sin_zona %d\n" % ZONA_MUSICA_AMIGA if sin_musica else "", encoding="ascii")
    def resolver(antes):            # bytes con una dirección reubicada: HW + desplazamiento, CAB = cabecera
        if not isinstance(antes, tuple):
            return antes
        b = b""
        k = 0
        while k < len(antes):
            if antes[k] == "HW":
                b += (0xFF000000 | cons["hw"] + antes[k + 1]).to_bytes(4, "big")   # la reubicación lo deja así
                k += 2
            elif antes[k] == "CAB":
                b += (0xFF000000 | cons["cabecera"] + antes[k + 1]).to_bytes(4, "big")
                k += 2
            else:
                b += bytes.fromhex(antes[k])
                k += 1
        return b
    if intro_arreglos is not None:
        intro.aplicar(rom, sym["intro_codigo"], intro_arreglos, sym, cons["sombra"], cons["hw"])
    ganchos = []
    enganchar = [g for g in GANCHOS + (MUSICA_GANCHOS if musica else []) if g[3] not in args.sin_gancho.split(",")]
    if not args.exacto and not args.depurar:
        enganchar = [ESTRELLAS_ENTERO if g[3] == "eng_estrellas" else g for g in enganchar]
    for mod, amiga, antes, tramp, coste in enganchar:
        if args.exacto and (tramp in ("eng_ocio", "eng_dibujo", "eng_sucesos", "eng_formaciones", "eng_listas",
                                      "eng_mover", "eng_caja", "eng_cuenta", "eng_nave", "eng_nave_caja") or
                            tramp.startswith("eng_idx") or tramp.startswith("eng_dmacon")):
            continue                        # sin sonido: con estos enganches el juego se separa del Amiga en el banco
        if antes is None:                   # bsr.w a la rutina BSR_DESTINO[tramp]: se comprueba el desplazamiento
            a = cons["rom_base"][mod] + amiga - 0x54E00
            antes = bytes.fromhex("6100") + ((BSR_DESTINO[tramp] - amiga - 2) & 0xFFFF).to_bytes(2, "big")
        antes = resolver(antes)
        n = len(antes)
        # con 6 bytes o más (jsr o jmp abs.l) se salta directamente al código del controlador, sin el jmp del trampolín
        dest = sym[tramp + "_c"] if n >= 6 else sym[tramp]
        assert n in (4, 6, 8), "enganche de %d bytes" % n
        assert n >= 6 or dest < 0x8000, "trampolín fuera del alcance de jsr abs.w"
        if antes[:2] == b"\x4e\xf9":                 # jmp abs.l: el trampolín vuelve con jmp
            nuevo = bytes.fromhex("4EF9") + dest.to_bytes(4, "big")
        elif tramp in SALTOS:                       # se entra con jmp (el trampolín hace lo que se quitó y sigue)
            nuevo = bytes.fromhex("4EF9") + dest.to_bytes(4, "big") + bytes.fromhex("4E71") * ((n - 6) // 2)
        else:
            nuevo = (bytes.fromhex("4EB8") + dest.to_bytes(2, "big")) if n == 4 else \
                    (bytes.fromhex("4EB9") + dest.to_bytes(4, "big")) + bytes.fromhex("4E71") * ((n - 6) // 2)
        parches.append((mod, amiga, antes, nuevo))
        ganchos.append((amiga if mod == "game" else cons["rom_base"][mod] + amiga - 0x54E00, coste))
    if not args.exacto:
        ganchos.append((ESPERA_PAULA[1], COSTE_ESPERA_PAULA))
    for amiga, coste in COSTE_TRAP.items():
        ganchos.append((amiga if amiga < 0x54E00 else cons["rom_base"]["level3"] + amiga - 0x54E00, coste))
    (out / "ganchos.txt").write_text("".join("%X %d\n" % g for g in sorted(ganchos)) +
                                     "controlador %X\n" % ctrl_rom +
                                     # la espera del juego que pasa por el controlador (no es trabajo)
                                     "ocio %X %X\n" % (sym["eng_ocio_c"], sym["eng_panel_c"]), encoding="ascii")
    for mod, amiga, antes, nuevo in parches:
        antes = resolver(antes)
        a = amiga if mod == "game" else cons["rom_base"][mod] + amiga - 0x54E00
        if bytes(rom[a:a + len(antes)]) != antes:
            raise SystemExit("parche %s $%06X: esperaba %s y hay %s" % (mod, amiga, antes.hex(), rom[a:a + len(antes)].hex()))
        rom[a:a + len(nuevo)] = nuevo
    if len(rom) & 1:
        rom.append(0)
    if musica:
        if len(rom) > MUSICA_ROM:
            raise SystemExit("el juego y el controlador acaban en $%06X, después de donde va la música ($%06X)" % (
                len(rom), MUSICA_ROM))
        rom.extend(b"\xFF" * (MUSICA_ROM - len(rom)))
        rom.extend(musica[0])
        for a, y in tienda_dac:                     # muestras de la tienda (gen/efectos.py)
            rom.extend(b"\xFF" * (a + len(y) - len(rom)))
            rom[a:a + len(y)] = y
        rom[0x100:0x110] = b"SEGA SSF        "     # mapa de Sega (más de 4 MB): así lo activan emuladores y flashcarts
    tam = 1 << max(17, (len(rom) - 1).bit_length())   # potencia de 2 (los cartuchos y emuladores lo prefieren)
    rom.extend(b"\xFF" * (tam - len(rom)))
    rom[0x1A4:0x1A8] = (len(rom) - 1).to_bytes(4, "big")
    suma_control(rom)
    (out / "x2md.bin").write_bytes(rom)
    print("ROM: %s (%d KB; controlador en $%06X; RAM del controlador $%06X-$%06X, usada hasta $%06X)" % (
        out / "x2md.bin", len(rom) // 1024, ctrl_rom, cons["ram_lo"], cons["ram_hi"], sym.get("__bss_end", 0)))


if __name__ == "__main__":
    main()
