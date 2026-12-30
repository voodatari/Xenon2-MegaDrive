| SPDX-License-Identifier: GPL-3.0-or-later
| Lista de sprites de una escena (escena.c): del objeto que dibuja el juego a su sprite, de una vez.
| El bucle de dibujo del juego ($3606-$362E: sus cinco listas de objetos) se hace aquí (eng_dibujo_c): casi todos se
| dibujan con $128E ($E12 salta ahí) o con nada ($3130, $E48), y su sprite se hace según se recorren, sin llamar a la
| rutina ni apuntarlos para volver a leerlos. Los demás llaman a la suya, que los apunta con bob_registrar (enganches.s);
| esos, y lo que se dibuja fuera del bucle, los pasa a sprites lista_procesar. Si al llegar al bucle no se puede empezar
| la lista (lista_empezar: la anterior aún no está en pantalla, sin zona o sin nivel), o con --exacto, se apunta todo y
| la hace lista_procesar al preparar la escena.
| Van en el orden del juego, el de debajo primero. En la tabla del VDP el primero de la cadena es el de encima: cada
| sprite enlaza con el anterior, y el segundo de la tabla (los dos que tapan el marcador), con el último. Si hay más de
| los que caben, la tabla da la vuelta y quedan los de encima.
| Cada objeto deja un registro (Bob) para el paso siguiente: con él se busca su pareja (mismo objeto y ord, cuántos del
| mismo objeto van seguidos debajo; hasta 8 por delante del cursor, el orden casi no cambia, y en cada una
| de las cinco listas el cursor va a donde empezó en el paso anterior) para la interpolación. Los que
| siguen con el mismo gráfico dentro de la pantalla heredan de su pareja hueco, atributos y tamaño (camino corto, en el
| bucle). Los demás (bob_hacer) leen la cabecera del gráfico y buscan sus patrones por la clave; lo que no es un gráfico
| de una banda (hasta 32 líneas) con los patrones ya en la VRAM va al C: bloques de tiles (bloque_preparar), gráficos más
| altos (bob_preparar) y patrones que hay que subir (bob_hueco_lento). Un gráfico igual y en el mismo sitio que el de
| debajo no se pone (el jefe del nivel 3 repite piezas, y en la consola cada copia gasta sprites de la línea).
| Los desplazamientos son los de Escena, Lista, Huecos y Spr en escena.c (allí se comprueban con _Static_assert).

    .include "juego.inc"

    | Registro (Bob): objeto del juego, gráfico | tipo << 24, x, y, hueco ($FFFF = no es un sprite de una banda que se
    | vea), tamaño << 8 y atributos de su sprite, ord
    .set    B_OBJ, 0
    .set    B_GFX, 2
    .set    B_X, 6
    .set    B_Y, 8
    .set    B_HUECO, 10
    .set    B_TAM, 12
    .set    B_ATTR, 14
    .set    B_ORD, 16
    .set    BOB, 18
    | Estado de la lista (L)
    .set    L_CURSOR, 0                 | siguiente objeto de la escena anterior que se mira
    .set    L_SPR, 4                    | sitio del siguiente sprite
    .set    L_SITIO, 8                  | sitio del siguiente objeto
    .set    L_FIN, 12                   | detrás del último objeto de la escena anterior (hay uno con objeto 0 y ord $FF)
    .set    L_ULTIMO, 16                | número del último sprite puesto
    .set    L_LLENA, 18                 | se ha usado el último sitio de la tabla
    .set    L_ACTIVA, 19
    .set    L_NAVE, 20                  | x, y de la nave
    .set    L_NAVED, 24                 | su dy, dx (0 = no se sabe)
    .set    L_D0, 26                    | lo que se mueve la primera pieza del objeto que se empareja (dx, dy)
    .set    D0_NADA, -32768             | (en su dx: no se sabe)
    | tablas de los huecos, desde a6 = H.paso
    .set    HUECOS, 115
    .set    UNIDADES_MAX, 216
    .set    H_BASE, 6*HUECOS
    .set    H_CLAVE, 0-H_BASE
    .set    H_CELDA, 4*HUECOS-H_BASE
    .set    H_U0, 7*HUECOS-H_BASE
    .set    H_NU, 8*HUECOS-H_BASE
    .set    H_INDICE, 9*HUECOS-H_BASE
    .set    H_UNIDAD, H_INDICE+256
    .set    H_DUENO, H_UNIDAD+UNIDADES_MAX
    | anotación de un gráfico de una banda (gen/catalogo.py), en el sitio de sus píxeles originales
    .set    MAGIA, 0x4AFC
    .set    G_MAGIA, 8
    .set    G_HASH, 10                  | dispersión de su clave (la del destello, con el bit 6 cambiado)
    .set    G_TAM, 12                   | tamaño del sprite << 8
    .set    G_CAT, 14                   | 4 * sitio en el catálogo del nivel
    .set    G_PAL, 16                   | palabras de sus patrones
    | Nivel y Zona
    .set    N_CLAVES, 32
    .set    N_DATOS, 36
    .set    N_DESTELLO, 50
    .set    Z_COLA, 1480
    .set    COLA_MAX, 48
    .set    SPR_MAX, 80
    .set    SPR, 12
    .set    LINEA_FIN, 192
    .set    MAXD, 48                    | un objeto que salta más que esto entre dos pasos no se interpola (como en PC)
    .set    SALTO_OTRO, 12
    .set    B_CLAVE, 17                 | byte bajo de la rutina del objeto: otra = su hueco lo usa ya otro objeto

    .section .text
| Registros mientras se hace la lista: a3 = cursor, a4 = sitio del sprite, a5 = sitio del objeto, a6 = H.paso,
| d6 = último sprite puesto, d7.b = paso.
lista_cargar:
    movem.l L,%a3-%a5
    lea     H+H_BASE,%a6
    move.w  L+L_ULTIMO,%d6
    move.b  paso,%d7
    rts
lista_guardar:
    movem.l %a3-%a5,L
    move.w  %d6,L+L_ULTIMO
    move.l  %a5,bob_libre
    rts

| void lista_procesar(void): los objetos apuntados desde L.sitio hasta bob_libre. Los registros se quedan sin los
| repetidos (bob_libre baja). Si la lista de objetos dio la vuelta, desde el principio.
    .globl  lista_procesar
lista_procesar:
    movem.l %d2-%d7/%a2-%a6,-(%sp)
    bsr.s   lista_cargar
    bsr.s   lista_apuntados
    bsr.s   lista_guardar
    movem.l (%sp)+,%d2-%d7/%a2-%a6
    rts
lista_apuntados:
    move.l  bob_libre,-(%sp)
    movea.l %a5,%a0
    cmpa.l  (%sp),%a0
    beq.s   3f
    bcs.s   1f
    movea.l construyendo,%a0
    movea.l (%a0),%a0                   | E_BOBS
    movea.l %a0,%a5
    bra.s   2f
1:  move.w  (%a0)+,%d3
    move.l  (%a0)+,%d0
    move.w  (%a0)+,%d1
    move.w  (%a0)+,%d2
    addq.l  #8,%a0
    move.l  %a0,-(%sp)
    bsr     bob_hacer
    movea.l (%sp)+,%a0
2:  cmpa.l  (%sp),%a0
    bcs.s   1b
3:  addq.l  #4,%sp
    rts

.ifndef EXACTO
| Bucle de dibujo del juego ($3606 movea.l $A88.w,a0; sigue en $362E). Con la pila de la escena (el C de los patrones
| gasta mucha); las rutinas del juego, con la suya. a0 = registro del objeto: +0 activo, +6 rutina de dibujo, +$12 el
| siguiente, +$16 gráfico, +$20 x, +$24 y. a2 = bob_fin.
    .globl  eng_dibujo_c
eng_dibujo_c:
    movea.l pila_escena_fin,%a0
    move.l  %a0,%d0
    beq.s   dib_no
    move.l  %sp,-(%a0)
    movea.l %a0,%sp
    jsr     lista_empezar
    tst.b   L+L_ACTIVA
    bne.s   1f
    movea.l (%sp),%sp
dib_no:
    movea.l SOMBRA+0xA88,%a0
    rts
1:  bsr     lista_cargar
    movea.l bob_fin,%a2
    moveq   #0,%d4
    bsr.s   dib_inicio
    movea.l SOMBRA+0xA88,%a0
    bsr     dib_lista
    moveq   #2,%d4
    bsr.s   dib_inicio
    movea.l SOMBRA+0xAEA,%a0
    bsr     dib_lista
    moveq   #4,%d4
    bsr.s   dib_inicio
    movea.l SOMBRA+0xB4C,%a0
    bsr     dib_lista
    moveq   #6,%d4
    bsr.s   dib_inicio
    movea.l SOMBRA+0xBAE,%a0
    bsr     dib_lista
    moveq   #8,%d4
    bsr.s   dib_inicio
    movea.l SOMBRA+0xC10,%a0
    bsr     dib_lista
    bsr     lista_guardar
    clr.l   objeto_actual
    movea.l (%sp),%sp
    addq.l  #4,%sp                      | sin la vuelta a $360A
.ifdef DEPURAR                          | las cinco listas: movea.l + bsr (la primera movea.l la cobra el gancho), tst, beq y rts
    move.w  #324,0xA1FF08
.endif
    jmp     0x362E

| Empieza la lista d4 / 2: apunta dónde (bytes desde el primer objeto; en el registro que va delante de él, desde B_X) y
| pone el cursor donde empezó en la escena anterior, si se apuntó (si han desaparecido muchos objetos de una lista, el
| cursor no llega a los de detrás: que no pase de esa lista).
dib_inicio:
    movea.l construyendo,%a1
    movea.l (%a1),%a0                   | E_BOBS
    move.l  %a5,%d0
    sub.l   %a0,%d0
    move.w  %d0,B_X-BOB(%a0,%d4.w)
    movea.l 4(%a1),%a1                  | E_OTRA
    movea.l (%a1),%a0
    cmpa.l  L+L_FIN,%a0                 | (sin escena anterior, L.fin está en la ROM)
    bcc.s   1f
    move.w  B_X-BOB(%a0,%d4.w),%d0
    bmi.s   1f
    lea     0(%a0,%d0.w),%a3
1:  rts

dib_lista:
    tst.w   (%a0)
    beq     dib_fin
dib_objeto:
    move.w  8(%a0),%d3                  | (la rutina: todas están por debajo de $60000)
    cmpi.w  #0xE12,%d3
    beq.s   dib_e12
    cmpi.w  #0x128E,%d3
    beq.s   dib_128e
    cmpi.w  #0x3130,%d3
    beq.s   dib_3130
    cmpi.w  #0xE48,%d3
    bne     dib_otro
dib_e48:
.ifdef DEPURAR                          | (el banco cobra al juego lo que costaba cada vuelta del original)
cobro_dib1: move.w #122,0xA1FF08
.endif
dib_sigue:
    movea.l 0x12(%a0),%a0
    tst.w   (%a0)
    bne.s   dib_objeto
    rts
dib_3130:
.ifdef DEPURAR
cobro_dib2: move.w #110,0xA1FF08
dib_sig2:
.endif
    movea.l 0x12(%a0),%a0
    tst.w   (%a0)
    bne.s   dib_objeto
    rts
dib_128e:
.ifdef DEPURAR
cobro_dib3: move.w #152,0xA1FF08
    bra.s   dib_grafico
.endif
dib_e12:
.ifdef DEPURAR
cobro_dib4: move.w #164,0xA1FF08
.endif
dib_grafico:
    cmpa.l  %a2,%a5
    bcc     dib_llena
dib_cabe:
    move.l  0x16(%a0),%d0
    move.w  0x20(%a0),%d1
    move.w  0x24(%a0),%d2
    move.w  %a0,%d3
    cmp.w   (%a3)+,%d3                  | ¿el del cursor (con ord 0: el primero que hay de ese objeto)?
    bne     dib_otro_objeto
    cmp.l   (%a3)+,%d0                  | ¿con el mismo gráfico?
    bne     dib_cambia
    move.w  (%a3)+,%d4
    sub.w   %d1,%d4                     | dx, dy = lo que se ha movido (la pareja menos este)
    move.w  (%a3)+,%d5
    sub.w   %d2,%d5
    cmp.w   B_Y-BOB(%a5),%d2
    beq     dib_igual                   | ¿repetido del de debajo?
2:  move.w  %d4,%d3
    addi.w  #MAXD,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     dib_lento10
    move.w  %d5,%d3
    addi.w  #MAXD,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     dib_lento10
    movea.l %d0,%a1                     | cabecera del gráfico: +0 anclaje x, +2 anclaje y, +4 ancho, +6 alto - 1
    move.w  %a0,(%a5)+
    move.l  %d0,(%a5)+
    move.w  %d1,(%a5)+
    move.w  %d2,(%a5)+
    sub.w   (%a1)+,%d1
    sub.w   (%a1),%d2
    cmpi.w  #LINEA_FIN,%d2              | con su esquina dentro de la pantalla se ve seguro
    bcc     dib_fuera
    cmpi.w  #320,%d1
    bcc     dib_lento10b
    move.w  (%a3)+,%d3
    bmi     dib_lento12b
    | su hueco se usó en el paso anterior (nadie lo ha podido coger desde entonces) o ya en este
    move.b  0(%a6,%d3.w),%d0
    cmp.b   %d7,%d0
    bne.s   dib_marcar
3:  move.w  %d3,(%a5)+
    add.w   %d5,%d5                     | (Spr: dy por 2, y, tamaño y enlace, atributos, dx por 2, x)
    move.w  %d5,(%a4)+
    addi.w  #128,%d2
    move.w  %d2,(%a4)+
    move.w  (%a3)+,%d0
    move.w  %d0,(%a5)+
    move.b  %d6,%d0
    move.w  %d0,(%a4)+
    move.w  (%a3)+,%d0
    move.w  %d0,(%a5)+
    move.w  %d0,(%a4)+
    add.w   %d4,%d4
    move.w  %d4,(%a4)+
    addi.w  #128,%d1
    move.w  %d1,(%a4)+
    moveq   #0,%d0
    move.b  5(%a0),%d0
    move.w  %d0,(%a5)+                  | ord 0 y la clave
    addq.l  #2,%a3
    addq.w  #1,%d6
    cmpi.w  #SPR_MAX-1,%d6
    bcc.s   4f
    movea.l 0x12(%a0),%a0
    tst.w   (%a0)
    bne     dib_objeto
dib_fin:
    rts
dib_ultimo:
4:  bne.s   5f                          | el último sitio: la tabla sigue por el primero
    st      L+L_LLENA
    lea     -(SPR_MAX-2)*SPR(%a4),%a4
    bra     dib_sigue
5:  moveq   #2,%d6
    bra     dib_sigue
dib_marcar:
    addq.b  #1,%d0
    cmp.b   %d7,%d0
    bne     dib_lento12b                | (no es de la preparación anterior)
    bsr     hueco_marcar
    bra.s   3b
dib_igual:
    cmp.w   B_X-BOB(%a5),%d1
    bne     2b
    cmp.l   B_GFX-BOB(%a5),%d0
    bne     2b
    addq.l  #8,%a3                      | repetido: no se pone
    bra     dib_sigue
    | mismo gráfico, con la esquina por encima o por debajo de la pantalla: ¿fuera también con la interpolación?
dib_fuera:
    tst.w   %d2
    bmi.s   1f
    add.w   %d5,%d2                     | y, y + dy >= LINEA_FIN
    cmpi.w  #LINEA_FIN,%d2
    bge.s   3f
    bra     dib_lento10b
1:  tst.w   %d5                         | y + max(0, dy) + alto <= 0
    ble.s   2f
    add.w   %d5,%d2
2:  add.w   4(%a1),%d2
    bpl     dib_lento10b
3:  moveq   #-1,%d0
    move.l  %d0,(%a5)+                  | sin hueco
    moveq   #0,%d0
    move.b  5(%a0),%d0
    move.l  %d0,(%a5)+                  | atributos, ord 0 y la clave
    addq.l  #8,%a3
    bra     dib_sigue
dib_llena:                              | (no caben más objetos: se pierden los primeros para el paso siguiente)
    movea.l construyendo,%a1
    movea.l (%a1),%a5                   | E_BOBS
    addq.w  #1,dbg_bobs_perdidos
    bra     dib_cabe
    | no es el del cursor: si es un repetido, no está en la anterior y el cursor se queda donde estaba
dib_otro_objeto:
    cmp.w   B_Y-BOB(%a5),%d2
    bne.s   dib_lento2
    cmp.w   B_X-BOB(%a5),%d1
    bne.s   dib_lento2
    cmp.l   B_GFX-BOB(%a5),%d0
    bne.s   dib_lento2
    subq.l  #2,%a3
    bra     dib_sigue
    | el camino general; antes, el cursor y el sitio del objeto como estaban
dib_lento12b: subq.l #2,%a3
dib_lento10b: lea   -10(%a5),%a5
dib_lento10: subq.l #4,%a3
    subq.l  #4,%a3
dib_lento2: subq.l  #2,%a3
    move.l  0x16(%a0),%d0
    move.w  0x20(%a0),%d1
    move.w  0x24(%a0),%d2
    move.w  %a0,%d3
    andi.l  #0xFFFFFF,%d0
    btst    #0,%d0
    bne     dib_sigue                   | dirección impar: nada (el $107E del juego tampoco lo dibuja)
    move.l  %a0,-(%sp)
    bsr     bob_hacer
dib_vuelve:
    movea.l (%sp)+,%a0
    movea.l bob_fin,%a2
    bra     dib_sigue
    | la pareja es la del cursor, con otro gráfico (a3 = su x): como bob_pareja
dib_cambia:
    btst    #0,%d0
    bne     dib_lento6
    movea.l %d0,%a1
    andi.l  #0xFFFFFF,%d0
    cmpi.w  #MAGIA,G_MAGIA(%a1)
    bne     dib_cambia_lento
    | con anotación: todo aquí, si está dentro de la pantalla y sus patrones ya están en la VRAM
    btst    #2,B_GFX-B_X(%a3)           | (era un bloque de tiles)
    bne     dib_lento6
    cmp.w   B_Y-BOB(%a5),%d2            | ¿repetido del de debajo?
    bne.s   3f
    cmp.w   B_X-BOB(%a5),%d1
    bne.s   3f
    cmp.l   B_GFX-BOB(%a5),%d0
    beq     dib_lento6
3:  move.w  %d3,(%a5)+
    move.l  %d0,(%a5)+
    move.w  %d1,(%a5)+
    move.w  %d2,(%a5)+
    move.w  (%a3)+,%d4
    sub.w   %d1,%d4
    move.w  (%a3)+,%d5
    sub.w   %d2,%d5
    addq.l  #8,%a3
    moveq   #SALTO_OTRO,%d3             | un salto corto (lo normal) no necesita mirar nada más
    add.w   %d4,%d3
    cmpi.w  #2*SALTO_OTRO,%d3
    bhi     dib_c_grande
    moveq   #SALTO_OTRO,%d3
    add.w   %d5,%d3
    cmpi.w  #2*SALTO_OTRO,%d3
    bhi     dib_c_grande
dib_c_visto:
    sub.w   (%a1)+,%d1
    sub.w   (%a1)+,%d2
    cmpi.w  #LINEA_FIN,%d2
    bcc     dib_c_borde
    cmpi.w  #320,%d1
    bcc     dib_c_borde
    swap    %d1                         | d1 = x : y
    move.w  %d2,%d1
    move.w  G_HASH-4(%a1),%d2
    lea     0(%a6,%d2.w),%a1
    moveq   #0,%d3
    move.b  H_INDICE(%a1),%d3           | hueco + 1
    beq.s   2f
    move.w  %d3,%d2
    add.w   %d2,%d2
    add.w   %d2,%d2
    lea     0(%a6,%d2.w),%a1
    cmp.l   H_CLAVE-4(%a1),%d0
    bne.s   2f
1:  subq.w  #1,%d3
    lea     0(%a6,%d3.w),%a1
    cmp.b   (%a1),%d7
    bne     dib_c_marcar
dib_c_poner:
    move.w  %d3,(%a5)+
    adda.w  %d3,%a1
    move.w  H_CELDA(%a1),%d2
    movea.l %d0,%a1
    move.w  G_TAM(%a1),%d0
    add.w   %d5,%d5
    move.w  %d5,(%a4)+
    addi.w  #128,%d1
    move.w  %d1,(%a4)+
    move.w  %d0,(%a5)+
    move.b  %d6,%d0
    move.w  %d0,(%a4)+
    move.w  %d2,(%a5)+
    move.w  %d2,(%a4)+
    moveq   #0,%d0
    move.b  5(%a0),%d0
    move.w  %d0,(%a5)+                  | ord 0 y la clave
    add.w   %d4,%d4
    move.w  %d4,(%a4)+
    swap    %d1
    addi.w  #128,%d1
    move.w  %d1,(%a4)+
    addq.w  #1,%d6
    cmpi.w  #SPR_MAX-1,%d6
    bcc     dib_ultimo
    movea.l 0x12(%a0),%a0
    tst.w   (%a0)
    bne     dib_objeto
    rts
2:  movea.l %d0,%a1                     | la otra posición
    move.w  G_HASH(%a1),%d2
    eori.w  #128,%d2
    lea     0(%a6,%d2.w),%a1
    moveq   #0,%d3
    move.b  H_INDICE(%a1),%d3
    beq.s   dib_c_sube
    move.w  %d3,%d2
    add.w   %d2,%d2
    add.w   %d2,%d2
    lea     0(%a6,%d2.w),%a1
    cmp.l   H_CLAVE-4(%a1),%d0
    beq.s   1b
dib_c_sube:
    move.l  %a0,-(%sp)
    pea     dib_vuelve(%pc)
    clr.b   B_ORD-B_HUECO(%a5)
    move.b  5(%a0),B_CLAVE-B_HUECO(%a5)
    move.w  #-1,(%a5)
    movea.l %d0,%a1
    move.w  G_HASH(%a1),%d2
    move.w  G_TAM(%a1),%d3
    bra     bob_sube_nota
dib_c_marcar:
    move.l  %d0,-(%sp)
    bsr     hueco_marcar
    move.l  (%sp)+,%d0
    lea     0(%a6,%d3.w),%a1
    bra     dib_c_poner
dib_c_borde:
    move.w  B_X-B_HUECO(%a5),%d1
    move.w  B_Y-B_HUECO(%a5),%d2
    move.l  %a0,-(%sp)
    pea     dib_vuelve(%pc)
    move.w  #-1,(%a5)
    clr.b   B_ORD-B_HUECO(%a5)
    move.b  5(%a0),B_CLAVE-B_HUECO(%a5)
    bra     bob_sprite
dib_c_quieta:
    move.l  %a0,-(%sp)
    pea     dib_vuelve(%pc)
    move.w  #-1,(%a5)
    clr.b   B_ORD-B_HUECO(%a5)
    move.b  5(%a0),B_CLAVE-B_HUECO(%a5)
    bra     bob_quieta
    | salto largo: ¿otro objeto que usa ya el hueco (otra rutina)?, ¿se ha dado la vuelta (cambian a la vez el gráfico
    | y el anclaje y la esquina casi no se mueve: se mueve como ella)?
dib_c_grande:
    move.b  5(%a0),%d3
    cmp.b   -1(%a3),%d3                 | (la clave del anterior)
    bne     dib_c_quieta
    moveq   #15,%d3
    add.w   %d4,%d3
    cmpi.w  #30,%d3
    bls.s   1f
    movea.l -16(%a3),%a1                | (el gráfico del anterior)
    move.w  (%a1),%d3                   | anclaje x del anterior - el de ahora
    movea.l %d0,%a1
    sub.w   (%a1),%d3
    neg.w   %d3
    add.w   %d4,%d3                     | lo que se mueve la esquina
    addq.w  #8,%d3
    cmpi.w  #16,%d3
    bhi.s   1f
    subq.w  #8,%d3
    move.w  %d3,%d4
1:  moveq   #MAXD,%d3
    add.w   %d4,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     dib_c_quieta
    moveq   #MAXD,%d3
    add.w   %d5,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     dib_c_quieta
    bra     dib_c_visto
dib_cambia_lento:
    btst    #2,B_GFX-B_X(%a3)           | (era un bloque de tiles)
    bne     dib_lento6
    move.b  5(%a0),%d4
    cmp.b   B_CLAVE-B_X(%a3),%d4
    bne     dib_lento6                  | (el camino general)
    cmp.w   B_Y-BOB(%a5),%d2
    beq.s   dib_lento6
    move.l  %a0,-(%sp)
    pea     dib_vuelve(%pc)
    move.w  %d3,(%a5)+
    move.l  %d0,(%a5)+
    move.w  %d1,(%a5)+
    move.w  %d2,(%a5)+
    move.w  #-1,(%a5)
    clr.b   B_ORD-B_HUECO(%a5)
    move.b  5(%a0),B_CLAVE-B_HUECO(%a5)
    move.w  (%a3)+,%d4
    sub.w   %d1,%d4
    move.w  (%a3)+,%d5
    sub.w   %d2,%d5
    addq.l  #8,%a3
    move.w  %d4,%d3
    addi.w  #MAXD,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     bob_quieta
    move.w  %d5,%d3
    addi.w  #MAXD,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     bob_quieta
    bra     bob_sprite
dib_lento6:
    subq.l  #4,%a3
    bra     dib_lento2
    | otra rutina: se llama con la pila del juego, y lo que apunte se hace aquí
dib_otro:
    movea.l 6(%a0),%a1
    cmpi.l  #0x4A680054,(%a1)           | jefe del nivel 4 ($55C34): tst.w $54(a0); beq.s rts; jmp $E12; rts
    bne.s   1f
    cmpi.l  #0x67044EF8,4(%a1)
    bne.s   1f
    cmpi.l  #0x0E124E75,8(%a1)
    bne.s   1f
    tst.w   0x54(%a0)
    beq.s   dib_jefe_no
.ifdef DEPURAR
cobro_dib6: move.w #194,0xA1FF08
dib_jefe_si:
.endif
    bra     dib_grafico
dib_jefe_no:
.ifdef DEPURAR
cobro_dib7: move.w #132,0xA1FF08
dib_jefe_no2:
.endif
    bra     dib_sigue
1:
.ifdef DEPURAR
cobro_dib5: move.w #94,0xA1FF08
dib_otro2:
.endif
    move.l  %a0,-(%sp)
    move.l  %a0,objeto_actual
    bsr     lista_guardar
    movea.l 6(%a0),%a1
    movea.l pila_escena_fin,%a2
    movea.l -4(%a2),%sp
    jsr     (%a1)
    movea.l pila_escena_fin,%a2         | (de una vez: con sp en la cima, una interrupción pisaría lo guardado)
    lea     -12(%a2),%sp                | la del juego, la vuelta de dib_lista y a0
    bsr     lista_cargar
    bsr     lista_apuntados
    bra     dib_vuelve
.endif

| El camino general: objeto d3 con el gráfico d0 (tipo << 24) en d1, d2. Lo apunta en a5, lo busca en la escena
| anterior y hace su sprite. Cambia d0-d5 y a0-a2.
bob_fuera:
    addq.l  #8,%a5
bob_nada:
    rts
bob_hacer:
    cmp.w   B_Y-BOB(%a5),%d2            | repetido del de debajo: no se pone
    bne.s   1f
    cmp.w   B_X-BOB(%a5),%d1
    bne.s   1f
    cmp.l   B_GFX-BOB(%a5),%d0
    beq.s   bob_nada
1:  moveq   #0,%d5                      | ord
    cmp.w   B_OBJ-BOB(%a5),%d3
    bne.s   6f
    move.b  B_ORD-BOB(%a5),%d5
    addq.b  #1,%d5
    bra.s   2f
6:  move.w  #D0_NADA,L+L_D0
2:  movea.l %a3,%a2                     | la pareja: el del cursor o uno de los 15 de detrás (los que mueren de
    lea     16*BOB(%a3),%a1             | golpe dejan el cursor atrás)
    cmpa.l  L+L_FIN,%a1
    bhi     5f
    .rept   16                          | (sin salirse de la lista: desenrollado)
    cmp.w   (%a2),%d3
    bne.s   4f
    cmp.b   B_ORD(%a2),%d5
    beq     bob_pareja
4:  lea     BOB(%a2),%a2
    .endr
    bra.s   bob_sola
5:  movea.l L+L_FIN,%a1
3:  cmpa.l  %a1,%a2
    bcc.s   bob_sola
    cmp.w   (%a2),%d3
    bne.s   4f
    cmp.b   B_ORD(%a2),%d5
    beq     bob_pareja
4:  lea     BOB(%a2),%a2
    bra.s   3b
bob_sola:
    move.w  %d3,(%a5)+
    move.l  %d0,(%a5)+
    move.w  %d1,(%a5)+
    move.w  %d2,(%a5)+
    move.w  #-1,(%a5)
    move.b  %d5,B_ORD-B_HUECO(%a5)
    clr.b   B_CLAVE-B_HUECO(%a5)        | la clave (la rutina del objeto); un trozo de rayo (impar) no tiene
    btst    #0,%d3
    bne.s   4f
    moveq   #-1,%d4
    move.w  %d3,%d4
    movea.l %d4,%a0
    move.b  5(%a0),B_CLAVE-B_HUECO(%a5)
4:
    tst.b   B_ORD-B_HUECO(%a5)          | otra pieza del mismo objeto, sin pareja: como la primera
    beq.s   bob_quieta
    cmpi.w  #D0_NADA,L+L_D0
    bne     bob_como_primera
bob_quieta:                             | sin interpolar...
    moveq   #0,%d4
    moveq   #0,%d5
    | ... pero si está junto a la nave (x - 48..+48, y - 64..+32: lo que acaba de disparar), se mueve con ella
    tst.w   L+L_NAVED
    beq     bob_sprite
    move.w  %d1,%d3
    sub.w   L+L_NAVE,%d3
    addi.w  #48,%d3
    cmpi.w  #96,%d3
    bhi     bob_sprite
    move.w  %d2,%d3
    sub.w   L+L_NAVE+2,%d3
    addi.w  #64,%d3
    cmpi.w  #96,%d3
    bhi     bob_sprite
    move.b  L+L_NAVED,%d5
    ext.w   %d5
    move.b  L+L_NAVED+1,%d4
    ext.w   %d4
    bra     bob_sprite
bob_pareja:                             | a2 = pareja, d5.b = ord
    movea.l %a3,%a1
    lea     BOB(%a2),%a3                | el cursor pasa detrás
    move.w  %d3,(%a5)+
    move.l  %d0,(%a5)+
    move.w  %d1,(%a5)+
    move.w  %d2,(%a5)+
    move.w  #-1,(%a5)
    move.b  %d5,B_ORD-B_HUECO(%a5)
    clr.b   B_CLAVE-B_HUECO(%a5)        | la clave (la rutina del objeto); un trozo de rayo (impar) no tiene
    btst    #0,%d3
    bne.s   4f
    moveq   #-1,%d4
    move.w  %d3,%d4
    movea.l %d4,%a0
    move.b  5(%a0),B_CLAVE-B_HUECO(%a5)
4:
    move.w  B_X(%a2),%d4                | dx, dy = lo que se ha movido (la pareja menos este)
    move.w  B_Y(%a2),%d5
    sub.w   %d2,%d5
    move.w  B_GFX(%a2),%d3
    swap    %d0
    eor.w   %d0,%d3
    btst    #10,%d3
    bne     7f                          | un bloque de tiles y un gráfico: no
    btst    #10,%d0
    bne     6f
    swap    %d0
    sub.w   %d1,%d4
5:  moveq   #SALTO_OTRO,%d3
    add.w   %d4,%d3
    cmpi.w  #2*SALTO_OTRO,%d3
    bhi     bob_grande
    moveq   #SALTO_OTRO,%d3
    add.w   %d5,%d3
    cmpi.w  #2*SALTO_OTRO,%d3
    bhi     bob_grande
bob_visto:
    tst.b   B_ORD-B_HUECO(%a5)
    bne.s   9f
    move.w  %d4,L+L_D0                  | la primera pieza: lo que se mueve, para las demás
    move.w  %d5,L+L_D0+2
    bra     bob_sprite
9:  cmpi.w  #D0_NADA,L+L_D0                   | las demás: con su pareja si se mueven casi como la primera
    beq     bob_sprite
    move.w  %d4,%d3
    sub.w   L+L_D0,%d3
    addq.w  #8,%d3
    cmpi.w  #16,%d3
    bhi.s   1f
    move.w  %d5,%d3
    sub.w   L+L_D0+2,%d3
    addq.w  #8,%d3
    cmpi.w  #16,%d3
    bls     bob_sprite
1:  cmp.l   B_GFX(%a2),%d0              | otro gráfico: como la primera (como en PC)
    bne.s   bob_como_primera
    | el mismo gráfico: si hay otra pieza igual donde dice la primera, se han cruzado (piezas que entran y salen);
    | si no, se mueve de verdad por su cuenta (las que se alargan desde una pared)
    movem.w %d4-%d5,-(%sp)
    move.w  %d1,%d4
    add.w   L+L_D0,%d4                  | donde estaría
    move.w  %d2,%d5
    add.w   L+L_D0+2,%d5
    movea.l %a1,%a0
    lea     16*BOB(%a1),%a1
    cmpa.l  L+L_FIN,%a1
    bls.s   2f
    movea.l L+L_FIN,%a1
2:  cmpa.l  %a1,%a0
    bcc.s   4f
    cmp.l   B_GFX(%a0),%d0
    bne.s   3f
    move.w  B_X(%a0),%d3
    sub.w   %d4,%d3
    addq.w  #8,%d3
    cmpi.w  #16,%d3
    bhi.s   3f
    move.w  B_Y(%a0),%d3
    sub.w   %d5,%d3
    addq.w  #8,%d3
    cmpi.w  #16,%d3
    bhi.s   3f
    move.w  (%a0),%d3
    cmp.w   B_OBJ-B_HUECO(%a5),%d3
    bne.s   3f
    addq.l  #4,%sp
    bra.s   bob_como_primera
3:  lea     BOB(%a0),%a0
    bra.s   2b
4:  movem.w (%sp)+,%d4-%d5
    bra     bob_sprite
bob_como_primera:
    move.w  L+L_D0,%d4
    move.w  L+L_D0+2,%d5
    bra     bob_sprite
bob_grande:                             | como dib_c_grande
    move.b  B_CLAVE(%a2),%d3
    cmp.b   B_CLAVE-B_HUECO(%a5),%d3
    bne     8f
    btst    #26,%d0                     | (bloque de tiles: no tiene anclaje)
    bne.s   1f
    cmp.l   B_GFX(%a2),%d0
    beq.s   1f
    moveq   #15,%d3
    add.w   %d4,%d3
    cmpi.w  #30,%d3
    bls.s   1f
    movea.l B_GFX(%a2),%a0
    move.w  (%a0),%d3
    movea.l %d0,%a0
    sub.w   (%a0),%d3
    neg.w   %d3
    add.w   %d4,%d3
    addq.w  #8,%d3
    cmpi.w  #16,%d3
    bhi.s   1f
    subq.w  #8,%d3
    move.w  %d3,%d4
1:  moveq   #MAXD,%d3
    add.w   %d4,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     8f
    moveq   #MAXD,%d3
    add.w   %d5,%d3
    cmpi.w  #2*MAXD,%d3
    bhi     8f
    bra     bob_visto
6:  swap    %d0
    andi.w  #-16,%d4                    | bloque: x lleva las columnas en los 4 bits bajos
    move.w  %d1,%d3
    andi.w  #-16,%d3
    sub.w   %d3,%d4
    bra     5b
7:  swap    %d0
8:  movea.l %a1,%a3                     | un registro que se ha vuelto a usar: el cursor, donde estaba
    tst.b   B_ORD-B_HUECO(%a5)
    beq     bob_quieta
    cmpi.w  #D0_NADA,L+L_D0
    bne     bob_como_primera
    bra     bob_quieta

    | el sprite, desde la cabecera del gráfico (a5 = B_HUECO del registro, d4 = dx, d5 = dy)
bob_sprite:
    cmpi.l  #0x1000000,%d0
    bcc     bob_tipo
    movea.l %d0,%a0
    movea.l %d0,%a1                     | clave de los patrones: el gráfico | modo << 27 (banda 0)
bob_medidas:                            | cabecera: +0 anclaje x, +2 anclaje y, +4 ancho, +6 alto - 1
    sub.w   (%a0)+,%d1
    sub.w   (%a0)+,%d2
    move.w  (%a0)+,%d3
    subq.w  #1,%d3                      | ancho - 1
    cmpi.w  #31,%d3
    bhi     bob_fuera                   | (no es un gráfico válido)
    move.w  (%a0),%d0                   | alto - 1
    cmpi.w  #31,%d0
    bhi     bob_alto                    | más de una banda
    cmpi.w  #LINEA_FIN,%d2              | con su esquina dentro de la pantalla se ve seguro
    bcc     bob_borde
    cmpi.w  #320,%d1
    bcc     bob_borde
    | tamaño del sprite: (celdas de ancho - 1) << 2 | (celdas de alto - 1)
bob_se_ve:
    cmpi.w  #MAGIA,G_MAGIA-6(%a0)
    bne.s   5f
    swap    %d1                         | con anotación
    move.w  %d2,%d1
    addq.l  #G_HASH-6,%a0
    movem.w (%a0)+,%d2-%d3
    move.l  %a1,%d0
    btst    #27,%d0
    beq.s   bob_busca
    eori.w  #0x40,%d2
    bra.s   bob_busca
5:  lsr.w   #3,%d3
    add.w   %d3,%d3
    add.w   %d3,%d3
    lsr.w   #3,%d0
    or.w    %d0,%d3
    lsl.w   #8,%d3
    swap    %d1                         | d1 = x : y (deja libre d2)
    move.w  %d2,%d1
    move.l  %a1,%d0
    | dispersión de la clave (clave_dispersion): (a >> 1) ^ (a >> 8) ^ b ^ (b >> 5), a/b = mitad baja/alta
    move.w  %d0,%d2
    lsr.w   #1,%d2
    move.w  %d0,%d7
    lsr.w   #8,%d7
    eor.w   %d7,%d2
    swap    %d0
    eor.w   %d0,%d2
    lsr.w   #5,%d0
    eor.w   %d0,%d2
    andi.w  #0xFF,%d2
    | d2 = dispersión, a1 = clave, d3 = tamaño << 8, d1 = x : y
bob_busca:
    lea     H_INDICE(%a6),%a0
    lea     H_CLAVE(%a6),%a2
    moveq   #0,%d7
    move.b  0(%a0,%d2.w),%d7
    beq.s   6f
    subq.w  #1,%d7                      | hueco j
    move.w  %d7,%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    cmpa.l  0(%a2,%d0.w),%a1            | H.clave[j]
    beq.s   7f
6:  eori.w  #128,%d2                    | la otra posición
    moveq   #0,%d7
    move.b  0(%a0,%d2.w),%d7
    beq     bob_sube
    subq.w  #1,%d7
    move.w  %d7,%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    cmpa.l  0(%a2,%d0.w),%a1
    bne     bob_sube
7:  move.w  %d7,%d2                     | hueco
    move.b  paso,%d7
    lea     0(%a6,%d2.w),%a0            | H.paso + j
    cmp.b   (%a0),%d7
    beq.s   bob_poner
    exg     %d2,%d3
    bsr.s   hueco_marcar
    exg     %d2,%d3
    | el sprite: dy por 2, y, tamaño y enlace, atributos, dx por 2, x
bob_poner:
    move.w  %d2,(%a5)+
    adda.w  %d2,%a0                     | H.paso + 2j
    move.w  H_CELDA(%a0),%d0
    add.w   %d5,%d5
    move.w  %d5,(%a4)+
    addi.w  #128,%d1
    move.w  %d1,(%a4)+
    move.w  %d3,(%a5)+
    move.b  %d6,%d3                     | enlaza con el anterior, que va debajo
    move.w  %d3,(%a4)+
    move.w  %d0,(%a5)+
    move.w  %d0,(%a4)+
    addq.l  #2,%a5
    add.w   %d4,%d4
    move.w  %d4,(%a4)+
    swap    %d1
    addi.w  #128,%d1
    move.w  %d1,(%a4)+
    addq.w  #1,%d6
    cmpi.w  #SPR_MAX-1,%d6
    bcc.s   1f
    rts
1:  bne.s   2f                          | el último sitio: sigue por el primero (encima de los de debajo del todo)
    st      L+L_LLENA
    lea     -(SPR_MAX-2)*SPR(%a4),%a4
    rts
2:  moveq   #2,%d6                      | (tras el último, el primero)
    rts

| El hueco d3.w y sus unidades son de esta preparación (d7.b = paso). Cambia d0 y a1.
hueco_marcar:
    move.w  %d3,-(%sp)
    lea     0(%a6,%d3.w),%a1
    move.b  %d7,(%a1)
    moveq   #0,%d0
    move.b  H_U0(%a1),%d0
    move.b  H_NU(%a1),%d3
    lea     H_UNIDAD(%a6),%a1
    adda.w  %d0,%a1
1:  move.b  %d7,(%a1)+
    subq.b  #1,%d3
    bne.s   1b
    move.w  (%sp)+,%d3
    rts

    | la esquina, fuera de la pantalla: ¿se ve algo, en la escena o en la interpolación desde la anterior?
bob_borde:
    movea.w %d0,%a2                     | alto - 1
    | y: max(sy, sy + dy) + alto > 0, min(sy, sy + dy) < LINEA_FIN
    add.w   %d2,%d0
    tst.w   %d5
    bmi.s   1f
    add.w   %d5,%d0
    bmi     bob_fuera
    cmpi.w  #LINEA_FIN,%d2
    bge     bob_fuera
    bra.s   2f
1:  tst.w   %d0
    bmi     bob_fuera
    move.w  %d2,%d0
    add.w   %d5,%d0
    cmpi.w  #LINEA_FIN,%d0
    bge     bob_fuera
    | y en x: max(sx, sx + dx) + ancho > 0, min(sx, sx + dx) < 320
2:  move.w  %d1,%d0
    add.w   %d3,%d0
    tst.w   %d4
    bmi.s   3f
    add.w   %d4,%d0
    bmi     bob_fuera
    cmpi.w  #320,%d1
    bge     bob_fuera
    bra.s   4f
3:  tst.w   %d0
    bmi     bob_fuera
    move.w  %d1,%d0
    add.w   %d4,%d0
    cmpi.w  #320,%d0
    bge     bob_fuera
4:  move.w  %a2,%d0
    bra     bob_se_ve
    | destello, detrás del decorado o bloque de tiles
bob_tipo:
    btst    #26,%d0
    bne     bob_bloque
    movea.l %d0,%a0
    move.l  %d0,%d3
    andi.l  #0x03000000,%d0
    lsl.l   #3,%d0
    andi.l  #0xFFFFFF,%d3
    add.l   %d3,%d0
    movea.l %d0,%a1
    bra     bob_medidas

    | patrones que no están: escena.c los busca en el catálogo o los convierte (devuelve el hueco o -1)
bob_sube:
    move.b  paso,%d7
    cmpi.w  #MAGIA,G_MAGIA(%a1)
    bne.s   bob_sube_c
    eori.w  #128,%d2                    | (bob_busca la deja en la segunda posición)
bob_sube_nota:
    bsr.s   hueco_subir_s
    bcs.s   bob_sube_c
    tst.w   %d2
    bmi     bob_fuera
    lea     0(%a6,%d2.w),%a0
    bra     bob_poner
bob_sube_c:
    move.l  %d1,-(%sp)
    pea     -B_HUECO(%a5)
    move.l  %a1,-(%sp)
    jsr     bob_hueco_lento
    addq.l  #8,%sp
    move.l  (%sp)+,%d1
    move.w  %d0,%d2
    bmi     bob_fuera
    lea     0(%a6,%d2.w),%a0            | (hueco_subir ya lo ha marcado como usado)
    bra     bob_poner

| hueco_subir de escena.c para un gráfico con anotación: a1 = clave, d2 = su dispersión, d7.b = paso. Devuelve en d2 el
| hueco (-1: no hay sitio), o el acarreo puesto y nada hecho si le toca al C. Cambia d0, a0-a2.
hueco_subir_s:
    movem.l %d1/%d3-%d6/%a3-%a4,-(%sp)
    movea.l nivel,%a0
    move.w  G_CAT(%a1),%d0
    move.l  %a1,%d1
    btst    #28,%d1                     | detrás del decorado
    bne.s   1f
    btst    #27,%d1
    beq.s   2f
    add.w   N_DESTELLO(%a0),%d0
2:  movea.l N_CLAVES(%a0),%a2
    cmpa.l  0(%a2,%d0.w),%a1
    bne.s   1f
    cmpi.b  #COLA_MAX,ncola
    bcs.s   3f
1:  movem.l (%sp)+,%d1/%d3-%d6/%a3-%a4
    move.w  #1,%ccr
    rts
3:  movea.l N_DATOS(%a0),%a2
    movea.l 0(%a2,%d0.w),%a3            | dirección de los patrones | línea de paleta << 24
    | un hueco (d3) sin usar en esta preparación ni en la anterior
    moveq   #0,%d3
    move.b  turno,%d3
    moveq   #HUECOS-1,%d4
1:  move.b  %d7,%d0
    sub.b   0(%a6,%d3.w),%d0
    subq.b  #2,%d0
    bcc.s   3f
    addq.w  #1,%d3
    cmpi.w  #HUECOS,%d3
    bcs.s   2f
    moveq   #0,%d3
2:  dbf     %d4,1b
    addq.w  #1,dbg_sin_hueco
    bra     8f
3:  move.w  %d3,%d0
    addq.w  #1,%d0
    cmpi.w  #HUECOS,%d0
    bcs.s   4f
    moveq   #0,%d0
4:  move.b  %d0,turno
    | d5 unidades seguidas libres de una misma zona, desde d4; d6 = las que faltan por mirar
    moveq   #48,%d5
    add.w   G_PAL(%a1),%d5
    lsr.w   #6,%d5
    move.w  rover,%d4
    move.w  zonas_vram+12,%d6
1:  tst.w   %d6
    ble     7f
    cmp.w   zonas_vram+12,%d4
    bcs.s   2f
    moveq   #0,%d4
2:  lea     zonas_vram+8,%a0
3:  move.w  (%a0)+,%d0                  | fin de su zona
    cmp.w   %d0,%d4
    bcc.s   3b
    move.w  %d4,%d1
    add.w   %d5,%d1
    cmp.w   %d0,%d1
    bls.s   4f
    sub.w   %d0,%d6                     | no caben en lo que queda de zona
    add.w   %d4,%d6
    move.w  %d0,%d4
    bra.s   1b
4:  lea     H_UNIDAD(%a6),%a2
    adda.w  %d4,%a2
    move.w  %d5,%d1
    subq.w  #1,%d1
5:  move.b  %d7,%d0
    sub.b   (%a2)+,%d0
    subq.b  #2,%d0
    dbcs    %d1,5b
    bcc.s   6f
    move.w  %d5,%d0                     | una está en uso: detrás de ella
    sub.w   %d1,%d0
    add.w   %d0,%d4
    sub.w   %d0,%d6
    bra.s   1b
6:  move.w  %d4,%d0
    add.w   %d5,%d0
    move.w  %d0,rover
    movea.l %a0,%a4                     | detrás del fin de su zona
    | las que tenía el hueco quedan sin dueño
    move.b  %d3,%d6
    addq.b  #1,%d6
    lea     0(%a6,%d3.w),%a0
    moveq   #0,%d1
    move.b  H_NU(%a0),%d1
    beq.s   3f
    moveq   #0,%d0
    move.b  H_U0(%a0),%d0
    lea     H_DUENO(%a6),%a2
    adda.w  %d0,%a2
1:  cmp.b   (%a2)+,%d6
    bne.s   2f
    clr.b   -1(%a2)
2:  subq.w  #1,%d1
    bne.s   1b
    | y lo que ocupaba estas ya no está
3:  move.b  %d4,H_U0(%a0)
    move.b  %d5,H_NU(%a0)
    move.b  %d7,(%a0)
    lea     H_DUENO(%a6),%a2
    adda.w  %d4,%a2
4:  moveq   #0,%d0
    move.b  (%a2),%d0
    beq.s   5f
    add.w   %d0,%d0
    add.w   %d0,%d0
    lea     0(%a6,%d0.w),%a0
    clr.l   H_CLAVE-4(%a0)
5:  move.b  %d7,H_UNIDAD-H_DUENO(%a2)
    move.b  %d6,(%a2)+
    subq.w  #1,%d5
    bne.s   4b
    | índice: la primera posición, o la segunda si en la primera hay otro en uso
    lea     H_INDICE(%a6),%a2
    adda.w  %d2,%a2
    moveq   #0,%d0
    move.b  (%a2),%d0
    beq.s   6f
    lea     -1(%a6,%d0.w),%a0
    move.b  %d7,%d1
    sub.b   (%a0),%d1
    subq.b  #2,%d1
    bcc.s   6f
    add.w   %d0,%d0
    add.w   %d0,%d0
    lea     0(%a6,%d0.w),%a0
    tst.l   H_CLAVE-4(%a0)
    beq.s   6f
    eori.w  #128,%d2
    lea     H_INDICE(%a6),%a2
    adda.w  %d2,%a2
6:  move.b  %d6,(%a2)
    move.w  %d3,%d0
    add.w   %d0,%d0
    add.w   %d0,%d0
    lea     0(%a6,%d0.w),%a0
    move.l  %a1,H_CLAVE(%a0)
    | atributos: prioridad, línea de paleta y celda
    move.w  %d4,%d0
    sub.w   -4(%a4),%d0                 | primera unidad de su zona
    add.w   %d0,%d0
    add.w   %d0,%d0
    add.w   -10(%a4),%d0                | y su primera celda
    move.l  %a3,%d1
    swap    %d1
    clr.b   %d1
    lsl.w   #5,%d1
    or.w    %d0,%d1
    ori.w   #0x8000,%d1
    move.w  %d3,%d2
    add.w   %d2,%d2
    lea     0(%a6,%d2.w),%a0
    move.w  %d1,H_CELDA(%a0)
    | la copia, a la cola del vblank
    moveq   #0,%d1
    move.b  ncola,%d1
    addq.b  #1,ncola
    lsl.w   #3,%d1
    movea.l zona,%a2
    lea     Z_COLA(%a2),%a2
    adda.w  %d1,%a2
    lsl.w   #5,%d0
    move.w  %d0,(%a2)+
    move.w  G_PAL(%a1),(%a2)+
    move.l  %a3,%d0
    andi.l  #0xFFFFFF,%d0
    move.l  %d0,(%a2)
    addq.w  #1,dbg_conversiones
    move.w  %d3,%d2
    movem.l (%sp)+,%d1/%d3-%d6/%a3-%a4
    move.w  #0,%ccr
    rts
7:  addq.w  #1,dbg_sin_vram
8:  addq.w  #1,dbg_sprites_perdidos
    moveq   #-1,%d2
    movem.l (%sp)+,%d1/%d3-%d6/%a3-%a4
    move.w  #0,%ccr
    rts

    | bloque de tiles o gráfico de varias bandas: en C (spr_poner sigue la lista en L)
bob_bloque:
    lea     bloque_preparar,%a1
    bra.s   1f
bob_alto:
    lea     bob_preparar,%a1
1:  move.w  %d6,L+L_ULTIMO
    move.l  %a4,L+L_SPR
    ext.l   %d5
    move.l  %d5,-(%sp)
    ext.l   %d4
    move.l  %d4,-(%sp)
    pea     -B_HUECO(%a5)
    jsr     (%a1)
    lea     12(%sp),%sp
    move.w  L+L_ULTIMO,%d6
    movea.l L+L_SPR,%a4
    bra     bob_fuera

| Los n sprites (n >= 1) al puerto de datos del VDP, que ya apunta a la tabla de sprites (escena.c, sat_escribir).
| void sat_interpolar(const Spr* s, int n, const int16_t* t): con y + t[dy] y x + t[dx].
| void sat_copiar(const Spr* s, int n): como están.
    .globl  sat_interpolar, sat_copiar
    .set    SAT_UNO, 22                 | bytes por sprite en el bucle
sat_interpolar:
    move.l  %a2,-(%sp)
    movea.l 8(%sp),%a0
    movea.l 16(%sp),%a2
    lea     0xC00000,%a1
    move.w  14(%sp),%d0                 | n: de 8 en 8, y se entra en el bucle por los que sobran
    neg.w   %d0
    moveq   #7,%d1
    and.w   %d0,%d1
    asr.w   #3,%d0                      | -(tandas)
    not.w   %d0                         | tandas - 1
    move.w  %d0,-(%sp)
    mulu.w  #SAT_UNO,%d1
    jmp     1f(%pc,%d1.w)
1:
.rept 8
2:  move.w  (%a0)+,%d1
    move.w  0(%a2,%d1.w),%d0
    add.w   (%a0)+,%d0
    move.w  %d0,(%a1)
    move.l  (%a0)+,(%a1)
    move.w  (%a0)+,%d1
    move.w  0(%a2,%d1.w),%d0
    add.w   (%a0)+,%d0
    move.w  %d0,(%a1)
3:
.endr
    subq.w  #1,(%sp)
    bpl     1b
    addq.l  #2,%sp
    movea.l (%sp)+,%a2
    rts
    .if     3b-2b-SAT_UNO
    .error  "SAT_UNO"
    .endif
sat_copiar:
    movea.l 4(%sp),%a0
    move.w  10(%sp),%d0
    lea     0xC00000,%a1
    subq.w  #1,%d0
1:  addq.l  #2,%a0
    move.l  (%a0)+,(%a1)
    move.w  (%a0)+,(%a1)
    addq.l  #2,%a0
    move.w  (%a0)+,(%a1)
    dbf     %d0,1b
    rts

| uint16_t mapa_foto_s(w, puesto, foto, fila_en, m1, hasta_vuelta, filas): escena.c
    .globl  mapa_foto_s
mapa_foto_s:
    movem.l %d2-%d5/%a2-%a4,-(%sp)
    movem.l 32(%sp),%a0-%a3             | a0 = fila del mapa, a1 = la del plano, a2 = copia, a3 = qué fila es la del plano
    movem.l 48(%sp),%d1-%d3             | d1 = fila + 1, d2 = sitios hasta la vuelta, d3 = filas que quedan
    moveq   #0,%d0
    moveq   #1,%d4                      | bit de la fila
    bra     7f
1:  movea.l %a0,%a4
    cmp.w   (%a3)+,%d1
    bne.s   3f
.rept 10
    cmpm.l  (%a0)+,(%a1)+
    bne.s   2f
.endr
    lea     40(%a2),%a2
    bra.s   5f
2:  move.l  %a4,%d5                     | distinta: al principio de las dos
    sub.l   %a0,%d5
    adda.l  %d5,%a1
3:  lea     40(%a1),%a1
.rept 10
    move.l  (%a4)+,(%a2)+
.endr
    movea.l %a4,%a0
    or.w    %d4,%d0
5:  subq.w  #1,%d2
    bne.s   6f
    lea     -16*40(%a1),%a1
    lea     -16*2(%a3),%a3
6:  addq.w  #1,%d1
    add.w   %d4,%d4
7:  dbf     %d3,1b
    movem.l (%sp)+,%d2-%d5/%a2-%a4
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

| ---- mapa: una fila del plano A (mapa_escribir_fila en escena.c, con el VDP tomado) ----------------------------
| w, puesto, m, dir, entera, cola, variante, directa, junto, dinamicos. Un tile del mapa inicial tiene en junto su
| intervalo de filas, sus 4 entradas y, de cada una, la celda y la variante: si su sitio no la tiene, se sube.
    .set MF, 48
    .globl mapa_fila_s
mapa_fila_s:
    movem.l %d2-%d7/%a2-%a6,-(%sp)
    movea.l MF(%sp),%a0                 | w
    movea.l MF+4(%sp),%a1               | puesto
    move.l  MF+8(%sp),%d3               | m
    move.l  MF+12(%sp),%d6              | dir
    movea.l MF+24(%sp),%a4              | variante
    movea.l MF+28(%sp),%a6              | directa
    movea.l MF+32(%sp),%a2              | junto
    move.l  MF+36(%sp),%d2              | dinamicos
    lea     0xC00004,%a5
    move.w  #0x7FF,%d7
    moveq   #19,%d5
    tst.l   MF+16(%sp)
    bne.s   .Lmf_entera
.Lmf_parte:                               | ya estaba: solo los que cambian
    move.w  (%a0)+,%d4
    cmp.w   (%a1)+,%d4
    bne.s   1f
    addi.l  #0x40000,%d6
    dbf     %d5,.Lmf_parte
    bra.w   .Lmf_fin
1:  move.w  %d4,-2(%a1)
    bra.s   .Lmf_tile
.Lmf_entera:
    move.w  (%a0)+,%d4
    move.w  %d4,(%a1)+
.Lmf_tile:
    move.w  %d4,%d0
    beq.w   .Lmf_vacio
    btst    #0,%d0                      | del mapa: impares y menores que $1000 (graficos.py)
    beq.w   .Lmf_dinamico
    andi.w  #0x7000,%d0
    bne.w   .Lmf_dinamico
    move.w  %d4,%d0
    bpl.s   1f
    ori.w   #0x1000,%d0
1:  andi.w  #0x1FFE,%d0
    move.w  0(%a6,%d0.w),%d0
    beq.w   .Lmf_dinamico
    lea     0(%a2,%d0.w),%a3
    cmp.w   (%a3)+,%d3
    bcs.w   .Lmf_dinamico
    cmp.w   (%a3)+,%d3
    bhi.w   .Lmf_dinamico
    .rept 4
    move.w  (%a3)+,%d0
    beq.s   1f
    and.w   %d7,%d0
    move.b  6(%a3),%d1
    cmp.b   0(%a4,%d0.w),%d1
    beq.s   1f
    bsr.w   .Lmf_subir
1:
    .endr
    bclr    %d5,%d2
    move.l  %d6,(%a5)
    move.l  -8(%a3),-4(%a5)
    move.l  %d6,%d0
    addi.l  #0x800000,%d0
    move.l  %d0,(%a5)
    move.l  -4(%a3),-4(%a5)
.Lmf_sigue:
    addi.l  #0x40000,%d6
    subq.w  #1,%d5
    bmi.s   .Lmf_fin
    tst.l   MF+16(%sp)
    bne.w   .Lmf_entera
    bra.w   .Lmf_parte
.Lmf_fin:
    move.l  %d2,%d0
    movem.l (%sp)+,%d2-%d7/%a2-%a6
    rts
.Lmf_vacio:
    bclr    %d5,%d2
    moveq   #0,%d1
    move.l  %d6,(%a5)
    move.l  %d1,-4(%a5)
    move.l  %d6,%d0
    addi.l  #0x800000,%d0
    move.l  %d0,(%a5)
    move.l  %d1,-4(%a5)
    bra.s   .Lmf_sigue
.Lmf_dinamico:
    movem.l %a0-%a1,-(%sp)
    move.l  %d6,-(%sp)
    ext.l   %d4
    move.l  %d4,-(%sp)
    jsr     tile_dinamico
    addq.l  #8,%sp
    movem.l (%sp)+,%a0-%a1
    bset    %d5,%d2
    tst.l   %d0
    bne.s   .Lmf_sigue
    bclr    %d5,%d2
    bra.s   .Lmf_sigue
.Lmf_subir:                               | d0 = celda de la VRAM, d1 = byte alto de su origen
    move.b  %d1,0(%a4,%d0.w)
    move.l  MF+4+20(%sp),%d1            | cola
    movem.l %a0-%a1,-(%sp)
    move.l  %d1,-(%sp)
    move.w  6(%a3),%d1
    andi.l  #0x3FF,%d1
    move.l  %d1,-(%sp)
    move.l  %d0,-(%sp)
    jsr     tile_subir
    lea     12(%sp),%sp
    movem.l (%sp)+,%a0-%a1
    rts

    .balign 2
ninguno: .long  0xFFFFFFFF              | un objeto que no es igual a ninguno (id 255, ord 255)
    .word   0, 0
    .byte   0xFF, 0xFF, 0, 0
