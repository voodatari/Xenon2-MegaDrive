| SPDX-License-Identifier: GPL-3.0-or-later
| Lista de sprites de una escena (escena.c, objetos_preparar), de los objetos que apuntó bob_registrar (enganches.s).
| Para cada uno, del de encima al de abajo: quita los repetidos (el mismo gráfico en el mismo sitio que el de encima:
| el jefe del nivel 3 repite piezas y en la consola cada copia gasta sprites de la línea), le pone ord (cuántos del mismo
| objeto del juego van seguidos encima), lo busca en la escena anterior (mismo objeto y ord, hasta 8 por detrás del
| cursor: el orden casi no cambia) para la interpolación y hace su sprite.
| Casi todos son los del paso anterior con el mismo gráfico y siguen dentro de la pantalla: esos heredan de su pareja el
| hueco de los patrones, los atributos y el tamaño, y solo cambia su sitio (camino corto, desde 15). Los demás (31) leen
| la cabecera del gráfico y buscan sus patrones por la clave; lo que no es un gráfico de una banda (hasta 32 líneas) con
| los patrones ya en la VRAM va al C: bloques de tiles (bloque_preparar), gráficos más altos (bob_preparar) y patrones que
| hay que subir (bob_hueco_lento).
| Los desplazamientos son los de Escena, Huecos y Spr en escena.c (allí se comprueban con _Static_assert).

    .set    E_BOBS, 0
    .set    E_OTRA, 4
    .set    E_LIBRE, 8
    .set    E_GEN, 16
    .set    E_N, 18
    | Registro (Bob): gráfico | tipo << 24, x, y, objeto del juego, dy, dx, ord, hueco ($FF = no es un sprite de una
    | banda que se vea), atributos y tamaño << 8 de su sprite
    .set    B_GFX, 0
    .set    B_X, 4
    .set    B_Y, 6
    .set    B_OBJ, 8
    .set    B_DY, 10
    .set    B_DX, 11
    .set    B_ORD, 12
    .set    B_HUECO, 13
    .set    B_ATTR, 14
    .set    B_TAM, 16
    .set    BOB, 18
    | tablas de los huecos, desde a6 = H + 576 (H.paso)
    .set    H_BASE, 576
    .set    H_CLAVE, 0-H_BASE
    .set    H_CELDA, 384-H_BASE
    .set    H_LINEA, 672-H_BASE
    .set    H_U0, 768-H_BASE
    .set    H_NU, 864-H_BASE
    .set    H_INDICE, 960-H_BASE
    .set    H_UNIDAD, 1216-H_BASE
    .set    SPR_MAX, 80
    .set    LINEA_FIN, 192
    .set    MAXD, 64                    | un objeto que salta más que esto entre dos pasos no se interpola
    | variables en la pila
    .set    L_PASO, 0                   | [paso] (byte)
    .set    L_TAM, 2
    .set    ARG_E, L_TAM+48             | 11 registros guardados + la vuelta
    .set    ARG_SPR, L_TAM+52
    .set    ARG_NAVE, L_TAM+56          | x << 16 | y de la nave
    .set    ARG_NAVED, L_TAM+60         | su dy << 8 | dx en la palabra baja (0 = no se sabe)

    .section .text
    .globl  objetos_lista
| void objetos_lista(const Escena* e, Spr* spr, uint32_t nave, uint32_t naved): del último objeto apuntado al primero (el de encima, primero), hasta
| SPR_MAX sprites; deja en nspr cuántos ha puesto. Detrás del último objeto de la escena hay sitio para otro (el tope
| lo deja libre): ahí se pone uno que no es igual a ninguno.
| Registros: a2 = objeto, a3 = cursor en la escena anterior (el siguiente que se mira), a4 = su primer objeto,
| a5 = siguiente sprite, a6 = H.paso, d6 = sprites puestos, d7 = objetos que quedan.
objetos_lista:
    movem.l %d2-%d7/%a2-%a6,-(%sp)
    lea     -L_TAM(%sp),%sp
    movea.l ARG_E(%sp),%a0
    movea.l ARG_SPR(%sp),%a5
    lea     H+H_BASE,%a6
    move.b  paso,L_PASO(%sp)
    move.w  E_N(%a0),%d7
    movea.l E_LIBRE(%a0),%a2
    moveq   #-1,%d0
    move.l  %d0,B_GFX(%a2)
    clr.w   B_OBJ(%a2)
    suba.l  %a3,%a3                     | sin escena anterior: cursor antes del primero
    movea.w #1,%a4
    movea.l E_OTRA(%a0),%a1             | la escena anterior, si es de esta generación
    move.w  E_GEN(%a1),%d0
    cmp.w   gen,%d0
    bne.s   1f
    movea.l E_BOBS(%a1),%a4
    movea.l E_LIBRE(%a1),%a3            | el cursor empieza en su último objeto
    lea     -BOB(%a3),%a3
1:  moveq   #0,%d6                      | tras los que ya hay (nspr)
    move.b  nspr,%d6
    move.w  %d6,%d0
    mulu.w  #10,%d0
    adda.l  %d0,%a5
    dbf     %d7,10f
    bra     99f

10: lea     -BOB(%a2),%a2
    move.l  (%a2),%d0                   | gráfico | tipo << 24
    move.w  B_OBJ(%a2),%d4
    cmp.l   BOB+B_GFX(%a2),%d0
    bne.s   13f
    move.l  B_X(%a2),%d1
    cmp.l   BOB+B_X(%a2),%d1
    beq     70f                         | repetido del de encima
13: moveq   #0,%d5                      | ord
    cmp.w   BOB+B_OBJ(%a2),%d4
    beq     72f
14: move.b  %d5,B_ORD(%a2)
    cmpa.l  %a4,%a3
    bcs     30f                         | no quedan en la anterior
    cmp.w   B_OBJ(%a3),%d4
    bne     20f
    cmp.b   B_ORD(%a3),%d5
    bne     20f
    movea.l %a3,%a0
15: lea     -BOB(%a0),%a3               | a0 = pareja; el cursor pasa detrás
    cmp.l   (%a0),%d0
    bne     25f
    | el mismo gráfico: lo que se ha movido (la pareja menos este)
    move.w  B_X(%a2),%d1
    move.w  B_X(%a0),%d2
    sub.w   %d1,%d2
    move.w  B_Y(%a2),%d3
    move.w  B_Y(%a0),%d5
    sub.w   %d3,%d5
    move.w  %d2,%d4
    addi.w  #MAXD,%d4
    cmpi.w  #2*MAXD,%d4
    bhi     30f
    move.w  %d5,%d4
    addi.w  #MAXD,%d4
    cmpi.w  #2*MAXD,%d4
    bhi     30f
    move.b  %d5,B_DY(%a2)
    move.b  %d2,B_DX(%a2)
    moveq   #0,%d4
    move.b  B_HUECO(%a0),%d4
    bmi     31f
    | con su esquina dentro de la pantalla se ve seguro
    movea.l %d0,%a1                     | (el 68000 no usa el byte alto de la dirección)
    sub.w   (%a1),%d1
    cmpi.w  #320,%d1
    bcc     31f
    sub.w   2(%a1),%d3
    cmpi.w  #LINEA_FIN,%d3
    bcc     31f
    | su hueco se usó en el paso anterior (nadie lo ha podido coger desde entonces) o ya en este
    move.b  0(%a6,%d4.w),%d2
    cmp.b   L_PASO(%sp),%d2
    beq.s   17f
    addq.b  #1,%d2
    cmp.b   L_PASO(%sp),%d2
    bne     31f
    lea     0(%a6,%d4.w),%a1            | (hueco_usar: el hueco y sus unidades)
    move.b  %d2,(%a1)
    moveq   #0,%d5
    move.b  H_U0(%a1),%d5
    move.b  H_NU(%a1),%d0
    lea     H_UNIDAD(%a6),%a1
    adda.w  %d5,%a1
16: move.b  %d2,(%a1)+
    subq.b  #1,%d0
    bne.s   16b
17: cmpi.w  #SPR_MAX,%d6
    bcc     91f
    move.b  %d4,B_HUECO(%a2)
    addi.w  #128,%d3
    move.w  %d3,(%a5)+
    addq.w  #1,%d6
    move.w  B_TAM(%a0),%d0
    move.w  %d0,B_TAM(%a2)
    move.b  %d6,%d0
    move.w  %d0,(%a5)+
    move.w  B_ATTR(%a0),%d0
    move.w  %d0,B_ATTR(%a2)
    move.w  %d0,(%a5)+
    addi.w  #128,%d1
    move.w  %d1,(%a5)+
    move.w  B_DY(%a2),(%a5)+
90: dbf     %d7,10b
99: move.b  %d6,nspr
    lea     L_TAM(%sp),%sp
    movem.l (%sp)+,%d2-%d7/%a2-%a6
    rts

    | el repetido no se pone (se queda con el objeto y el ord del de encima: es igual a él)
70: move.w  BOB+B_OBJ(%a2),B_OBJ(%a2)
    move.b  BOB+B_ORD(%a2),B_ORD(%a2)
91: st      B_HUECO(%a2)
    dbf     %d7,10b
    bra.s   99b
72: move.b  BOB+B_ORD(%a2),%d5
    addq.b  #1,%d5
    bra     14b

    | no es el del cursor: los 7 de detrás
20: movea.l %a3,%a0
    moveq   #6,%d3
21: lea     -BOB(%a0),%a0
    cmpa.l  %a4,%a0
    bcs.s   30f
    cmp.w   B_OBJ(%a0),%d4
    bne.s   22f
    cmp.b   B_ORD(%a0),%d5
    beq     15b
22: dbf     %d3,21b
    bra.s   30f

    | otro gráfico (o bloque de tiles) del mismo objeto
25: move.l  (%a0),%d1
    eor.l   %d0,%d1
    btst    #26,%d1
    bne.s   30f                         | un bloque de tiles y un gráfico: no
    move.w  B_X(%a0),%d1                | dx = x en la anterior - x
    move.w  B_X(%a2),%d2
    btst    #26,%d0
    beq.s   26f
    andi.w  #-16,%d1                    | bloque: x lleva las columnas en los 4 bits bajos
    andi.w  #-16,%d2
26: sub.w   %d2,%d1
    move.w  B_Y(%a0),%d2
    sub.w   B_Y(%a2),%d2                | dy
    move.w  %d1,%d3                     | si salta más de MAXD, nada
    addi.w  #MAXD,%d3
    cmpi.w  #2*MAXD,%d3
    bhi.s   30f
    move.w  %d2,%d3
    addi.w  #MAXD,%d3
    cmpi.w  #2*MAXD,%d3
    bhi.s   30f
    move.b  %d2,B_DY(%a2)
    move.b  %d1,B_DX(%a2)
    bra.s   31f
30: clr.w   B_DY(%a2)
    | sin pareja: si está junto a la nave (x - 48..+48, y - 64..+32: lo que acaba de disparar), se mueve con ella
    move.w  ARG_NAVED+2(%sp),%d1
    beq.s   31f
    move.w  B_X(%a2),%d2
    sub.w   ARG_NAVE(%sp),%d2
    addi.w  #48,%d2
    cmpi.w  #96,%d2
    bhi.s   31f
    move.w  B_Y(%a2),%d2
    sub.w   ARG_NAVE+2(%sp),%d2
    addi.w  #64,%d2
    cmpi.w  #96,%d2
    bhi.s   31f
    move.w  %d1,B_DY(%a2)
    | el sprite, desde la cabecera del gráfico
31: cmpi.w  #SPR_MAX,%d6
    bcc     91b
    btst    #26,%d0
    bne     80f                         | bloque de tiles
    move.l  %d0,%d1
    andi.l  #0xFFFFFF,%d1
    movea.l %d1,%a0                     | cabecera: +0 anclaje x, +2 anclaje y, +4 ancho, +6 alto - 1
    move.w  4(%a0),%d2
    subq.w  #1,%d2                      | ancho - 1
    cmpi.w  #31,%d2
    bhi     91b                         | (no es un gráfico válido)
    move.w  6(%a0),%d3                  | alto - 1
    cmpi.w  #31,%d3
    bhi     81f                         | más de una banda
    | ¿se ve en x, en la escena o en la interpolación desde la anterior? max(x, x+dx) + ancho > 0, min(x, x+dx) < 320
    move.w  B_X(%a2),%d4
    sub.w   (%a0),%d4                   | x
    move.b  B_DX(%a2),%d5
    ext.w   %d5                         | dx
    move.w  %d4,%d1
    tst.w   %d5
    bmi.s   42f
    add.w   %d5,%d1                     | dx >= 0: max = x + dx, min = x
    add.w   %d2,%d1
    bmi     91b
    cmpi.w  #320,%d4
    bge     91b
    bra.s   43f
42: add.w   %d2,%d1                     | dx < 0: max = x, min = x + dx
    bmi     91b
    move.w  %d4,%d1
    add.w   %d5,%d1
    cmpi.w  #320,%d1
    bge     91b
43: addi.w  #128,%d4
    move.w  %d4,6(%a5)                  | x del sprite (si no se pone, el sitio sirve para el siguiente)
    | clave de los patrones: gráfico | modo << 27 (banda 0)
    andi.l  #0x03000000,%d0
    lsl.l   #3,%d0
    add.l   %a0,%d0
    movea.l %d0,%a1
    | y: max(sy, sy+dy) + alto > 0, sy + min(0, dy) < LINEA_FIN
    move.w  B_Y(%a2),%d1
    sub.w   2(%a0),%d1                  | sy
    move.b  B_DY(%a2),%d0
    ext.w   %d0                         | dy
    bmi.s   44f
    add.w   %d1,%d0
    add.w   %d3,%d0
    bmi     91b
    cmpi.w  #LINEA_FIN,%d1
    bge     91b
    bra.s   45f
44: add.w   %d1,%d0
    cmpi.w  #LINEA_FIN,%d0
    bge     91b
    move.w  %d1,%d0
    add.w   %d3,%d0
    bmi     91b
    | tamaño del sprite: (celdas de ancho - 1) << 2 | (celdas de alto - 1)
45: lsr.w   #3,%d2
    lsl.w   #2,%d2
    lsr.w   #3,%d3
    or.w    %d3,%d2
    | dispersión de la clave (clave_dispersion): (a >> 1) ^ (a >> 8) ^ b ^ (b >> 5), a/b = mitad baja/alta
    move.l  %a1,%d0
    move.w  %d0,%d3
    lsr.w   #1,%d3
    move.w  %d0,%d4
    lsr.w   #8,%d4
    eor.w   %d4,%d3
    swap    %d0
    eor.w   %d0,%d3
    lsr.w   #5,%d0
    eor.w   %d0,%d3
    andi.w  #0xFF,%d3
    lea     H_INDICE(%a6),%a0
    moveq   #0,%d4
    move.b  0(%a0,%d3.w),%d4
    beq.s   46f
    subq.w  #1,%d4                      | hueco j
    move.w  %d4,%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    lea     H_CLAVE(%a6),%a0
    cmpa.l  0(%a0,%d0.w),%a1            | H.clave[j]
    beq.s   50f
46: eori.w  #128,%d3                    | la otra posición
    lea     H_INDICE(%a6),%a0
    moveq   #0,%d4
    move.b  0(%a0,%d3.w),%d4
    beq     82f
    subq.w  #1,%d4
    move.w  %d4,%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    lea     H_CLAVE(%a6),%a0
    cmpa.l  0(%a0,%d0.w),%a1
    bne     82f
    | hueco_usar(j): el hueco y sus unidades son de esta preparación (si no lo eran ya)
50: lea     0(%a6,%d4.w),%a0            | H.paso + j
    move.b  L_PASO(%sp),%d0
    cmp.b   (%a0),%d0
    beq.s   52f
    move.b  %d0,(%a0)
    moveq   #0,%d3
    move.b  H_U0(%a0),%d3
    move.b  H_NU(%a0),%d5
    lea     H_UNIDAD(%a6),%a1
    adda.w  %d3,%a1
51: move.b  %d0,(%a1)+
    subq.b  #1,%d5
    bne.s   51b
    | el sprite: y, tamaño y enlace, atributos (línea de paleta << 13 | celda), x (ya puesto), dy, dx
52: move.b  %d4,B_HUECO(%a2)
    moveq   #0,%d3
    move.b  H_LINEA(%a0),%d3
    ror.w   #3,%d3
    adda.w  %d4,%a0                     | H.paso + 2j
    or.w    H_CELDA(%a0),%d3
    addi.w  #128,%d1
    move.w  %d1,(%a5)+
    lsl.w   #8,%d2
    move.w  %d2,B_TAM(%a2)
    addq.w  #1,%d6
    move.b  %d6,%d2
    move.w  %d2,(%a5)+
    move.w  %d3,B_ATTR(%a2)
    move.w  %d3,(%a5)+
    addq.l  #2,%a5
    move.w  B_DY(%a2),(%a5)+
    bra     90b

    | patrones que no están: escena.c los busca en el catálogo o los convierte (devuelve el hueco o -1)
82: movem.l %d1-%d2,-(%sp)
    move.l  %a2,-(%sp)
    move.l  %a1,-(%sp)
    jsr     bob_hueco_lento
    addq.l  #8,%sp
    movem.l (%sp)+,%d1-%d2
    move.w  %d0,%d4
    bmi     91b
    lea     0(%a6,%d4.w),%a0            | (hueco_subir ya lo ha marcado como usado)
    bra     52b
    | bloque de tiles o gráfico de varias bandas: en C (ponen sprites desde nspr)
80: move.b  %d6,nspr
    move.l  %a2,-(%sp)
    jsr     bloque_preparar
    bra.s   83f
81: move.b  %d6,nspr
    move.l  %a2,-(%sp)
    jsr     bob_preparar
83: addq.l  #4,%sp
    moveq   #0,%d6
    move.b  nspr,%d6
    movea.l ARG_SPR(%sp),%a5
    move.w  %d6,%d0
    mulu.w  #10,%d0
    adda.l  %d0,%a5
    bra     91b

| void sat_interpolar(const Spr* s, int n, const int8_t* t): los n sprites (n >= 1) con y + t[dy] y x + t[dx] al puerto de
| datos del VDP, que ya apunta a la tabla de sprites (escena.c, sat_escribir).
    .globl  sat_interpolar
sat_interpolar:
    movem.l %d2-%d6/%a3,-(%sp)
    movea.l 28(%sp),%a0
    move.w  34(%sp),%d6
    movea.l 36(%sp),%a3
    lea     0xC00000,%a1
    subq.w  #1,%d6
1:  movem.w (%a0)+,%d0-%d3              | y, tamaño y enlace, atributos, x
    move.b  (%a0)+,%d4
    ext.w   %d4
    move.b  0(%a3,%d4.w),%d5
    ext.w   %d5
    add.w   %d5,%d0
    swap    %d0
    move.w  %d1,%d0
    move.l  %d0,(%a1)
    move.b  (%a0)+,%d4
    ext.w   %d4
    move.b  0(%a3,%d4.w),%d5
    ext.w   %d5
    add.w   %d5,%d3
    swap    %d2
    move.w  %d3,%d2
    move.l  %d2,(%a1)
    dbf     %d6,1b
    movem.l (%sp)+,%d2-%d6/%a3
    rts

| Una celda del marcador (escena.c, marcador_celda): los 4 planos de sus 8 filas (m, saltos de 40 y 160 bytes) a un
| patrón de 4 bits por píxel en la VRAM (MARCADOR_CELDA + c). Línea de paleta: la primera (la que tenía, luego 1-3) cuyo
| índice cambiado (trio[k-1]) no sale en la celda; sus píxeles de color 0 pasan a ese índice. Si la línea cambia (o
| valido = 0), la entrada del plano window. tabla = plano_a_nibbles: 4 tablas de 256 longs, una por plano.
| void marcador_celda_s(const uint8_t* m, int c, const uint8_t* trio, uint8_t* linea, const uint32_t* tabla, int valido)
    .set    MC, 48                      | argumentos tras guardar 11 registros
    .globl  marcador_celda_s
marcador_celda_s:
    movem.l %d2-%d7/%a2-%a6,-(%sp)
    movea.l MC(%sp),%a0                 | m
    move.l  MC+4(%sp),%d7               | c
    movea.l MC+12(%sp),%a3              | &linea[c]
    moveq   #0,%d6                      | línea elegida
    moveq   #0,%d5                      | su índice en los 8 píxeles (0: nada que rellenar)
    move.l  MC+8(%sp),%d0
    beq.s   9f                          | sin nivel: línea 0
    movea.l %d0,%a2
    moveq   #0,%d4
    move.b  (%a3),%d4                   | primero la que tenía
    beq.s   2f
    move.w  %d4,%d3
    bsr     marcador_prueba
    beq.s   5f
2:  moveq   #1,%d3
3:  cmp.w   %d4,%d3
    beq.s   4f
    bsr     marcador_prueba
    beq.s   5f
4:  addq.w  #1,%d3
    cmpi.w  #4,%d3
    bcs.s   3b
    bra.s   9f
5:  move.w  %d3,%d6
    moveq   #0,%d5
    move.b  -1(%a2,%d3.w),%d5
    mulu.w  #0x1111,%d5
    move.w  %d5,%d0
    swap    %d5
    move.w  %d0,%d5
9:  lea     0xC00000,%a4
    move.w  %d7,%d0                     | VRAM (MARCADOR_CELDA + c) * 32 = $B680 + 32 c
    lsl.w   #5,%d0
    addi.w  #0x4000+0x3680,%d0          | escritura en VRAM: $4000 | dirección & $3FFF, y dirección >> 14 = 2
    swap    %d0
    move.w  #2,%d0
    move.l  %d0,4(%a4)
    movea.l %a0,%a1
    movea.l MC+16(%sp),%a2              | tablas de los planos 0-3: a2, a5, a6, a0
    lea     1024(%a2),%a5
    lea     2048(%a2),%a6
    lea     3072(%a2),%a0
    moveq   #7,%d3
    tst.l   %d5
    bne.s   6f
1:  moveq   #0,%d0
    move.b  (%a1),%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    move.l  0(%a2,%d0.w),%d1
    moveq   #0,%d0
    move.b  40(%a1),%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    or.l    0(%a5,%d0.w),%d1
    moveq   #0,%d0
    move.b  80(%a1),%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    or.l    0(%a6,%d0.w),%d1
    moveq   #0,%d0
    move.b  120(%a1),%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    or.l    0(%a0,%d0.w),%d1
    move.l  %d1,(%a4)
    lea     160(%a1),%a1
    dbf     %d3,1b
    bra.s   7f
6:  moveq   #0,%d0                      | lo mismo, con los píxeles de color 0 (ningún plano) al índice d5
    move.b  (%a1),%d0
    move.b  %d0,%d2
    add.w   %d0,%d0
    add.w   %d0,%d0
    move.l  0(%a2,%d0.w),%d1
    moveq   #0,%d0
    move.b  40(%a1),%d0
    or.b    %d0,%d2
    add.w   %d0,%d0
    add.w   %d0,%d0
    or.l    0(%a5,%d0.w),%d1
    moveq   #0,%d0
    move.b  80(%a1),%d0
    or.b    %d0,%d2
    add.w   %d0,%d0
    add.w   %d0,%d0
    or.l    0(%a6,%d0.w),%d1
    moveq   #0,%d0
    move.b  120(%a1),%d0
    or.b    %d0,%d2
    add.w   %d0,%d0
    add.w   %d0,%d0
    or.l    0(%a0,%d0.w),%d1
    not.b   %d2                         | píxeles vacíos: un 1 en su nibble (tabla del plano 0), por 15, y el índice
    moveq   #0,%d0
    move.b  %d2,%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    move.l  0(%a2,%d0.w),%d0
    move.l  %d0,%d2
    lsl.l   #4,%d2
    sub.l   %d0,%d2
    and.l   %d5,%d2
    or.l    %d2,%d1
    move.l  %d1,(%a4)
    lea     160(%a1),%a1
    dbf     %d3,6b
7:  cmp.b   (%a3),%d6
    bne.s   8f
    tst.l   MC+20(%sp)
    bne.s   0f
8:  move.b  %d6,(%a3)
    move.w  %d7,%d0                     | VRAM_WINDOW + FILA_MARCADOR * 128 + 2 c = $BC00 + 2 c
    add.w   %d0,%d0
    addi.w  #0x4000+0x3C00,%d0
    swap    %d0
    move.w  #2,%d0
    move.l  %d0,4(%a4)
    move.w  %d6,%d0                     | prioridad, línea << 13, patrón MARCADOR_CELDA + c
    ror.w   #3,%d0
    addi.w  #0x8000+1460,%d0
    add.w   %d7,%d0
    move.w  %d0,(%a4)
0:  movem.l (%sp)+,%d2-%d7/%a2-%a6
    rts

| ¿Sale el índice trio[d3-1] en la celda a0? Z = 1 si no (la línea d3 sirve). Usa d0-d2 y a1.
marcador_prueba:
    movem.l %d3-%d7,-(%sp)
    move.b  -1(%a2,%d3.w),%d0
    btst    #0,%d0                      | cada plano se compara con su bit: 0 -> el byte tal cual, 1 -> invertido
    seq     %d4
    btst    #1,%d0
    seq     %d5
    btst    #2,%d0
    seq     %d6
    btst    #3,%d0
    seq     %d7
    moveq   #0,%d2
    movea.l %a0,%a1
    moveq   #7,%d3
1:  move.b  (%a1),%d0
    eor.b   %d4,%d0
    move.b  40(%a1),%d1
    eor.b   %d5,%d1
    and.b   %d1,%d0
    move.b  80(%a1),%d1
    eor.b   %d6,%d1
    and.b   %d1,%d0
    move.b  120(%a1),%d1
    eor.b   %d7,%d1
    and.b   %d1,%d0
    or.b    %d0,%d2
    lea     160(%a1),%a1
    dbf     %d3,1b
    movem.l (%sp)+,%d3-%d7
    tst.b   %d2
    rts

    .balign 2
ninguno: .long  0xFFFFFFFF              | un objeto que no es igual a ninguno (id 255, ord 255)
    .word   0, 0
    .byte   0xFF, 0xFF, 0, 0
