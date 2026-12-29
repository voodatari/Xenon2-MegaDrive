| SPDX-License-Identifier: GPL-3.0-or-later
| Menú de opciones (no está en el original): cuarta línea del menú principal ($8CB6), con inmunidad, dinero infinito,
| la nave sin inercia y el tramo de comienzo (izquierda y derecha: LVL.1.1, LVL.1.2, LVL.1.2.B...). La pantalla se dibuja con las rutinas del juego, como el menú principal: borrar ($7EB6), líneas de
| 16x22 en y = [$7DDC] ($7F12), estrellas ($854C) y espera del cambio de pantallas ($2026); se mueve con $A00 (bit 0
| arriba, 1 abajo) y se elige con $A01, con los mismos sonidos ($414 = $C y $D).
|
| Enganches (construir.py): $8D48 bsr $8F56 (tras la línea de la música: se añade la de las opciones), $8DB6 move.w
| (sp)+,d0; addq.w #1,d0 (al elegir: la cuarta abre esta pantalla), $5D00 y $5D6E tst.w $CA4 (muerte y daño: con
| inmunidad la nave es intocable, como mientras dura $CA4 al reaparecer), $5E08 move.w $CDE,d0; beq (sin mando, la
| velocidad horizontal $CDE baja de 1 en 1: sin inercia se para en seco). El dinero lo mantiene controlador.c.
| El tramo: $7852 bsr $917E (partida nueva: se carga el nivel del tramo) y $785A bsr $6F94 (tras preparar el nivel, la
| nave reaparece en el punto de control del tramo con la rutina del juego para cuando se pierde una: $6D22 y $6D9C).

    .include "juego.inc"
    .equ    TRAMOS, 17                  | tramos de comienzo (tabla tramos)

| y de la línea, [$7DDC]: es una isla de variables del residente que el reubicador ha movido; su sitio es el operando
| de move.w $7DDC.w,d1 en $7F16. Toca a0.
.macro ALTURA y
    movea.w 0x7F18,%a0
    move.w  \y,(%a0)
.endm

    .section .bss
    .globl  opciones
opciones:   .space 4                    | inmunidad, dinero infinito, sin inercia (0 o $FF); tramo de comienzo

    .section .text.enganches,"ax"
    .globl  eng_opciones_linea, eng_opciones_elegir, eng_inmune, eng_tramo_nivel, eng_tramo_punto
eng_opciones_linea: jmp eng_opciones_linea_c    | $8D48 bsr $8F56: después de la línea de la música
eng_tramo_nivel: jmp    eng_tramo_nivel_c       | $7852 bsr $917E: carga el nivel de la partida nueva
eng_tramo_punto: jmp    eng_tramo_punto_c       | $785A bsr $6F94: prepara el nivel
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

| Pantalla de opciones; cursor (0-4) en (sp).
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
    ALTURA  #0x84                       | el tramo: su texto (resaltado si el cursor está en él)
    moveq   #0,%d0
    move.b  opciones+3,%d0
    mulu.w  #40,%d0
    lea     txt_tramo,%a1
    adda.w  %d0,%a1
    cmpi.w  #3,(%sp)
    bne.w   4f
    lea     20(%a1),%a1
4:  jsr     0x7F12
    move.w  #0x9C,%d0
    moveq   #0,%d1
    moveq   #4,%d2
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
    move.w  #4,(%sp)
    bra.w   0b
1:  btst    #1,SOMBRA+0xA00
    beq.w   5f
    clr.b   SOMBRA+0xA00
    move.w  #0xC,SOMBRA+0x414
    addq.w  #1,(%sp)
    cmpi.w  #5,(%sp)
    blt.w   0b
    clr.w   (%sp)
    bra.w   0b
5:  cmpi.w  #3,(%sp)                    | izquierda y derecha: solo en el tramo
    bne.w   2f
    btst    #2,SOMBRA+0xA00
    beq.w   6f
    clr.b   SOMBRA+0xA00
    move.w  #0xC,SOMBRA+0x414
    subq.b  #1,opciones+3
    bpl.w   0b
    move.b  #TRAMOS-1,opciones+3
    bra.w   0b
6:  btst    #3,SOMBRA+0xA00
    beq.w   2f
    clr.b   SOMBRA+0xA00
    move.w  #0xC,SOMBRA+0x414
    bra.w   7f
2:  tst.b   SOMBRA+0xA01
    beq.w   0b
    sf      SOMBRA+0xA01
    move.w  #0xD,SOMBRA+0x414
    move.w  (%sp),%d0
    cmpi.w  #4,%d0
    beq.w   3f
    cmpi.w  #3,%d0
    beq.w   7f                          | disparo en el tramo: el siguiente
    lea     opciones,%a0
    not.b   0(%a0,%d0.w)
    bra.w   0b
7:  addq.b  #1,opciones+3
    cmpi.b  #TRAMOS,opciones+3
    blt.w   0b
    clr.b   opciones+3
    bra.w   0b
3:  addq.l  #2,%sp
    rts

| a0 = el tramo elegido en la tabla
tramo:
    moveq   #0,%d0
    move.b  opciones+3,%d0
    lsl.w   #3,%d0
    lea     tramos,%a0
    adda.w  %d0,%a0
    rts

| $7852 (con jsr): el nivel del tramo en $E04 y su cifra en el texto del nivel ($8C41: el reubicador la ha movido, su
| sitio es el operando de move.b #$31,$8C41 en $784A); luego la carga ($917E) que se quitó.
eng_tramo_nivel_c:
    bsr.w   tramo
    move.w  (%a0),%d1
    move.w  %d1,SOMBRA+0xE04
    addi.b  #0x30,%d1
    movea.l 0x784E,%a0
    move.b  %d1,(%a0)
    jmp     0x917E

| $785A (con jsr): lo que se quitó ($6F94) y, si el tramo no empieza al principio del nivel, el punto de control
| ($CE6, la x de la nave $CE2 y su y en el nivel $CE4, como $3518) y la reaparición del juego: $6D22 (objetos fuera y
| los que quedan, movidos) y $6D9C (scroll, nave, rastro y el GET READY). Esta ya enseña el GET READY y espera ($6FE8,
| como $7866-$788A): se vuelve a $788E.
eng_tramo_punto_c:
    jsr     0x6F94
    bsr.w   tramo
    move.w  2(%a0),%d1
    beq.w   1f
    move.w  %d1,SOMBRA+0xCE6
    move.w  4(%a0),SOMBRA+0xCE2
    addi.w  #0xB8,%d1
    move.w  %d1,SOMBRA+0xCE4
    tst.w   6(%a0)
    beq.w   2f
    bsr.w   tramo_despues
2:  jsr     0x6D22
    move.l  #0x788E,(%sp)
    jmp     0x6D9C
1:  rts

| Después de la mitad del nivel (a0 = el tramo): lo que deja hecho lo que pasa allí.
| - nivel 1: la tienda ya se ha abierto ($55806: sin $D8C se abre en cuanto el scroll pasa de $A80);
| - niveles 2-4: el jefe ha muerto (L2 $56A40, L3 $55214, L4 $563E6): sin el límite de abajo del scroll $CE8, que el
|   nivel pone al empezar, el scroll vuelve hasta el jefe. El 2 marca además $D90; el 4, $CCC = 1, y quita del mapa los
|   bloques del jefe (160 palabras largas desde [$54E04] + 5720: el sitio de [$54E04] es el operando de $6F94).
tramo_despues:
    move.w  (%a0),%d0
    cmpi.w  #1,%d0
    bne.w   1f
    st      SOMBRA+0xD8C
    rts
1:  clr.w   SOMBRA+0xCE8
    cmpi.w  #2,%d0
    bne.w   2f
    st      SOMBRA+0xD90
    rts
2:  cmpi.w  #4,%d0
    bne.w   3f
    move.w  #1,SOMBRA+0xCCC
    movea.l 0x6F96,%a1
    movea.l (%a1),%a1
    lea     5720(%a1),%a1
    move.w  #159,%d0
4:  clr.l   (%a1)+
    dbf     %d0,4b
3:  rts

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
| tramos de comienzo (nivel, punto de control del módulo o 0 = el principio, x de la nave en él, 1 si va después
| del jefe o la tienda de la mitad del nivel: tramo_despues): la lista $54E14
| de cada nivel, entradas de tipo 0 ($EA2, $3518). B: el último antes del jefe (los de mitad de nivel bloquean el
| scroll en $9E0, $AF0 y $880: $CE8 en los niveles 2, 3 y 4). Los jefes del final de los niveles 1 y 3 salen de
| sucesos de la lista $54E38 entre $E0-$1D0 y $160-$210: el último punto ($80, $B0) está después y sin ellos no
| sale el jefe (al perder una nave allí el jefe sigue: es de los objetos que se quedan); se toma el anterior.
tramos:
    .word 1, 0x000, 0, 0             | LVL.1.1
    .word 1, 0x990, 152, 1           | LVL.1.2
    .word 1, 0x470, 152, 1           | LVL.1.2.B
    .word 2, 0x000, 0, 0             | LVL.2.1
    .word 2, 0xB40, 152, 0           | LVL.2.1.B
    .word 2, 0x9B0, 152, 1           | LVL.2.2
    .word 2, 0x120, 152, 1           | LVL.2.2.B
    .word 3, 0x000, 0, 0             | LVL.3.1
    .word 3, 0xB10, 168, 0           | LVL.3.1.B
    .word 3, 0xA40, 152, 1           | LVL.3.2
    .word 3, 0x480, 56, 1            | LVL.3.2.B
    .word 4, 0x000, 0, 0             | LVL.4.1
    .word 4, 0x9A0, 152, 0           | LVL.4.1.B
    .word 4, 0x860, 152, 1           | LVL.4.2
    .word 4, 0x0B0, 152, 1           | LVL.4.2.B
    .word 5, 0x000, 0, 0             | LVL.5.1
    .word 5, 0x0A0, 152, 0           | LVL.5.1.B
txt_tramo:
    .ascii  "   START LVL.1.1    ", " > START LVL.1.1  < "
    .ascii  "   START LVL.1.2    ", " > START LVL.1.2  < "
    .ascii  "   START LVL.1.2.B  ", " > START LVL.1.2.B< "
    .ascii  "   START LVL.2.1    ", " > START LVL.2.1  < "
    .ascii  "   START LVL.2.1.B  ", " > START LVL.2.1.B< "
    .ascii  "   START LVL.2.2    ", " > START LVL.2.2  < "
    .ascii  "   START LVL.2.2.B  ", " > START LVL.2.2.B< "
    .ascii  "   START LVL.3.1    ", " > START LVL.3.1  < "
    .ascii  "   START LVL.3.1.B  ", " > START LVL.3.1.B< "
    .ascii  "   START LVL.3.2    ", " > START LVL.3.2  < "
    .ascii  "   START LVL.3.2.B  ", " > START LVL.3.2.B< "
    .ascii  "   START LVL.4.1    ", " > START LVL.4.1  < "
    .ascii  "   START LVL.4.1.B  ", " > START LVL.4.1.B< "
    .ascii  "   START LVL.4.2    ", " > START LVL.4.2  < "
    .ascii  "   START LVL.4.2.B  ", " > START LVL.4.2.B< "
    .ascii  "   START LVL.5.1    ", " > START LVL.5.1  < "
    .ascii  "   START LVL.5.1.B  ", " > START LVL.5.1.B< "
    .even
