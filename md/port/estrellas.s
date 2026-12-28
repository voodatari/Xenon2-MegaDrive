| SPDX-License-Identifier: GPL-3.0-or-later
| Estrellas de un punto del juego ($22DA) en la escena (escena.c, estrellas_apuntar): las 48 del juego, en orden; las
| que caen donde el fondo es negro se apuntan como objetos de un punto con id 128 + i (bob_registrar). Es el bucle de
| estrellas_apuntar y fondo_color de escena.c en ensamblador: en C costaba unos 800 ciclos por estrella.
| Desplazamientos de Fondo (escena.c los comprueba con _Static_assert):
    .set    F_LEJ, 0                    | capa lejana (0 = no hay)
    .set    F_LEJ_FILA, 4
    .set    F_MAPA, 6                   | mapa de trabajo (0 = este paso no lo dibuja)
    .set    F_FOTO, 10                  | foto de las filas m0.. (0 = no vale)
    .set    F_TILES, 14
    .set    F_M0, 18
    .set    F_FINO, 20
    .set    FOTO_FILAS, 13
    .set    ARGS, 48                    | 11 registros guardados + la vuelta

    .section .text
    .globl  estrellas_bucle
| void estrellas_bucle(const Fondo* fd, const volatile uint16_t* r, const uint16_t* graficos): r = registros de las
| estrellas (6 bytes: +0 desplazamiento en la pantalla, +2 su bit), graficos = los 4 gráficos de un punto (9 palabras
| cada uno: las 12 primeras estrellas el primero, y así). Cambia objeto_actual.
| Registros: a2 = estrella, a3 = gráfico, a4 = capa lejana, a6 = fd, d5 = las que quedan con ese gráfico, d6 = id,
| d7 = estrellas que quedan; en cada una d1 = x, d2 = y (los de bob_registrar).
estrellas_bucle:
    movem.l %d2-%d7/%a2-%a6,-(%sp)
    movea.l ARGS(%sp),%a6
    movea.l ARGS+4(%sp),%a2
    movea.l ARGS+8(%sp),%a3
    movea.l F_LEJ(%a6),%a4
    moveq   #12,%d5
    move.w  #0x100,%d6
    moveq   #47,%d7
1:  move.w  2(%a2),%d1                  | el bit (0 = no hay estrella)
    beq     90f
    move.w  (%a2),%d0                   | desplazamiento: y * 160 + byte
    cmpi.w  #192*160,%d0
    bcc     90f
    | d3 = ceros por delante del bit = 15 - su número
    moveq   #0,%d3
    cmpi.w  #0xFF,%d1
    bhi.s   2f
    lsl.w   #8,%d1
    addq.w  #8,%d3
2:  cmpi.w  #0xFFF,%d1
    bhi.s   3f
    lsl.w   #4,%d1
    addq.w  #4,%d3
3:  cmpi.w  #0x3FFF,%d1
    bhi.s   4f
    lsl.w   #2,%d1
    addq.w  #2,%d3
4:  tst.w   %d1
    bmi.s   5f
    addq.w  #1,%d3
    | y = desplazamiento / 160 (= (desplazamiento / 32) / 5, de la tabla); x = el resto * 8 + d3
5:  move.w  %d0,%d2
    lsr.w   #5,%d2
    lea     estrella_fila(%pc),%a5
    moveq   #0,%d4
    move.b  0(%a5,%d2.w),%d4
    move.w  %d4,%d2                     | y
    lsl.w   #5,%d4
    sub.w   %d4,%d0
    lsl.w   #2,%d4
    sub.w   %d4,%d0                     | el resto: byte en la línea
    lsl.w   #3,%d0
    add.w   %d3,%d0
    move.w  %d0,%d1                     | x
    | el tile del mapa, si lo hay: opaco, o con máscara y su bit puesto, decide el color; si no, la capa lejana
    tst.l   F_MAPA(%a6)
    beq     30f
    move.w  F_FINO(%a6),%d0
    add.w   %d2,%d0                     | yy = y + fino
    move.w  %d0,%d4
    andi.w  #15,%d4                     | línea en el tile
    lsr.w   #4,%d0                      | r = fila desde m0
    move.w  %d0,%d3
    add.w   F_M0(%a6),%d3               | m
    cmpi.w  #300,%d3
    bcc     30f
    movea.l F_FOTO(%a6),%a5
    cmpa.w  #0,%a5
    beq.s   10f
    cmpi.w  #FOTO_FILAS,%d0
    bcs.s   11f                         | en la foto: fila r
10: movea.l F_MAPA(%a6),%a5             | en el mapa: fila m
    move.w  %d3,%d0
11: move.w  %d0,%d3                     | a5 += fila * 40
    lsl.w   #3,%d0
    lsl.w   #5,%d3
    add.w   %d3,%d0
    adda.w  %d0,%a5
    move.w  %d1,%d0
    lsr.w   #3,%d0
    andi.w  #-2,%d0
    move.w  0(%a5,%d0.w),%d0            | n (0 = sin tile)
    beq     30f
    move.w  %d0,%d3                     | (su signo: < 0 = con máscara)
    andi.l  #0x7FFF,%d0
    lsl.l   #4,%d0
    movea.l F_TILES(%a6),%a5
    adda.l  %d0,%a5
    move.w  %d4,%d0
    lsl.w   #3,%d0                      | línea * 8 bytes
    tst.w   %d3
    bmi.s   20f
    adda.w  %d0,%a5                     | opaco: 4 palabras por línea
    move.w  (%a5)+,%d0
    or.w    (%a5)+,%d0
    or.w    (%a5)+,%d0
    or.w    (%a5),%d0
    move.w  %d1,%d3
    not.w   %d3
    andi.w  #15,%d3
    btst    %d3,%d0
    bne.s   90f
    bra.s   40f
20: add.w   %d4,%d0                     | con máscara: 5 palabras por línea, la primera es la máscara
    add.w   %d4,%d0
    adda.w  %d0,%a5
    move.w  %d1,%d3
    not.w   %d3
    andi.w  #15,%d3
    move.w  (%a5)+,%d0
    btst    %d3,%d0
    beq.s   30f
    move.w  (%a5)+,%d0
    or.w    (%a5)+,%d0
    or.w    (%a5)+,%d0
    or.w    (%a5),%d0
    btst    %d3,%d0
    bne.s   90f
    bra.s   40f
    | capa lejana (2 planos de 40 bytes por línea, 192 líneas)
30: move.l  %a4,%d0
    beq.s   40f
    move.w  F_LEJ_FILA(%a6),%d0
    add.w   %d2,%d0
    cmpi.w  #192,%d0
    bcs.s   31f
    subi.w  #192,%d0
31: move.w  %d0,%d3                     | línea * 80 + x / 8
    lsl.w   #4,%d0
    lsl.w   #6,%d3
    add.w   %d3,%d0
    move.w  %d1,%d3
    lsr.w   #3,%d3
    add.w   %d3,%d0
    lea     0(%a4,%d0.w),%a5
    move.w  %d1,%d3
    not.w   %d3                         | (btst en memoria: el bit módulo 8 = 7 - x % 8)
    btst    %d3,(%a5)
    bne.s   90f
    btst    %d3,40(%a5)
    bne.s   90f
    | se ve: se apunta
40: move.w  %d6,objeto_actual+2
    move.l  %a3,%d0
    jsr     bob_registrar
90: addq.l  #6,%a2
    addq.w  #2,%d6
    subq.w  #1,%d5
    bne.s   91f
    moveq   #12,%d5
    lea     18(%a3),%a3
91: dbf     %d7,1b
    movem.l (%sp)+,%d2-%d7/%a2-%a6
    rts

| línea de la pantalla de cada 32 bytes: (k * 32) / 160 = k / 5
estrella_fila:
    .set    k, 0
    .rept   960
    .byte   k / 5
    .set    k, k + 1
    .endr
    .even
