| SPDX-License-Identifier: GPL-3.0-or-later
| Actualización de los objetos (md/SMOOTHNESS-PLAN.md, fase 5): el bucle de las listas ($3656), la rutina de casi todos los
| enemigos ($E0C -> $96B6: animación $2C5A, movimiento $9740, caja $34EA y disparo $96CE), el movimiento con su caja
| ($9734) y la caja sola ($34EA). El original los encadena con saltos, guardando y recuperando registros; aquí se hace
| todo seguido, con la misma memoria al salir. Los registros que deja son otros: quien los llama no los usa (mirado en
| el residente y en los niveles); $34EA sí conserva d0-d3 y a1.
| Lo poco corriente (guion de la trayectoria, órdenes de la animación, tramo que se acaba a medio paso) sigue en el
| código del juego.
|
| Objeto (a0): +0 tipo (0 = fin de la lista, 4 = se está quitando), +2 rutina, +$12 siguiente, +$16 gráfico, +$1A cuenta y
| +$1C guion de la animación, +$20 x y +$24 y (16.16), +$28 lo que queda del tramo (C), +$2A ángulo (fracción : índice),
| +$36 caja (x1 y1 x2 y2), +$4E velocidad del ángulo, +$52 aceleración, +$54 pasos pequeños por paso (D), +$5F disparo.
| Gráfico (g): caja en g-8 (x, y, ancho, alto), anclaje en g+0 (x, y).

    .include "game.inc"
    .include "charge.inc"

.ifndef EXACTO
    .section .text.juego,"ax"         | (sin trampolín: solo lo llama el código del juego)
    .globl  eng_listas_c, eng_mover_c, eng_caja_c, mover_fin, eng_cuenta_c, eng_nave_c, eng_nave_caja_c, eng_sucesos_mov

| Un paso pequeño: d2 += seno << 16 + coseno del índice d3 (mov_tabla en a2) y el ángulo avanza (d1.b : d4.w en d3.b : d0.w)
.macro PASO
    move.w  %d3,%d6
    add.w   %d6,%d6
    add.w   %d6,%d6
    add.l   0(%a2,%d6.w),%d2
    add.w   %d4,%d0
    addx.b  %d1,%d3
.endm
| ... y la velocidad cambia (d1.w : d4.w += d5.w con signo; s = 1 si es negativa)
.macro PASOA s
    PASO
    add.w   %d5,%d4
.if \s
    bcs.s   .La\@
    subq.w  #1,%d1
.else
    bcc.s   .La\@
    addq.w  #1,%d1
.endif
.La\@:
.endm

| Movimiento ($9740) del objeto a0, con a2 = mov_tabla. En cada paso pequeño x e y suman el coseno y el seno (bytes de
| $98F6) por 1024. Acaba en \fin; lo que no es un tramo que sigue (C >= D) o una espera (C < 0), sin tocar nada, en \raro.
| Suma de los n (hasta 255) pares: cabe en 16 bits con signo cada una.
.macro MOVIMIENTO fin, raro
    move.w  0x54(%a0),%d7               | D
    beq     .Lm0\@
    move.w  0x28(%a0),%d6               | C
    ble     .Lm1\@
    subq.w  #1,%d7
    cmpi.w  #254,%d7
    bhi     \raro
    sub.w   %d7,%d6
    subq.w  #1,%d6
    blt     \raro
    move.l  0x2A(%a0),%d3               | ángulo: d3.w = índice
    cmpi.w  #256,%d3
    bcc     \raro
    move.w  %d6,0x28(%a0)
.ifdef DEPURAR
cobro_\@:
    move.w  %d7,%d0
    mulu.w  #170,%d0
    addi.w  #54+12+188+170,%d0
    move.w  %d0,0xA1FF08
sigue_\@:
.endif
    movem.l 0x4E(%a0),%d4-%d5           | velocidad; aceleración : D
    move.l  %d3,%d0                     | d0.w = fracción del ángulo
    swap    %d0
    swap    %d5
    tst.w   %d5
    bne     .Lacel\@
    tst.l   %d4
    beq     .Lrecta\@
    move.l  %d4,%d1                     | d1.w = parte entera de la velocidad
    swap    %d1
    moveq   #0,%d2
    lsr.w   #1,%d7
    bcc.s   .Lc2\@
.Lc1\@:
    PASO
.Lc2\@:
    PASO
    dbf     %d7,.Lc1\@
.Langulo\@:
    swap    %d3
    move.w  %d0,%d3
    swap    %d3
    move.l  %d3,0x2A(%a0)
.Lsuma\@:                               | d2 = senos << 16 + cosenos (con signo)
    move.w  %d2,%d6
    ext.l   %d6
    sub.l   %d6,%d2                     | senos << 16
    asr.l   #6,%d2
    swap    %d6
    clr.w   %d6
    asr.l   #6,%d6
    add.l   %d6,0x20(%a0)
    add.l   %d2,0x24(%a0)
    bra     \fin
.Lrecta\@:                              | ni velocidad ni aceleración: n veces el mismo
    add.w   %d3,%d3
    add.w   %d3,%d3
    move.l  0(%a2,%d3.w),%d0
    move.l  %d0,%d2
    bra.s   .Lr2\@
.Lr1\@:
    add.l   %d0,%d2
.Lr2\@:
    dbf     %d7,.Lr1\@
    bra.s   .Lsuma\@
.Lacel\@:
    move.l  %d4,%d1
    swap    %d1
    moveq   #0,%d2
    tst.w   %d5
    bmi.s   .Lmenos\@
    lsr.w   #1,%d7
    bcc.s   .Lp2\@
.Lp1\@:
    PASOA   0
.Lp2\@:
    PASOA   0
    dbf     %d7,.Lp1\@
.Lvel\@:
    swap    %d4
    move.w  %d1,%d4
    swap    %d4
    move.l  %d4,0x4E(%a0)
    bra     .Langulo\@
.Lmenos\@:
    lsr.w   #1,%d7
    bcc.s   .Ln2\@
.Ln1\@:
    PASOA   1
.Ln2\@:
    PASOA   1
    dbf     %d7,.Ln1\@
    bra.s   .Lvel\@
.Lm1\@:                                 | C = 0: lo siguiente del guion; C < 0: espera -C pasos pequeños
    beq     \raro
    add.w   %d6,%d7
    bgt     \raro
    move.w  %d7,0x28(%a0)
    COBRO   112
    bra     \fin
.Lm0\@:                                 | D = 0: quieto
    COBRO   38
    bra     \fin
.endm

| Caja ($34EA): x1 = x + caja x - anclaje x, x2 = x1 + ancho - 1; igual en y. Cambia d0-d7 y a1.
.macro CAJA
    movea.l 0x16(%a0),%a1
    movem.w -8(%a1),%d2-%d7
    move.w  0x20(%a0),%d0
    add.w   %d2,%d0
    sub.w   %d6,%d0
    move.w  0x24(%a0),%d1
    add.w   %d3,%d1
    sub.w   %d7,%d1
    add.w   %d0,%d4
    subq.w  #1,%d4
    add.w   %d1,%d5
    subq.w  #1,%d5
    movem.w %d0/%d1/%d4/%d5,0x36(%a0)
.endm

| $3656: la rutina de cada objeto de la lista a0.
eng_listas_c:
    lea     mov_tabla,%a2
lst_objeto:
    move.w  (%a0),%d0
    beq     lst_fin
lst_hay:
    movea.l 2(%a0),%a1
    cmpa.w  #0x0E0C,%a1
    bne     lst_otro
    subq.w  #4,%d0
    beq     lst_otro
    subq.w  #1,0x1A(%a0)                | animación ($2C5A)
    ble     lst_anima
    COBRO   144+50
lst_mover:
    MOVIMIENTO lst_caja, lst_raro
lst_caja:
    CAJA
    tst.b   0x5F(%a0)
    bne     lst_dispara
    COBRO   354
    movea.l 0x12(%a0),%a0
    move.w  (%a0),%d0
    bne     lst_hay
lst_fin:
    COBRO   16
    rts
lst_anima:
    bmi.s   1f
    movea.l 0x1C(%a0),%a1               | se acaba la cuenta: el siguiente dibujo
    move.l  (%a1)+,%d0
    beq.s   3f
    COBRO   144+134
2:  move.l  %d0,0x16(%a0)
    move.w  (%a1)+,0x1A(%a0)
    move.l  %a1,0x1C(%a0)
    bra     lst_mover
1:  clr.w   0x1A(%a0)                   | sin animación
    COBRO   144+58
    bra     lst_mover
3:  cmpi.l  #0x0E2A,(%a1)               | orden 0 y rutina: la corriente es seguir en otro sitio ($2C82)
    bne.s   4f
    movea.l 4(%a1),%a1
    COBRO   144+184
    move.l  (%a1)+,%d0
    bra.s   2b
4:  addq.w  #1,0x1A(%a0)                | otra: como estaba, y todo en el juego
lst_otro:
    COBRO   94
    move.l  0x12(%a0),-(%sp)
    movea.l 2(%a0),%a1
    jsr     (%a1)
    movea.l (%sp)+,%a0
    bra     eng_listas_c
    | el movimiento, en el juego (puede quitar el objeto: el siguiente se guarda antes)
lst_raro:
    move.l  0x12(%a0),-(%sp)
    jsr     0x9740
    cmpi.w  #4,(%a0)
    beq.s   1f
    CAJA
    tst.b   0x5F(%a0)
    bne.s   lst_dispara2
    COBRO   354
    movea.l (%sp)+,%a0
    bra     eng_listas_c
1:  COBRO   96
    movea.l (%sp)+,%a0
    bra     eng_listas_c
lst_dispara:
    move.l  0x12(%a0),-(%sp)
lst_dispara2:
    COBRO   340
    jsr     0x96CE
    movea.l (%sp)+,%a0
    bra     eng_listas_c

| $9734: movimiento y caja de un objeto.
eng_mover_c:
    lea     mov_tabla,%a2
    MOVIMIENTO mov_caja, mov_raro
mov_raro:
    jsr     0x9740
mov_caja:
    cmpi.w  #4,(%a0)
    beq.s   1f
    CAJA
    COBRO   274
    rts
1:  COBRO   40
    rts

| $34EA: solo la caja, sin tocar los registros.
eng_caja_c:
    movem.l %d0-%d1/%a1,-(%sp)
    COBRO   204
    movea.l 0x16(%a0),%a1
    move.w  0x20(%a0),%d0
    sub.w   (%a1)+,%d0
    add.w   -10(%a1),%d0
    move.w  0x24(%a0),%d1
    sub.w   (%a1),%d1
    add.w   -8(%a1),%d1
    move.w  %d0,0x36(%a0)
    move.w  %d1,0x38(%a0)
    add.w   -6(%a1),%d0
    subq.w  #1,%d0
    move.w  %d0,0x3A(%a0)
    add.w   -4(%a1),%d1
    subq.w  #1,%d1
    move.w  %d1,0x3C(%a0)
    movem.l (%sp)+,%d0-%d1/%a1
    rts
mover_fin:

| ---- otros bucles del juego, sin llamar a una rutina por objeto ------------------------------------------------
| $683C: cuántos enemigos hay en la lista $B4C (d1 -> $4E2), sin contar los tipos 80 y 84. De un grupo (+$34 distinto de
| 0, miembros con +$56 = su primero) se cuenta el primero ($3286 da el siguiente que no es de su grupo).
eng_cuenta_c:
.ifdef DEPURAR
    bsr     cobro_cuenta
.endif
    movea.l SOMBRA+0xB4C,%a1
    moveq   #0,%d1
    moveq   #80,%d3
    moveq   #84,%d4
1:  move.w  (%a1),%d2
    beq.s   9f
2:  cmp.w   %d3,%d2
    beq.s   3f
    cmp.w   %d4,%d2
    beq.s   3f
    addq.w  #1,%d1
3:  tst.b   0x34(%a1)
    bne.s   4f
    movea.l 0x12(%a1),%a1
    move.w  (%a1),%d2
    bne.s   2b
9:  move.w  %d1,SOMBRA+0x4E2
    rts
4:  jsr     0x3286                      | (el banco lo cobra solo)
    movea.l %a2,%a1
    bra.s   1b
.ifdef DEPURAR
cobro_cuenta:                           | sin el principio (el gancho) ni $3286 en los grupos
    movem.l %d2/%d7/%a1-%a2,-(%sp)
    movea.l SOMBRA+0xB4C,%a1
    moveq   #46,%d7
1:  move.w  (%a1),%d2
    beq.s   9f
    addi.w  #138,%d7
    cmpi.w  #80,%d2
    bne.s   2f
    subi.w  #18,%d7
2:  cmpi.w  #84,%d2
    bne.s   3f
    subq.w  #2,%d7
3:  movea.l 0x12(%a1),%a2
    tst.b   0x34(%a1)
    beq.s   5f
    subi.w  #54,%d7
    movea.l 0x56(%a1),%a2
4:  movea.l 0x12(%a2),%a2
    tst.w   (%a2)
    beq.s   5f
    tst.b   0x34(%a2)
    beq.s   5f
    cmpa.l  0x56(%a2),%a1
    beq.s   4b
5:  movea.l %a2,%a1
    bra.s   1b
9:  move.w  %d7,0xA1FF08
    movem.l (%sp)+,%d2/%d7/%a1-%a2
    rts
sigue_cuenta:
.endif

| $306E: el primer objeto de la lista a1 cuya caja toca la de d0-d3 (x1 y1 x2 y2); si se ha llegado al final, Z = 1. Los
| grupos (tipo $B8) llevan la caja de todos: si no la toca, se sigue detrás de su último (+$5A).
eng_nave_c:
.ifdef DEPURAR
    bsr     cobro_nave
.endif
1:  move.w  (%a1),%d4
    beq.s   9f
2:  cmp.w   0x3A(%a1),%d0
    bgt.s   3f
    cmp.w   0x36(%a1),%d2
    blt.s   3f
    cmp.w   0x3C(%a1),%d1
    bgt.s   3f
    cmp.w   0x38(%a1),%d3
    bge.s   5f
3:  cmpi.w  #0xB8,%d4
    beq.s   6f
4:  movea.l 0x12(%a1),%a1
    move.w  (%a1),%d4
    bne.s   2b
9:  rts
5:  cmpi.w  #0xB8,%d4                   | la toca: si es un grupo, se mira a sus miembros
    beq.s   4b
    movem.w 0x36(%a1),%d4-%d7
    cmpi.w  #0xB8,(%a1)                 | (Z = 0)
    rts
6:  movea.l 0x5A(%a1),%a1
    bra.s   4b
.ifdef DEPURAR
cobro_nave:                             | (el tst.w del principio lo cobra el gancho)
    movem.l %d4-%d7/%a1,-(%sp)
    moveq   #0,%d7
1:  tst.w   (%a1)
    beq.s   9f
    addi.w  #8+8+32+18+36+14,%d7
    cmp.w   0x3A(%a1),%d0
    bgt.s   3f
    addi.w  #12,%d7
    cmp.w   0x36(%a1),%d2
    blt.s   3f
    addi.w  #12,%d7
    cmp.w   0x3C(%a1),%d1
    bgt.s   3f
    addi.w  #12,%d7
    cmp.w   0x38(%a1),%d3
    blt.s   3f
    subq.w  #2,%d7
    cmpi.w  #0xB8,(%a1)
    beq.s   2f
    addi.w  #10+12+8+16,%d7
    bra.s   8f
2:  addi.w  #10+12+10+16+10,%d7
    movea.l 0x12(%a1),%a1
    bra.s   1b
3:  addi.w  #8+12+10+16+10,%d7
    cmpi.w  #0xB8,(%a1)
    bne.s   4f
    addi.w  #14,%d7
    movea.l 0x5A(%a1),%a1
4:  movea.l 0x12(%a1),%a1
    bra.s   1b
9:  addi.w  #34,%d7
8:  subq.w  #8,%d7
    move.w  %d7,0xA1FF08
    movem.l (%sp)+,%d4-%d7/%a1
    rts
sigue_nave:
.endif

| $5550: si la caja del objeto a0 toca la de la nave, Z = 0 (con las dos cajas en d0-d7, como el original).
eng_nave_caja_c:
    tst.w   SOMBRA+0x430
    bne.s   9f
    move.w  0x36(%a0),%d0
    cmp.w   NAVE_CAJA+4,%d0
    bgt.s   1f
    move.w  0x3A(%a0),%d2
    cmp.w   NAVE_CAJA,%d2
    blt.s   2f
    move.w  0x38(%a0),%d1
    cmp.w   NAVE_CAJA+6,%d1
    bgt.s   3f
    move.w  0x3C(%a0),%d3
    cmp.w   NAVE_CAJA+2,%d3
    blt.s   4f
    movem.w NAVE_CAJA,%d4-%d7
    COBRO   86+48+36
    andi    #0xFB,%ccr
    rts
.ifdef DEPURAR
1:  COBRO   86+14+36
    bra.s   8f
2:  COBRO   86+26+36
    bra.s   8f
3:  COBRO   86+38+36
    bra.s   8f
4:  COBRO   86+50+36
.else
1:
2:
3:
4:
.endif
8:  moveq   #0,%d4
    rts
9:  COBRO   10+4+16
    moveq   #0,%d4
    rts

| $3554 cuando el scroll se ha movido (desde eng_sucesos_c, con la vuelta a quien llamó a $3554 en la pila): las dos
| tablas de sucesos (14 bytes: y, dato...; y < 0 al final), los que están entre el scroll de la última vez (d0) y el de
| ahora (d1): d1 <= y < d0. d0 y d1 no pueden ser negativos (el final de la tabla se reconoce al no ser y >= d0).
.macro SUCESOS vez, rutina
.ifdef DEPURAR
    bsr     cobro_sucesos_mov
.endif
    bra.s   2f
1:  lea     14(%a1),%a1
2:  cmp.w   (%a1),%d0
    ble.s   1b
    move.w  (%a1),%d2
    bmi.s   3f
    cmp.w   %d2,%d1
    bgt.s   1b
    move.w  2(%a1),%d0
    move.l  %a1,-(%sp)
    jsr     \rutina
    movea.l (%sp)+,%a1
    move.w  \vez,%d0
    move.w  SOMBRA+0xCD0,%d1
.ifdef DEPURAR
    lea     14(%a1),%a1
    COBRO   54
    bsr     cobro_sucesos_mov
    lea     -14(%a1),%a1
.endif
    bra.s   1b
3:  cmp.w   %d0,%d1
    bge.s   9f
    move.w  %d1,\vez
.endm
eng_sucesos_mov:
    COBRO   24
    movea.l CABECERA_RAM+0x38,%a1
    SUCESOS SOMBRA+0xCD2, SUCESO_1
    COBRO   68
    movea.l SUCESOS_2,%a1
    move.w  SOMBRA+0xCD4,%d0
    move.w  SOMBRA+0xCD0,%d1
    SUCESOS SOMBRA+0xCD4, SUCESO_2
9:  COBRO   40
    rts
.ifdef DEPURAR
| Lo que tardaba el original desde a1 hasta el siguiente suceso o el final de la tabla. Por tramos, para que las
| interrupciones caigan donde caían: el scroll ($CD0) cambia en la VBL y se vuelve a leer tras cada suceso.
cobro_sucesos_mov:
    movem.l %d2/%d7/%a1,-(%sp)
    moveq   #0,%d7
1:  move.w  (%a1),%d2
    bmi.s   8f
    addi.w  #48,%d7
    cmp.w   %d2,%d0
    ble.s   2f
    addi.w  #12,%d7
    cmp.w   %d2,%d1
    ble.s   3f
2:  lea     14(%a1),%a1
    bra.s   1b
3:  addi.w  #84-60-18,%d7
8:  addi.w  #18,%d7
    move.w  %d7,0xA1FF08
    movem.l (%sp)+,%d2/%d7/%a1
    rts
sigue_sucesos:
.endif
.endif
