| SPDX-License-Identifier: GPL-3.0-or-later
| Menú de opciones (no está en el original): cuarta línea del menú principal ($8CB6), con inmunidad, dinero infinito y
| la nave sin inercia. La pantalla se dibuja con las rutinas del juego, como el menú principal: borrar ($7EB6), líneas de
| 16x22 en y = [$7DDC] ($7F12), estrellas ($854C) y espera del cambio de pantallas ($2026); se mueve con $A00 (bit 0
| arriba, 1 abajo) y se elige con $A01, con los mismos sonidos ($414 = $C y $D).
|
| Enganches (construir.py): $8D48 bsr $8F56 (tras la línea de la música: se añade la de las opciones), $8DB6 move.w
| (sp)+,d0; addq.w #1,d0 (al elegir: la cuarta abre esta pantalla), $5D00 y $5D6E tst.w $CA4 (muerte y daño: con
| inmunidad la nave es intocable, como mientras dura $CA4 al reaparecer), $5E08 move.w $CDE,d0; beq (sin mando, la
| velocidad horizontal $CDE baja de 1 en 1: sin inercia se para en seco). El dinero lo mantiene controlador.c.

    .include "juego.inc"

| y de la línea, [$7DDC]: es una isla de variables del residente que el reubicador ha movido; su sitio es el operando
| de move.w $7DDC.w,d1 en $7F16. Toca a0.
.macro ALTURA y
    movea.w 0x7F18,%a0
    move.w  \y,(%a0)
.endm

    .section .bss
    .globl  opciones
opciones:   .space 4                    | inmunidad, dinero infinito, sin inercia (0 o $FF); el cuarto no se usa

    .section .text.enganches,"ax"
    .globl  eng_opciones_linea, eng_opciones_elegir, eng_inmune
eng_opciones_linea: jmp eng_opciones_linea_c    | $8D48 bsr $8F56: después de la línea de la música
eng_opciones_elegir: jmp eng_opciones_elegir_c  | $8DB6 move.w (sp)+,d0; addq.w #1,d0: se ha elegido
eng_inmune: jmp     eng_inmune_c        | $5D00, $5D6E tst.w $CA4: Z = 0 si la nave no se puede tocar

    .section .text
    .globl  eng_opciones_linea_c, eng_opciones_elegir_c, eng_inmune_c, eng_inercia_c

| La línea OPTIONS en y = $84 (resaltada si el cursor, 4(sp), es 3) y lo que se quitó ($8F56 vuelve a $8D4C).
eng_opciones_linea_c:
    ALTURA  #0x84
    lea     txt_menu,%a1
    cmpi.w  #3,4(%sp)
    bne.w   1f
    lea     20(%a1),%a1
1:  jsr     0x7F12
    jmp     0x8F56

| Cursor 3: la pantalla de opciones y otra vez el menú ($8CD8, con el cursor en la pila). Si no, lo que se quitó.
eng_opciones_elegir_c:
    cmpi.w  #3,4(%sp)
    beq.w   1f
    movea.l (%sp)+,%a0
    move.w  (%sp)+,%d0
    addq.w  #1,%d0
    jmp     (%a0)
1:  addq.l  #4,%sp
    bsr.w   pantalla
    jmp     0x8CD8

| Pantalla de opciones; cursor (0-3) en (sp).
pantalla:
    clr.w   -(%sp)
0:  jsr     0x7EB6
    ALTURA  #0x0C
    lea     txt_titulo,%a1
    jsr     0x7F12
    move.w  #0x3C,%d0
    move.b  opciones,%d1
    moveq   #0,%d2
    lea     txt_inmune,%a1
    bsr.w   linea
    move.w  #0x54,%d0
    move.b  opciones+1,%d1
    moveq   #1,%d2
    lea     txt_dinero,%a1
    bsr.w   linea
    move.w  #0x6C,%d0
    move.b  opciones+2,%d1
    moveq   #2,%d2
    lea     txt_inercia,%a1
    bsr.w   linea
    move.w  #0x84,%d0
    moveq   #0,%d1
    moveq   #3,%d2
    lea     txt_salir,%a1
    bsr.w   linea
    jsr     0x854C
    jsr     0x2026
    btst    #0,SOMBRA+0xA00
    beq.w   1f
    clr.b   SOMBRA+0xA00
    move.w  #0xC,SOMBRA+0x414
    subq.w  #1,(%sp)
    bpl.w   0b
    move.w  #3,(%sp)
    bra.w   0b
1:  btst    #1,SOMBRA+0xA00
    beq.w   2f
    clr.b   SOMBRA+0xA00
    move.w  #0xC,SOMBRA+0x414
    addq.w  #1,(%sp)
    cmpi.w  #4,(%sp)
    blt.w   0b
    clr.w   (%sp)
    bra.w   0b
2:  tst.b   SOMBRA+0xA01
    beq.w   0b
    sf      SOMBRA+0xA01
    move.w  #0xD,SOMBRA+0x414
    move.w  (%sp),%d0
    cmpi.w  #3,%d0
    beq.w   3f
    lea     opciones,%a0
    not.b   0(%a0,%d0.w)
    bra.w   0b
3:  addq.l  #2,%sp
    rts

| Línea de una opción: a1 = cuatro textos (apagada, apagada resaltada, encendida, encendida resaltada), d0 = y,
| d1 = valor, d2 = su número, 4(sp) = cursor (el de pantalla, tras la vuelta del bsr).
linea:
    ALTURA  %d0
    tst.b   %d1
    beq.w   1f
    lea     40(%a1),%a1
1:  cmp.w   4(%sp),%d2
    bne.w   2f
    lea     20(%a1),%a1
2:  jmp     0x7F12

eng_inmune_c:
    tst.b   opciones
    bne.w   1f
    tst.w   SOMBRA+0xCA4
1:  rts

| $5E08 (se entra con jmp): sin mando a izquierda ni derecha.
eng_inercia_c:
    tst.b   opciones+2
    beq.w   1f
    clr.w   SOMBRA+0xCDE
    jmp     0x5E40
1:  move.w  SOMBRA+0xCDE,%d0
    beq.w   2f
    bmi.w   3f
    jmp     0x5E24                      | subq.w #1,$CDE
2:  jmp     0x5E40
3:  jmp     0x5E3C                      | addq.w #1,$CDE

    .section .rodata
| 20 caracteres por línea (letra de 16x22: espacio, + . 0-9 : < > A-Z)
txt_menu:   .ascii  "      OPTIONS       ", "    > OPTIONS <     "
txt_titulo: .ascii  "      OPTIONS       "
txt_inmune: .ascii  "   IMMUNITY  OFF    ", " > IMMUNITY  OFF <  ", "   IMMUNITY   ON    ", " > IMMUNITY   ON <  "
txt_dinero: .ascii  "   INF MONEY OFF    ", " > INF MONEY OFF <  ", "   INF MONEY  ON    ", " > INF MONEY  ON <  "
txt_inercia: .ascii "   INERTIA    ON    ", " > INERTIA    ON <  ", "   INERTIA   OFF    ", " > INERTIA   OFF <  "
txt_salir:  .ascii  "        EXIT        ", "      > EXIT <      "
    .even
