| SPDX-License-Identifier: GPL-3.0-or-later
| Enganches en las rutinas de dibujo del juego. construir.py cambia una instrucción del juego por "jsr eng_X" (del
| mismo tamaño: jsr abs.w de 4 bytes o jsr abs.l de 6) y apunta en ganchos.txt lo que costaba la instrucción original
| (el banco de pruebas se lo cobra al juego y no cuenta el resto, así la lógica sigue al ciclo con el Amiga).
| Cada enganche avisa al controlador (C) guardando lo que este pueda tocar, hace la instrucción que se quitó y vuelve.
|
| Los trampolines están en $200-$3FF (alcanzables con direcciones cortas); el código, en la ROM del controlador.

    .include "juego.inc"
    .include "cobro.inc"

    .section .text.enganches,"ax"
    .globl  eng_marco, eng_cambio, eng_panel
eng_marco:  jmp     eng_marco_c         | $17D6 movea.l [cabecera+0],a0: empieza el dibujo de un paso
eng_cambio: jmp     eng_cambio_c        | $205E move.l $406,d0: cambio de pantallas (tras la espera del haz)
    .globl  eng_espera
eng_espera: jmp     eng_espera_c        | $202E move.l #$7800,d7: el paso está dibujado, empieza la espera
    .globl  eng_ocio
eng_ocio:   jmp     eng_ocio_c          | $2034 move.w $41C,d0: bucle de la espera (se mezcla el sonido)
eng_panel:  jmp     eng_panel_c         | $6C16 lea $19A9E,a2: fondo del marcador tras borrar las pantallas
    .globl  eng_grafico, eng_grafico_destello, eng_bob_detras
eng_bob_detras: jmp eng_bob_detras_c    | $1438 move.w $20(a0),d0: el objeto a0, detrás del decorado
    .globl  eng_marcador_energia, eng_marcador_iconos, eng_marcador_cifra, eng_marcador_inicio
eng_marcador_energia: jmp eng_marcador_energia_c  | $16C6 sf $A6B
eng_marcador_iconos: jmp eng_marcador_iconos_c    | $176E move.w $CCA,d0
eng_marcador_cifra: jmp eng_marcador_cifra_c      | $67D2 adda.l #0,a4: cifra de los puntos en a1
eng_marcador_inicio: jmp eng_marcador_inicio_c    | $668C tst.w $428
    .globl  eng_tiles, eng_tiles_destello
eng_tiles:  jmp     eng_tiles_c         | $E8A jmp $18B6: bloque de tiles de un objeto (a1 tiles, d0-d3)
eng_tiles_destello: jmp eng_tiles_destello_c  | $E96 jmp $1BD0: lo mismo, en blanco
    .globl  eng_objeto, eng_copia_mapa, eng_cambia_mapa
eng_copia_mapa: jmp eng_copia_mapa_c    | $6F9A lea $3BCAC,a1: copia del mapa para el segundo jugador
eng_cambia_mapa: jmp eng_cambia_mapa_c  | $6EA4 lea $3BCAC,a1: cambia el mapa de trabajo por la copia
    .globl  eng_curva
eng_curva:  jmp     eng_curva_c         | $9762 lea $98F6,a2: bucle del movimiento en curva de los objetos
    .globl  eng_colision
eng_colision: jmp   eng_colision_c      | $30F6 movem.w $36(a1),d4-d7: un punto contra las cajas de la lista $B4C
eng_idx_no:  jmp    eng_idx_no_c        | $35D4 movea.l $A88,a0: el índice de colisiones deja de valer
    .globl  eng_dibujo
.ifndef EXACTO
eng_dibujo:  jmp    eng_dibujo_c        | $3606 movea.l $A88,a0: el bucle de dibujo de los objetos (objetos.s)
.endif
eng_idx_si:  jmp    eng_idx_si_c        | $35E4 movea.l $AEA,a0: la lista de enemigos está al día
eng_idx_guarda: jmp eng_idx_guarda_c    | $95FC lea $4FA,a0: el juego escribe donde está el índice
    .globl  eng_menu_borrar, eng_menu_logo, eng_menu_imagen, eng_menu_texto, eng_menu_punto, eng_menu_copiar
eng_menu_borrar: jmp eng_menu_borrar_c  | $7EB6 movea.l $406,a0: borra la pantalla oculta (menu.c)
eng_menu_logo: jmp  eng_menu_logo_c     | $7DE6 movea.l $406,a0: logotipo entero
eng_menu_imagen: jmp eng_menu_imagen_c  | $80A6 (en $8092): logotipo reducido
eng_menu_texto: jmp eng_menu_texto_c    | $7F12 movea.l $406,a0: línea de 16x22 entera
eng_menu_punto: jmp eng_menu_punto_c    | $85A4 movea.l $406,a1: estrella
eng_menu_copiar: jmp eng_menu_copiar_c  | $8FB0 move.w #$1F3F,d0: copia de una pantalla en la otra
    .globl  eng_tienda_entrar, eng_tienda_hecho, eng_tienda_tira, eng_tienda_negro, eng_tienda_ruido
    .globl  eng_tienda_cifras, eng_tienda_marco, eng_tienda_vaciar
eng_tienda_entrar: jmp eng_tienda_entrar_c  | $54E32 movea.l $406,a0: empieza la tienda (tienda.c)
eng_tienda_hecho: jmp eng_tienda_hecho_c    | $54EB6 movea.l $406,a0: acaba su dibujo del principio
eng_tienda_tira: jmp eng_tienda_tira_c      | bsr $56912: tira de 7 palabras por línea
eng_tienda_negro: jmp eng_tienda_negro_c    | bsr $553F2: borrado en negro
eng_tienda_ruido: jmp eng_tienda_ruido_c    | $56C02 move.w 2(a1),d0: ruido de una casilla
eng_tienda_cifras: jmp eng_tienda_cifras_c  | $56CB2 move.l $C9A,d0: el dinero
eng_tienda_marco: jmp eng_tienda_marco_c    | $56756 movea.l $406,a0: barras del marco
eng_tienda_vaciar: jmp eng_tienda_vaciar_c  | $55198 movea.l $406,a0: pantalla vacía y punto del final
    .globl  eng_rayo_bajo
eng_rayo_bajo: jmp eng_rayo_bajo_c      | $56A5E movea.l $406,a1: cuerpo del rayo de los enemigos del nivel 5
    .globl  eng_estrellas
eng_estrellas: jmp eng_estrellas_c      | $2346 movea.l $406,a1: estrellas de un punto
    .globl  eng_sucesos, eng_formaciones
eng_sucesos: jmp eng_sucesos_c          | $3554 movea.l [$54E38],a1: las tablas de sucesos
eng_formaciones: jmp eng_formaciones_c  | $362E lea $43C.w,a0: el bucle de las formaciones

| ---- trabajo del juego que se hace aquí de otra forma, con el mismo resultado (md/PLAN-FLUIDEZ.md) ------------
| $3554: las dos tablas de sucesos del nivel se recorren enteras en cada paso. Solo puede saltar un suceso si el scroll
| ha bajado desde la última vez ($CD0 < $CD2); si no, el original recorría la primera sin hacer nada y volvía. Aquí se
| vuelve sin recorrerla (d2 y a1 quedan distintos: el bucle principal no los usa).
    .section .text
    .globl  eng_sucesos_c, eng_formaciones_c
eng_sucesos_c:
    move.w  SOMBRA+0xCD2,%d0
    move.w  SOMBRA+0xCD0,%d1
    cmp.w   %d0,%d1
    blt.s   1f
.ifdef DEPURAR
    bsr     cobro_sucesos
.endif
    addq.l  #4,%sp                      | sin la vuelta a $355A: a quien llamó a $3554
    rts
1:
.ifndef EXACTO
    tst.w   %d0
    bmi.s   2f
    tst.w   %d1
    bmi.s   2f
    addq.l  #4,%sp
    jmp     eng_sucesos_mov             | (mover.s)
2:
.endif
    movea.l CABECERA_RAM+0x38,%a1       | lo que se quitó (movea.l [$54E38],a1)
    rts

.ifdef DEPURAR
| Lo que tardaba el original (menos el movea.l del principio, que ya cobra el gancho): los dos move.w, la tabla entera
| (48 por entrada si $CD2 <= y, 60 si no; 18 el final), cmp + bge y rts = 72 + la tabla. d0 = $CD2.
cobro_sucesos:
    movem.l %d2/%d7/%a1,-(%sp)
    movea.l CABECERA_RAM+0x38,%a1
    moveq   #72,%d7
1:  move.w  (%a1),%d2
    bmi.s   3f
    addi.w  #48,%d7
    cmp.w   %d2,%d0
    ble.s   2f
    addi.w  #12,%d7
2:  lea     14(%a1),%a1
    bra.s   1b
3:  move.w  %d7,0xA1FF08
    movem.l (%sp)+,%d2/%d7/%a1
    rts
.endif

| $362E: las 8 formaciones de $43C (4 bytes: identificador en +0). La que no tiene ningún miembro (+$44 de un objeto de
| la lista $B4C) se borra. El original recorre la lista una vez por formación hasta su primer miembro; aquí, con 3 o más,
| una sola pasada que compara cada objeto con las 8 (el identificador encontrado se pone a 0) y, para las que no
| aparecen, la búsqueda del original (si dos huecos tuvieran el mismo, así también salen).
eng_formaciones_c:
.ifdef DEPURAR
    bsr     cobro_formaciones
.endif
    addq.l  #4,%sp                      | se hace todo aquí y se vuelve como en $3654
    movem.l %d2-%d7/%a2-%a3,-(%sp)
    lea     SOMBRA+0x43C,%a0
    moveq   #0,%d0                      | formaciones activas
    .irp k, 0, 4, 8, 12, 16, 20, 24, 28
    tst.w   \k(%a0)
    beq.s   1f
    addq.w  #1,%d0
1:
    .endr
    cmpi.w  #3,%d0
    blo.w   50f                         | 0, 1 o 2: como el original
    move.w  (%a0),%d2
    move.w  4(%a0),%d3
    move.w  8(%a0),%d4
    move.w  12(%a0),%d5
    move.w  16(%a0),%d6
    move.w  20(%a0),%d7
    movea.w 24(%a0),%a2
    movea.w 28(%a0),%a3
    movea.l SOMBRA+0xB4C,%a1
10: tst.w   (%a1)
    beq.w   30f
    move.w  68(%a1),%d1
    beq.s   12f
    cmp.w   %d2,%d1
    beq.s   22f
    cmp.w   %d3,%d1
    beq.s   23f
    cmp.w   %d4,%d1
    beq.s   24f
    cmp.w   %d5,%d1
    beq.s   25f
    cmp.w   %d6,%d1
    beq.s   26f
    cmp.w   %d7,%d1
    beq.s   27f
    cmp.w   %a2,%d1
    beq.s   28f
    cmp.w   %a3,%d1
    beq.s   29f
12: movea.l 18(%a1),%a1
    bra.s   10b
22: moveq   #0,%d2
    bra.s   21f
23: moveq   #0,%d3
    bra.s   21f
24: moveq   #0,%d4
    bra.s   21f
25: moveq   #0,%d5
    bra.s   21f
26: moveq   #0,%d6
    bra.s   21f
27: moveq   #0,%d7
    bra.s   21f
28: suba.l  %a2,%a2
    bra.s   21f
29: suba.l  %a3,%a3
21: subq.w  #1,%d0                      | todas encontradas: no hay que seguir
    bne.s   12b
    bra.w   60f
| las que quedan (registro distinto de 0): se buscan como el original y, si no hay miembro, se borran
30: .irp r, %d2, %d3, %d4, %d5, %d6, %d7
    move.w  \r,%d1
    .ifc    \r, %d2
    moveq   #0,%d0
    .else
    addq.w  #4,%d0
    .endif
    tst.w   %d1
    beq.s   31f
    bsr     formacion_buscar
31:
    .endr
    move.w  %a2,%d1
    moveq   #24,%d0
    tst.w   %d1
    beq.s   32f
    bsr     formacion_buscar
32: move.w  %a3,%d1
    moveq   #28,%d0
    tst.w   %d1
    beq.s   60f
    bsr     formacion_buscar
    bra.s   60f
| 0, 1 o 2 activas: hueco a hueco
50: moveq   #0,%d0
51: move.w  0(%a0,%d0.w),%d1
    beq.s   52f
    bsr     formacion_buscar
52: addq.w  #4,%d0
    cmpi.w  #32,%d0
    bne.s   51b
60: movem.l (%sp)+,%d2-%d7/%a2-%a3
    moveq   #-1,%d0                     | como el dbf del original
    rts

| d1 = identificador, d0 = su hueco (desplazamiento desde a0): si ningún objeto de $B4C lo tiene, se borra. Toca a1.
formacion_buscar:
    movea.l SOMBRA+0xB4C,%a1
1:  tst.w   (%a1)
    beq.s   2f
    cmp.w   68(%a1),%d1
    beq.s   3f
    movea.l 18(%a1),%a1
    bra.s   1b
2:  clr.w   0(%a0,%d0.w)
3:  rts

.ifdef DEPURAR
| Lo que tardaba el original (menos el lea del principio): moveq 4, por hueco 36 si está vacío; si no, 32 + 62 por
| objeto sin coincidencia + 56 al encontrarlo o 48 al acabar la lista; el último dbf 4 más y el rts 16.
cobro_formaciones:
    movem.l %d0-%d2/%d7/%a0-%a1,-(%sp)
    lea     SOMBRA+0x43C,%a0
    moveq   #24,%d7
    moveq   #7,%d0
1:  move.w  (%a0),%d1
    bne.s   2f
    addi.l  #36,%d7
    bra.s   6f
2:  addi.l  #32,%d7
    movea.l SOMBRA+0xB4C,%a1
3:  tst.w   (%a1)
    bne.s   4f
    addi.l  #48,%d7
    bra.s   6f
4:  cmp.w   68(%a1),%d1
    bne.s   5f
    addi.l  #56,%d7
    bra.s   6f
5:  addi.l  #62,%d7
    movea.l 18(%a1),%a1
    bra.s   3b
6:  addq.l  #4,%a0
    dbf     %d0,1b
7:  cmpi.l  #60000,%d7                  | el puerto es de 16 bits: en trozos
    bls.s   8f
    move.w  #60000,0xA1FF08
    subi.l  #60000,%d7
    bra.s   7b
8:  move.w  %d7,0xA1FF08
    movem.l (%sp)+,%d0-%d2/%d7/%a0-%a1
    rts
.endif

    .section .text.enganches,"ax"
| Los enganches que más se llaman tienen aquí su código (sin el jmp del trampolín).
| Objeto que dibuja (para seguir sus gráficos de un paso al siguiente al interpolar).
eng_objeto:                             | $3672 movea.l 6(a0),a1: el bucle de dibujo llama al objeto a0
    move.l  %a0,objeto_actual
    movea.l 6(%a0),%a1
    rts
.ifdef EXACTO
eng_grafico: jmp    eng_grafico_c       | $129A bsr $107E: dibuja el gráfico a0 en d0, d1
eng_grafico_destello: jmp eng_grafico_destello_c  | $137C lo mismo, en blanco
.else
| $129A bsr $107E (dibuja el gráfico a0 en d0, d1): se apunta en la escena (como bob_registrar) y no se dibuja; $137C
| lo mismo, en blanco (tipo 1). Gráficos en direcciones impares: nada (el $107E del juego tampoco los dibuja).
eng_grafico_destello:
    move.l  %a0,%d3
    andi.l  #0xFFFFFF,%d3
    btst    #0,%d3
    bne.s   9f
    ori.l   #0x01000000,%d3
    bra.s   1f
eng_grafico:
    move.l  %a0,%d3
    andi.l  #0xFFFFFF,%d3
    btst    #0,%d3
    bne.s   9f
1:  movea.l bob_libre,%a0
    cmpa.l  bob_fin,%a0
    bcc.s   8f
    move.w  objeto_actual+2,(%a0)+
    move.l  %d3,(%a0)+
    move.w  %d0,(%a0)+
    move.w  %d1,(%a0)+
    addq.l  #8,%a0                      | (Bob: 18 bytes)
    move.l  %a0,bob_libre
9:  addq.l  #4,%sp                      | sin la vuelta tras el bsr
    rts
8:  tst.b   tienda_activa
    bne.s   7f
    move.w  %d1,%d2                     | llena o sin zona: bob_registrar
    move.w  %d0,%d1
    move.l  %d3,%d0
    jsr     bob_registrar
    bra.s   9b
7:  move.l  4(%sp),-(%sp)               | la tienda (sin zona): tienda_bob(gráfico, x, y, vuelta de quien llamó a $129A)
    ext.l   %d1
    move.l  %d1,-(%sp)
    ext.l   %d0
    move.l  %d0,-(%sp)
    move.l  %d3,-(%sp)
    jsr     tienda_bob
    lea     16(%sp),%sp
    bra.s   9b
.endif

    .section .text
| $17D6 copia el fondo lejano y redibuja el mapa visible con el blitter: en la consola eso lo hacen los planos (la
| escena se apunta aquí), así que se vuelve directamente a quien la llamó. La rutina solo escribe registros del
| blitter y nadie usa los registros que deja (lo siguiente, $233A o $1F22, carga los suyos).
eng_marco_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     escena_empezar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef EXACTO                           | construir.py --exacto: el juego hace todo su trabajo, al ciclo con el Amiga
    movea.l CABECERA_RAM,%a0
.else
    addq.l  #4,%sp                      | sin la vuelta a $17DC
.endif
    rts

| La escena se prepara al empezar la espera del juego (en el tiempo que esperaría) y se publica en el cambio de
| pantallas; la preparación va con su propia pila (en la zona de las escenas) si la hay.
eng_espera_c:
    lea     escena_lista,%a0
    bsr.s   1f
    move.l  #0x7800,%d7
    rts
eng_cambio_c:
    lea     escena_cambio,%a0
    bsr.s   1f
    move.l  SOMBRA+0x406,%d0
    rts
| bucle de espera: si queda cuota de sonido de esta imagen, un tramo (sonido.c, sonido_ocio)
eng_ocio_c:
    cmpi.l  #0x7A76,4(%sp)          | ¿la espera del bucle de las partidas ($78A4)? (sonido.c: sin mezcla en partida;
    seq     HW_BASE+0x140           | Estado.partida) Unos entran por $202E y otros por $2026: todos pasan por aquí
    tst.w   HW_BASE+0x13C           | Estado.quedan
    beq.s   4f
    move.w  SOMBRA+0x41C,%d0        | solo si la espera sigue (la cuenta de $2034-$2040): no retrasar el cambio
    sub.w   SOMBRA+0x404,%d0
    cmp.w   SOMBRA+0x410,%d0
    bcc.s   4f
    lea     sonido_ocio,%a0
    bsr.s   1f
4:  move.w  SOMBRA+0x41C,%d0
    rts
1:  movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  pila_escena_fin,%d0
    beq.s   2f
    movea.l %sp,%a1
    movea.l %d0,%sp
    move.l  %a1,-(%sp)
    jsr     (%a0)
    movea.l (%sp),%sp
    bra.s   3f
2:  jsr     (%a0)
3:  movem.l (%sp)+,%d0-%d1/%a0-%a1
    rts

| El fondo del marcador se pinta en las dos pantallas con los punteros que deja el borrado (líneas 192 de cada una):
| aquí los dos van al búfer del marcador (la reubicación lleva ahí las líneas 192-199 de ambas).
eng_panel_c:
    ori.w   #0x03FF,marcador_grupos
    move.b  #2,marcador_sucio
    st      marcador_barra
    lea     MARCADOR_RAM,%a0
    movea.l %a0,%a1
    lea     0x19A9E,%a2
    rts

| Gráficos y objetos: se apuntan y se vuelve a quien llamó a la rutina de dibujo ($128E/$E90 o $1370/$F14): lo que
| queda de ella ($107E recorta, $10F6 y el resto solo escriben registros del blitter) no sirve en la consola. Esa rutina
| cambiaba d0-d7 y a0-a2 (quien la llama no cuenta con ellos), así que aquí se pueden usar sin guardarlos.
| Entrada: a0 = gráfico, d0 = x, d1 = y.
eng_grafico_c:
.ifdef EXACTO
    movem.l %d0-%d7/%a0-%a2,-(%sp)
    bsr.s   1f
    movem.l (%sp)+,%d0-%d7/%a0-%a2
    jmp     0x107E                      | el bsr que se quitó
1:
.endif
    move.l  %a0,%d3
    andi.l  #0xFFFFFF,%d3
    btst    #0,%d3
    bne.s   1f
.ifdef EXACTO
    tst.b   tienda_activa
    beq.s   2f
    move.l  52(%sp),-(%sp)              | vuelta de quien llamó a $129A (tras los registros y el bsr)
    ext.l   %d1
    move.l  %d1,-(%sp)
    ext.l   %d0
    move.l  %d0,-(%sp)
    move.l  %d3,-(%sp)
    jsr     tienda_bob
    lea     16(%sp),%sp
    bra.s   1f
2:
.endif
    move.w  %d1,%d2
    move.w  %d0,%d1
    move.l  %d3,%d0
    bsr.s   bob_registrar
1:
.ifdef EXACTO
    rts
.endif
    addq.l  #4,%sp                      | sin la vuelta a $129E
    rts
eng_grafico_destello_c:
.ifdef EXACTO
    movem.l %d0-%d7/%a0-%a2,-(%sp)
    bsr.s   1f
    movem.l (%sp)+,%d0-%d7/%a0-%a2
    jmp     0x107E
1:
.endif
    move.l  %a0,%d3
    andi.l  #0xFFFFFF,%d3
    btst    #0,%d3
    bne.s   1f
    move.w  %d1,%d2
    move.w  %d0,%d1
    move.l  %d3,%d0
    ori.l   #0x01000000,%d0             | modo 1: destello
    bsr.s   bob_registrar
1:
.ifdef EXACTO
    rts
.endif
    addq.l  #4,%sp                      | sin la vuelta a $1380
    rts

| void bob_apuntar(uint32_t gfx, int32_t x, int32_t y) para el C (bloques de tiles, objetos detrás del decorado).
    .globl  bob_apuntar
bob_apuntar:
    move.l  %d2,-(%sp)
    move.l  8(%sp),%d0
    move.w  14(%sp),%d1
    move.w  18(%sp),%d2
    bsr.s   bob_registrar
    move.l  (%sp)+,%d2
    rts

| Apunta un objeto en la escena que se llena: d0 = gráfico | tipo << 24, d1.w = x, d2.w = y, y el registro del objeto
| que dibuja (enganche de $3672). Solo se guarda: lista_procesar (objetos.s) quita los repetidos, los busca en la
| escena anterior y hace los sprites. bob_libre/bob_fin son de la escena que se llena (los pone
| escena_reiniciar; los dos a 0 si no hay zona). Si se llena, da la vuelta y quedan los de encima. Cambia d0 y a0-a1.
| Registro (Bob en escena.c): +0 objeto_actual+2, +2 gráfico, +6 x, +8 y; lo demás lo pone objetos.s.
    .set    E_BOBS, 0
    .globl  bob_registrar
bob_registrar:
    movea.l bob_libre,%a0
    cmpa.l  bob_fin,%a0
    bcc.s   8f
1:  move.w  objeto_actual+2,(%a0)+
    move.l  %d0,(%a0)+
    move.w  %d1,(%a0)+
    move.w  %d2,(%a0)+
    addq.l  #8,%a0
    move.l  %a0,bob_libre
9:  rts
8:  tst.l   bob_fin
    beq.s   9b                          | sin zona
    movea.l construyendo,%a1
    movea.l E_BOBS(%a1),%a0
    addq.w  #1,dbg_bobs_perdidos
    bra.s   1b

| Movimiento en curva ($9740; el bucle $9762-$97DA): en cada paso pequeño x y y suman el coseno y el seno del ángulo
| (bytes de la tabla $98F6 por 1024) y el ángulo y su velocidad avanzan. Hasta D = d7.w pasos o hasta que se acaban los
| C = [a0+$28].w del tramo del guion: si D <= C vuelve con d7 = -1 y [a0+$28] = C - D; si no, [a0+$28] = -1,
| d7 = D - C y sigue con el guion en $97DC. Aquí lo mismo, con los mismos registros y la misma memoria al salir, pero
| sumando los bytes de la tabla y multiplicando por 1024 al final (cada suma del original es el byte por 1024 exacto,
| sin restos). En las rectas (ni velocidad ni aceleración) es una multiplicación; en las curvas, dos pasos por vuelta
| con el ángulo partido en fracción (palabra) e índice (byte, que da la vuelta solo). Con D o C fuera de lo normal, el bucle original (vuelve a $9768).
eng_curva_c:
    lea     0x98F6,%a2
.ifndef EXACTO
    move.w  0x28(%a0),%d6               | C
    ble     9f
    tst.w   %d7                         | D
    ble     9f
    cmpi.w  #255,%d7                    | (la suma de los bytes cabe en una palabra)
    bhi     9f
    addq.l  #4,%sp                      | sin la vuelta a $9768
    movem.l %d2/%a1,-(%sp)
    cmp.w   %d6,%d7
    bgt.s   1f
    sub.w   %d7,%d6                     | D <= C: D pasos, [a0+$28] = C - D, d7 = -1 y se vuelve
    move.w  %d6,0x28(%a0)
    move.w  #-1,-(%sp)
    bra.s   2f
1:  move.w  %d7,%d2                     | D > C: C pasos, [a0+$28] = -1, d7 = D - C y se sigue en $97DC
    sub.w   %d6,%d2
    move.w  %d2,-(%sp)
    move.w  #-1,0x28(%a0)
    move.w  %d6,%d7
2:
.ifdef DEPURAR                          | el banco cobra al juego lo que costaba el original (188 + 170 n, + 20 si sigue)
    move.w  %d7,%d2
    mulu.w  #170,%d2
    addi.w  #188,%d2
    tst.w   (%sp)
    bmi.s   5f
    addi.w  #20,%d2
5:  move.w  %d2,0xA1FF08
.endif
    subq.w  #1,%d7                      | n - 1 pasos pequeños (n >= 1)
    move.l  0x2A(%a0),%d3               | ángulo: palabra baja = índice, alta = fracción
    move.l  0x4E(%a0),%d4               | su velocidad
    move.w  0x52(%a0),%d5               | y su aceleración
    ext.l   %d5
    moveq   #0,%d2                      | suma de los senos (y)
    suba.l  %a1,%a1                     | y de los cosenos (x)
    cmpi.w  #256,%d3
    bhs     .Llento                     | índice sin recortar: el primer paso lo lee tal cual
    move.l  %d3,%d0                     | d0.w = fracción del ángulo, d3.b = índice
    swap    %d0
    move.l  %d4,%d1                     | d1.w = parte entera de la velocidad, d4.w = fracción
    swap    %d1
    tst.w   %d5
    bne     .Lacel
    tst.l   %d4
    bne.s   .Lconst
    addq.w  #1,%d7                      | recta: el ángulo no cambia, n veces el mismo seno y coseno
    move.b  0(%a2,%d3.w),%d2
    ext.w   %d2
    muls.w  %d7,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    move.w  %d6,%d0
    muls.w  %d7,%d0
    movea.l %d0,%a1
    bra     .Lfin
.Lconst:                                | velocidad constante: dos pasos por vuelta
    lsr.w   #1,%d7
    bcc.s   2f
1:
    move.b  0(%a2,%d3.w),%d6
    ext.w   %d6
    add.w   %d6,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    adda.w  %d6,%a1
    add.w   %d4,%d0
    addx.b  %d1,%d3
2:
    move.b  0(%a2,%d3.w),%d6
    ext.w   %d6
    add.w   %d6,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    adda.w  %d6,%a1
    add.w   %d4,%d0
    addx.b  %d1,%d3
    dbf     %d7,1b
.Lvel:
    swap    %d3                         | el ángulo y la velocidad, como estaban
    move.w  %d0,%d3
    swap    %d3
    swap    %d4
    move.w  %d1,%d4
    swap    %d4
    bra     .Lfin
.Lacel:
    tst.w   %d5
    bmi     .Lmenos
    lsr.w   #1,%d7
    bcc     .Lm2
.Lm1:
    move.b  0(%a2,%d3.w),%d6
    ext.w   %d6
    add.w   %d6,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    adda.w  %d6,%a1
    add.w   %d4,%d0
    addx.b  %d1,%d3
    add.w   %d5,%d4
    bcc.s     .Lc.Lm1
    addq.w  #1,%d1
.Lc.Lm1:
.Lm2:
    move.b  0(%a2,%d3.w),%d6
    ext.w   %d6
    add.w   %d6,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    adda.w  %d6,%a1
    add.w   %d4,%d0
    addx.b  %d1,%d3
    add.w   %d5,%d4
    bcc.s     .Lc.Lm2
    addq.w  #1,%d1
.Lc.Lm2:
    dbf     %d7,.Lm1
    bra     .Lvel
.Lmenos:
    lsr.w   #1,%d7
    bcc     .Ln2
.Ln1:
    move.b  0(%a2,%d3.w),%d6
    ext.w   %d6
    add.w   %d6,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    adda.w  %d6,%a1
    add.w   %d4,%d0
    addx.b  %d1,%d3
    add.w   %d5,%d4
    bcs.s     .Lc.Ln1
    subq.w  #1,%d1
.Lc.Ln1:
.Ln2:
    move.b  0(%a2,%d3.w),%d6
    ext.w   %d6
    add.w   %d6,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    adda.w  %d6,%a1
    add.w   %d4,%d0
    addx.b  %d1,%d3
    add.w   %d5,%d4
    bcs.s     .Lc.Ln2
    subq.w  #1,%d1
.Lc.Ln2:
    dbf     %d7,.Ln1
    bra     .Lvel
.Llento:
3:  move.b  0(%a2,%d3.w),%d6
    ext.w   %d6
    add.w   %d6,%d2
    move.b  64(%a2,%d3.w),%d6
    ext.w   %d6
    adda.w  %d6,%a1
    swap    %d3
    add.l   %d4,%d3
    swap    %d3
    andi.w  #255,%d3
    add.l   %d5,%d4
    dbf     %d7,3b
.Lfin:
    move.l  0x20(%a0),%d0               | x (16.16)
    move.l  0x24(%a0),%d1               | y
    swap    %d6                         | d6 como lo deja el original: el último coseno por 1024
    clr.w   %d6
    asr.l   #6,%d6
    ext.l   %d2
    asl.l   #8,%d2
    asl.l   #2,%d2
    add.l   %d2,%d1
    move.l  %a1,%d2
    asl.l   #8,%d2
    asl.l   #2,%d2
    add.l   %d2,%d0
    move.l  %d0,0x20(%a0)
    move.l  %d1,0x24(%a0)
    move.l  %d3,0x2A(%a0)
    move.l  %d4,0x4E(%a0)
    move.w  (%sp)+,%d7
    movem.l (%sp)+,%d2/%a1
    tst.w   %d7
    bmi.s   4f
    jmp     0x97DC
4:  rts
9:
.endif
    rts                                 | al bucle original

| Punto contra cajas ($30DE; el bucle $30F2-$3124): recorre la lista $B4C desde a1 (en cada registro la caja son
| 4 palabras: x1 $36, y1 $38, x2 $3A, y2 $3C; el tipo $B8 es la cabecera de un grupo: si el punto está fuera de su caja
| salta a [+$5A] y sigue por su +$12) hasta el primer registro que contiene d0, d1 (sale por $3112: d4 = 1) o hasta el
| registro 0 (sale por $3126). En d5-d7 (y en d4 si no hay golpe) queda la caja del último registro mirado.
|
| Con muchos enemigos y muchos disparos eso es lo que más cuesta del paso, así que a partir de la segunda consulta se
| hace un índice por franjas de 32 líneas (solo lo que cae en la pantalla de juego, 320 x 192) y se miran solo los de
| la franja del punto, en el orden de la lista. El primero que contiene el punto es el mismo que daría el recorrido.
|  - El índice vale desde que se ha actualizado la lista de enemigos ($35E4) hasta el paso siguiente ($35D4). Las
|    cajas no cambian en ese tiempo; el tipo se lee del registro al consultar.
|  - Un alta cambia el primero o el último de la lista: entonces se rehace.
|  - Una baja se detecta al haber golpe (registro libre, o que ya no lleva a la cabeza de la lista): se recorre todo.
|  - Una cabecera de grupo va apuntada con el bit 0, sus miembros solo en las franjas de la cabecera y detrás un 1.
|  - Todo lo demás (punto fuera de la pantalla, otra entrada a la rutina, grupo dentro de grupo, franja llena) va por
|    el recorrido de siempre.
| RAM: $4FA-$9F9 del juego (1280 bytes), donde el original guarda una copia de píxeles del marcador de la pantalla 2
| ($95F4), que la consola no usa. Si la rutina llega a ejecutarse, el índice se tira (eng_idx_guarda).
    .equ IDX,         SOMBRA+0x4FA-0x1000000    | dirección corta
    .equ IDX_N,       IDX           | -1 no usar; 0, 1 consultas contadas; 2 toca hacerlo; 3 hecho
    .equ IDX_CABEZA,  IDX+2         | primero y último de la lista al hacerlo
    .equ IDX_COLA,    IDX+6
    .equ IDX_CENT,    IDX+10        | registro 0 de la lista
    .equ IDX_CABCOLA, IDX+14        | cabecera del grupo del último registro (0 = no está en un grupo)
    .equ IDX_GRUPO,   IDX+18
    .equ IDX_REHECHOS, IDX+22       | veces que se ha rehecho en este paso
    .equ IDX_BANDA,   IDX+32        | 6 franjas de 104 palabras: parte baja de la dirección; 0 al final
    .equ IDX_B,       208
    .equ IDX_TOPE,    2*90          | bytes de una franja a partir de los que se deja el índice
    .equ IDX_UMBRAL,  1             | consultas por el recorrido en cada paso antes de hacer el índice

eng_idx_no_c:                               | $35D4: empieza la actualización de las listas
    move.w  #-1,IDX_N
    movea.l SOMBRA+0xA88,%a0
    rts
eng_idx_si_c:                               | $35E4: la lista de enemigos ya está actualizada
    clr.w   IDX_N
    clr.w   IDX_REHECHOS
    movea.l SOMBRA+0xAEA,%a0
    rts
eng_idx_guarda_c:                           | $95FC: el juego va a escribir en esa RAM
    move.w  #-1,IDX_N
    movea.w #0x84FA,%a0
    rts

eng_colision_c:
.ifdef EXACTO
    movem.w 0x36(%a1),%d4-%d7
    rts
.else
    addq.l  #4,%sp                          | sin la vuelta a $30FC
.ifdef DEPURAR
    bsr     cobro_colision
.endif
    cmpi.w  #192,%d1                        | (sin signo: también los negativos)
    bhs     colision_lineal
    cmpi.w  #320,%d0
    bhs     colision_lineal
    cmpa.l  SOMBRA+0xB4C,%a1
    bne     colision_lineal
    move.w  IDX_N,%d4
    bmi     colision_lineal
    cmpi.w  #IDX_UMBRAL,%d4
    bhi.s   2f
    beq.s   1f
    addq.w  #1,IDX_N
    bra     colision_lineal
1:  bsr     idx_hacer
    tst.w   IDX_N
    bmi     colision_lineal
    move.l  %a2,-(%sp)
    bra.s   3f
2:  move.l  %a2,-(%sp)
    cmpa.l  IDX_CABEZA,%a1
    bne.s   20f
    movea.l IDX_CENT,%a2
    move.l  0xE(%a2),%d4
    cmp.l   IDX_COLA,%d4
    beq.s   3f
20: addq.w  #1,IDX_REHECHOS                 | ha habido un alta
    cmpi.w  #1,IDX_REHECHOS
    bls.s   21f
    move.w  #-1,IDX_N                       | cambia todo el rato: en este paso, sin índice
    bra     19f
21: bsr     idx_hacer
    tst.w   IDX_N
    bmi     19f
3:  move.w  %d1,%d4
    lsr.w   #5,%d4
    add.w   %d4,%d4
    lea     idx_bandas(%pc),%a2
    movea.w (%a2,%d4.w),%a2
    move.l  #0x00FF0000,%d5
4:  move.w  (%a2)+,%d5
    beq     8f
    btst    #0,%d5
    bne.s   6f
    movea.l %d5,%a1
    cmp.w   0x36(%a1),%d0
    blt.s   4b
    cmp.w   0x3A(%a1),%d0
    bgt.s   4b
    cmp.w   0x38(%a1),%d1
    blt.s   4b
    cmp.w   0x3C(%a1),%d1
    bgt.s   4b
    move.w  (%a1),%d4
    beq.s   4b                              | ya libre
    cmpi.w  #0xB8,%d4
    beq.s   4b                              | dentro de una cabecera no es golpe
    move.l  %a1,%d6                         | ¿sigue en la lista?
5:  movea.l 0xE(%a1),%a1
    tst.w   (%a1)
    bne.s   5b
    cmpa.l  IDX_CENT,%a1
    bne     19f
    movea.l %d6,%a1                         | a1 como lo dejaría el recorrido: el enlace del anterior
    movea.l 0xE(%a1),%a1
    movea.l 0x12(%a1),%a1
    movea.l (%sp)+,%a2
    movem.w 0x36(%a1),%d4-%d7
    jmp     0x3112
6:  cmpi.w  #1,%d5
    beq.s   4b                              | final de un grupo
    subq.w  #1,%d5
    movea.l %d5,%a1
    cmpi.w  #0xB8,(%a1)
    bne.s   19f                             | ya no es cabecera
    cmp.w   0x36(%a1),%d0
    blt.s   7f
    cmp.w   0x3A(%a1),%d0
    bgt.s   7f
    cmp.w   0x38(%a1),%d1
    blt.s   7f
    cmp.w   0x3C(%a1),%d1
    ble     4b
7:  move.w  (%a2)+,%d5                      | fuera: se salta el grupo
    beq.s   8f
    cmpi.w  #1,%d5
    bne.s   7b
    bra     4b
8:  movea.l IDX_CENT,%a2                    | sin golpe: el último mirado es el último de la lista, o la cabecera de
    movea.l 0xE(%a2),%a1                    | su grupo si el punto está fuera de ella
    move.l  IDX_CABCOLA,%d4
    beq.s   10f
    movea.l %d4,%a2
    cmp.w   0x36(%a2),%d0
    blt.s   9f
    cmp.w   0x3A(%a2),%d0
    bgt.s   9f
    cmp.w   0x38(%a2),%d1
    blt.s   9f
    cmp.w   0x3C(%a2),%d1
    ble.s   10f
9:  movea.l %a2,%a1
10: movem.w 0x36(%a1),%d4-%d7
    movea.l IDX_CENT,%a1
    movea.l (%sp)+,%a2
    jmp     0x3126
19: movea.l (%sp)+,%a2
    movea.l SOMBRA+0xB4C,%a1
    bra     colision_lineal
idx_bandas:
    .word   IDX_BANDA, IDX_BANDA+IDX_B, IDX_BANDA+2*IDX_B, IDX_BANDA+3*IDX_B, IDX_BANDA+4*IDX_B, IDX_BANDA+5*IDX_B

colision_lineal:                            | el recorrido de siempre desde a1
    move.w  (%a1),%d4
1:  move.l  %a1,%d5
    cmp.w   0x36(%a1),%d0
    blt.s   2f
    cmp.w   0x3A(%a1),%d0
    bgt.s   2f
    cmp.w   0x38(%a1),%d1
    blt.s   2f
    cmp.w   0x3C(%a1),%d1
    bgt.s   2f
    cmpi.w  #0xB8,%d4
    bne.s   4f
    bra.s   3f
2:  cmpi.w  #0xB8,%d4
    bne.s   3f
    movea.l 0x5A(%a1),%a1
3:  movea.l 0x12(%a1),%a1
    move.w  (%a1),%d4
    bne.s   1b
    move.l  %a1,-(%sp)
    movea.l %d5,%a1
    movem.w 0x36(%a1),%d4-%d7
    movea.l (%sp)+,%a1
    jmp     0x3126
4:  movem.w 0x36(%a1),%d4-%d7
    jmp     0x3112

| Hace el índice de la lista que empieza en a1 (= $B4C). Deja IDX_N = IDX_UMBRAL+1, o -1 si no se puede. Cambia d4-d7.
| a0 y a2-a6 escriben en las 6 franjas; d3 cuenta registros entre comprobaciones de sitio, d4 = franjas del registro,
| d5 = lo que se apunta, d6 = último registro del grupo abierto (parte baja; 0 = ninguno), d7 = franjas de su cabecera.
idx_hacer:
    movem.l %d0-%d3/%a0-%a6,-(%sp)
    move.l  %a1,IDX_CABEZA
    clr.l   IDX_CABCOLA
    movea.w #IDX_BANDA,%a0
    movea.w #IDX_BANDA+IDX_B,%a2
    movea.w #IDX_BANDA+2*IDX_B,%a3
    movea.w #IDX_BANDA+3*IDX_B,%a4
    movea.w #IDX_BANDA+4*IDX_B,%a5
    movea.w #IDX_BANDA+5*IDX_B,%a6
    moveq   #0,%d6
    moveq   #7,%d3
idx_uno:
    move.w  (%a1),%d2
    beq     9f
    moveq   #0,%d4
    move.w  0x3C(%a1),%d0                   | y2
    bmi.s   2f
    move.w  0x38(%a1),%d1                   | y1
    cmpi.w  #192,%d1
    bge.s   2f
    cmpi.w  #191,%d0
    ble.s   11f
    move.w  #191,%d0
11: tst.w   %d1
    bpl.s   12f
    moveq   #0,%d1
12: andi.w  #0xE0,%d0                       | (y2 >> 5) * 8 + (y1 >> 5)
    lsr.w   #2,%d0
    lsr.w   #5,%d1
    or.w    %d1,%d0
    move.b  idx_masc(%pc,%d0.w),%d4
2:  move.w  %a1,%d5
    cmpi.w  #0xB8,%d2
    beq.s   5f
    tst.w   %d6
    bne.s   3f
    add.w   %d4,%d4                         | sin grupo: derecho a sus franjas
    add.w   %d4,%d4
    jmp     idx_salto(%pc,%d4.w)
idx_masc:                                   | franjas de b1 (columna) a b2 (fila)
    .byte   0x01,0x00,0x00,0x00,0x00,0x00,0x00,0x00
    .byte   0x03,0x02,0x00,0x00,0x00,0x00,0x00,0x00
    .byte   0x07,0x06,0x04,0x00,0x00,0x00,0x00,0x00
    .byte   0x0F,0x0E,0x0C,0x08,0x00,0x00,0x00,0x00
    .byte   0x1F,0x1E,0x1C,0x18,0x10,0x00,0x00,0x00
    .byte   0x3F,0x3E,0x3C,0x38,0x30,0x20,0x00,0x00
3:  and.b   %d7,%d4                         | miembro de un grupo
    bsr     idx_anadir
4:  cmp.w   %a1,%d6                         | ¿acaba aquí el grupo?
    bne     idx_sig
    move.b  %d7,%d4
    moveq   #1,%d5
    bsr     idx_anadir
    moveq   #0,%d6
    movea.l 0x12(%a1),%a1
    tst.w   (%a1)
    bne     idx_uno
    move.l  IDX_GRUPO,IDX_CABCOLA
    bra     10f
5:  tst.w   %d6                             | cabecera de grupo
    bne     8f
    move.l  %a1,IDX_GRUPO
    move.b  %d4,%d7
    addq.w  #1,%d5
    bsr     idx_anadir
    move.w  0x5C(%a1),%d6                   | parte baja de [+$5A]
    bra.s   4b
idx_salto:
    bra.w   idx_sig
    bra.w   .Li0_0
    bra.w   .Li1_1
    bra.w   .Li0_1
    bra.w   .Li2_2
    bra.w   idx_sig
    bra.w   .Li1_2
    bra.w   .Li0_2
    bra.w   .Li3_3
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   .Li2_3
    bra.w   idx_sig
    bra.w   .Li1_3
    bra.w   .Li0_3
    bra.w   .Li4_4
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   .Li3_4
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   .Li2_4
    bra.w   idx_sig
    bra.w   .Li1_4
    bra.w   .Li0_4
    bra.w   .Li5_5
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   .Li4_5
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   .Li3_5
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   idx_sig
    bra.w   .Li2_5
    bra.w   idx_sig
    bra.w   .Li1_5
    bra.w   .Li0_5
.Li0_0:
    move.w  %d5,(%a0)+
    bra     idx_sig
.Li0_1:
    move.w  %d5,(%a0)+
.Li1_1:
    move.w  %d5,(%a2)+
    bra     idx_sig
.Li0_2:
    move.w  %d5,(%a0)+
.Li1_2:
    move.w  %d5,(%a2)+
.Li2_2:
    move.w  %d5,(%a3)+
    bra     idx_sig
.Li0_3:
    move.w  %d5,(%a0)+
.Li1_3:
    move.w  %d5,(%a2)+
.Li2_3:
    move.w  %d5,(%a3)+
.Li3_3:
    move.w  %d5,(%a4)+
    bra     idx_sig
.Li0_4:
    move.w  %d5,(%a0)+
.Li1_4:
    move.w  %d5,(%a2)+
.Li2_4:
    move.w  %d5,(%a3)+
.Li3_4:
    move.w  %d5,(%a4)+
.Li4_4:
    move.w  %d5,(%a5)+
    bra     idx_sig
.Li0_5:
    move.w  %d5,(%a0)+
.Li1_5:
    move.w  %d5,(%a2)+
.Li2_5:
    move.w  %d5,(%a3)+
.Li3_5:
    move.w  %d5,(%a4)+
.Li4_5:
    move.w  %d5,(%a5)+
.Li5_5:
    move.w  %d5,(%a6)+
    bra     idx_sig
idx_sig:
    dbf     %d3,7f
    moveq   #7,%d3                          | cada 8 registros: ¿alguna franja casi llena?
    cmpa.w  #IDX_BANDA+0*IDX_B+IDX_TOPE,%a0
    bhs     8f
    cmpa.w  #IDX_BANDA+1*IDX_B+IDX_TOPE,%a2
    bhs     8f
    cmpa.w  #IDX_BANDA+2*IDX_B+IDX_TOPE,%a3
    bhs     8f
    cmpa.w  #IDX_BANDA+3*IDX_B+IDX_TOPE,%a4
    bhs     8f
    cmpa.w  #IDX_BANDA+4*IDX_B+IDX_TOPE,%a5
    bhs     8f
    cmpa.w  #IDX_BANDA+5*IDX_B+IDX_TOPE,%a6
    bhs     8f
7:  movea.l 0x12(%a1),%a1
    bra     idx_uno
8:  move.w  #-1,IDX_N                       | grupo dentro de grupo, o no cabe
    bra.s   15f
9:  tst.w   %d6
    beq.s   10f
    move.l  IDX_GRUPO,IDX_CABCOLA
10: move.l  %a1,IDX_CENT
    move.l  0xE(%a1),IDX_COLA
    clr.w   (%a0)
    clr.w   (%a2)
    clr.w   (%a3)
    clr.w   (%a4)
    clr.w   (%a5)
    clr.w   (%a6)
    move.w  #IDX_UMBRAL+1,IDX_N
15: movem.l (%sp)+,%d0-%d3/%a0-%a6
    movea.l IDX_CABEZA,%a1
    rts

| Apunta d5 en las franjas de los bits de d4 (lo gasta) si queda sitio.
    .macro IDX_UNA reg, n
    lsr.b   #1,%d4
    bcc.s   .Lan\n
    cmpa.w  #IDX_BANDA+\n*IDX_B+IDX_B-2,\reg
    bhs.s   .Lan\n
    move.w  %d5,(\reg)+
.Lan\n:
    .endm
idx_anadir:
    IDX_UNA %a0, 0
    IDX_UNA %a2, 1
    IDX_UNA %a3, 2
    IDX_UNA %a4, 3
    IDX_UNA %a5, 4
    IDX_UNA %a6, 5
    rts

.ifdef DEPURAR
| Lo que costaba el recorrido original desde a1 (se lo cobra el banco al juego). Ciclos por registro (movem.w 32):
| fuera en la comparación i 98 + 12 i (+ 14 si es $B8), dentro y $B8 144, dentro 116 (hasta $3112), registro 0 18
| (hasta $3126). El tst, el beq y el movem.w del primero los cobran el juego y el gancho.
    .macro COBRA n, sigue
    addi.w  #\n,%d7
    .ifnb \sigue
    bra.s   \sigue
    .endif
    .endm
cobro_colision:
    move.l  %a1,-(%sp)
    moveq   #-48,%d7
1:  cmp.w   0x36(%a1),%d0
    blt.s   5f
    cmp.w   0x3A(%a1),%d0
    bgt.s   6f
    cmp.w   0x38(%a1),%d1
    blt.s   7f
    cmp.w   0x3C(%a1),%d1
    bgt.s   8f
    cmpi.w  #0xB8,(%a1)
    bne.s   4f
    COBRA   144
    bra.s   3f
5:  COBRA   110, 2f
6:  COBRA   122, 2f
7:  COBRA   134, 2f
8:  COBRA   146
2:  cmpi.w  #0xB8,(%a1)
    bne.s   3f
    COBRA   14
    movea.l 0x5A(%a1),%a1
3:  movea.l 0x12(%a1),%a1
    tst.w   (%a1)
    bne.s   1b
    COBRA   18
    bra.s   9f
4:  COBRA   116
9:  move.w  %d7,0xA1FF08
    movea.l (%sp)+,%a1
    rts
.endif
.endif

eng_bob_detras_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    moveq   #2,%d0
    move.l  %d0,-(%sp)
    move.l  %a0,-(%sp)
    jsr     escena_bob
    addq.l  #8,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    move.w  0x20(%a0),%d0
    rts

| Bloques de tiles de los objetos (las entradas $E8A/$E96 de la tabla de rutinas; el mapa entra directo por $18A0):
| a1 = números de tile, d0 + 1 columnas, d1 + 1 filas, d2 = y, d3 = x / 2. Se apuntan y se vuelve: $18B6 y $1BD0 solo
| escriben registros del blitter.
eng_tiles_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     0.w
    bsr.s   eng_tiles_apuntar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef EXACTO
    jmp     0x18B6
.endif
    rts

eng_tiles_destello_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     1.w
    bsr.s   eng_tiles_apuntar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef EXACTO
    jmp     0x1BD0
.endif
    rts

| (en la pila: vuelta, modo, d0, d1, a0, a1 guardados)
eng_tiles_apuntar:
    move.l  4(%sp),-(%sp)               | modo
    move.l  %d3,-(%sp)
    move.l  %d2,-(%sp)
    move.l  %d1,-(%sp)
    move.l  %d0,-(%sp)
    move.l  %a1,-(%sp)
    jsr     escena_tiles
    lea     24(%sp),%sp
    move.l  (%sp)+,(%sp)                | quita el modo: la vuelta queda donde estaba
    rts


| Copia del mapa (a0) para el segundo jugador: el juego la hace igual; antes, el controlador suelta ese sitio (con un
| jugador nadie la lee después y es la zona de las escenas).
| Los dos bucles del juego los hace escena.c y se sigue detrás de ellos (d0, d1, a0 y a1 no se usan después).
eng_copia_mapa_c:
    jsr     escena_copia_mapa
.ifdef DEPURAR
    move.w  #45000,0xA1FF08             | lo que tardaba el juego: 3000 veces 30 ciclos
    move.w  #45000,0xA1FF08
.endif
    move.l  #0x6FAA,(%sp)
    rts
eng_cambia_mapa_c:
    jsr     escena_cambia_mapa
.ifdef DEPURAR
    move.w  #54000,0xA1FF08             | 3000 veces 54
    move.w  #54000,0xA1FF08
    move.w  #54000,0xA1FF08
.endif
    move.l  #0x6EB8,(%sp)
    rts

| Rutinas del marcador: apuntan las columnas (celdas de 8 píxeles) que escribe cada una, bit c de marcador_celdas (0-31)
| o c-32 de marcador_celdas_b (un byte); al acabar el paso (escena_lista) pasan al vblank, que las convierte.
eng_marcador_energia_c:                 | $16C6, si hay que dibujar la barra (39 píxeles desde x=91 o x=190)
    sf      SOMBRA+0xA6B                | (después, la rutina carga d0-d4, a0 y a1)
    moveq   #0,%d0
    move.w  SOMBRA+0xCC6,%d0            | píxeles encendidos: solo cambian los que van de lo que había a esto
    cmpi.w  #39,%d0
    bls.s   1f
    moveq   #39,%d0
1:  moveq   #0,%d1
    move.b  marcador_barra,%d1          | lo que había (+$80, la del jugador 2)
    moveq   #91,%d3
    move.b  %d0,%d2
    tst.w   SOMBRA+0x428
    beq.s   2f
    move.w  #190,%d3
    tas     %d2
2:  move.b  %d2,marcador_barra
    eor.b   %d1,%d2
    beq.s   7f                          | igual
    bmi.s   5f                          | la del otro jugador
    andi.w  #0x7F,%d1
    cmpi.w  #39,%d1
    bhi.s   5f                          | $7F o $FF: no se sabe lo que hay
    move.w  %d0,-(%sp)
    cmp.w   %d1,%d0                     | N = 1: se apagan
    scs     %d4
    bcc.s   3f
    exg     %d0,%d1
3:  subq.w  #1,%d0                      | de d1 a d0
.ifndef EXACTO
    bsr     barra_columnas              | se dibujan aquí, y la rutina no hace falta
    move.w  (%sp)+,%d4
    addq.l  #4,%sp
    bra.s   6f
.else
    addq.l  #2,%sp
    bra.s   6f
.endif
5:  moveq   #0,%d1
    moveq   #38,%d0
6:  add.w   %d3,%d1
    add.w   %d3,%d0
    lsr.w   #3,%d1
    lsr.w   #3,%d0
    moveq   #0,%d4
4:  bset    %d1,%d4                     | columnas 11-16 o 23-28
    addq.w  #1,%d1
    cmp.w   %d0,%d1
    bls.s   4b
    or.l    %d4,marcador_celdas
    rts
.ifdef EXACTO
7:  rts
.else
7:  move.w  %d0,%d4
    bsr     barra_cobro
    addq.l  #4,%sp                      | ya está dibujada: a quien llamó a $16BE
    rts
| Las columnas d1-d0 de la barra (desde el píxel d3), encendidas (d4 = 0) o apagadas ($FF), en el búfer del marcador, y lo
| que costaba la rutina entera con (2)(sp) + 4 píxeles encendidos. Conserva d0, d1 y d3.
barra_columnas:
    movem.l %d0-%d3,-(%sp)
    add.w   %d3,%d1
    add.w   %d3,%d0
    sub.w   %d1,%d0                     | columnas - 1
    move.w  %d1,%d2
    lsr.w   #4,%d2
    add.w   %d2,%d2
    lea     BARRA_RAM-10,%a0            | (la del jugador 1 empieza en la columna de 16 píxeles 5)
    adda.w  %d2,%a0
    not.w   %d1
    andi.w  #15,%d1
    moveq   #0,%d2
    bset    %d1,%d2
1:  move.w  %d2,%d3
    not.w   %d3
    tst.b   %d4
    bne.s   3f
    .irp y, 0, 160, 320
    and.w   %d3,\y(%a0)
    or.w    %d2,\y+40(%a0)
    or.w    %d2,\y+80(%a0)
    or.w    %d2,\y+120(%a0)
    .endr
    bra.s   4f
3:  .irp y, 0, 160, 320
    and.w   %d3,\y(%a0)
    and.w   %d3,\y+40(%a0)
    and.w   %d3,\y+80(%a0)
    and.w   %d3,\y+120(%a0)
    .endr
4:  ror.w   #1,%d2
    bcc.s   5f
    addq.l  #2,%a0
5:  dbf     %d0,1b
    movem.l (%sp)+,%d0-%d3
    move.w  4(%sp),%d4
barra_cobro:                            | d4 = píxeles encendidos
.ifdef DEPURAR
cobro_barra:
    move.l  %d4,-(%sp)
    mulu.w  #12,%d4
    addi.w  #21980+88,%d4
    cmpi.w  #39,SOMBRA+0xCC6
    ble.s   1f
    addq.w  #2,%d4
1:  tst.w   SOMBRA+0x428
    beq.s   2f
    addi.w  #30,%d4
2:  move.w  %d4,0xA1FF08
    move.l  (%sp)+,%d4
sigue_barra:
.endif
    rts
.endif
eng_marcador_iconos_c:                  | $176E: columna 17 o 22
    tst.w   SOMBRA+0x428
    bne.s   1f
    ori.l   #0x00020000,marcador_celdas
    bra.s   2f
1:  ori.l   #0x00400000,marcador_celdas
2:  move.w  SOMBRA+0xCCA,%d0
    rts
eng_marcador_cifra_c:                   | $67D2: a1 = la cifra en la línea 192 (d0 y d1 se cargan después)
    move.l  %a1,%d0
    subi.l  #MARCADOR_RAM,%d0           | columna 0-39
    moveq   #0,%d1
    cmpi.w  #32,%d0
    bcc.s   1f
    bset    %d0,%d1
    or.l    %d1,marcador_celdas
    bra.s   2f
1:  bset    %d0,%d1                     | bit módulo 32: columnas 32-39 en el byte de marcador_celdas_b
    or.b    %d1,marcador_celdas_b
2:  rts
eng_marcador_inicio_c:                  | todo
    ori.w   #0x03FF,marcador_grupos
    move.b  #2,marcador_sucio
    st      marcador_barra
    tst.w   SOMBRA+0x428
    rts

| ---- pantallas fuera del juego (menu.c): se apunta lo que se dibuja y el juego sigue con su rutina -------------
| Con --exacto y con --depurar (que mide con el tiempo del original) las rutinas del juego se hacen enteras; en la ROM
| normal, las que solo dibujan (borrar, copiar el logotipo, reducirlo) se saltan.
.ifdef EXACTO
    .set MENU_ORIGINAL, 1
.endif
.ifdef DEPURAR
    .set MENU_ORIGINAL, 1
.endif
| $7EB6 borra la pantalla oculta. Sin --exacto no se borra (en la consola no hay pantalla): se dejan los registros como
| los deja el borrado (a0 = pantalla, d0-d6 y a1 = 0, d7.w = -1).
eng_menu_borrar_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     menu_borrar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    movea.l SOMBRA+0x406,%a0
.ifndef MENU_ORIGINAL
    moveq   #0,%d0
    moveq   #0,%d1
    moveq   #0,%d2
    moveq   #0,%d3
    moveq   #0,%d4
    moveq   #0,%d5
    moveq   #0,%d6
    move.w  #-1,%d7
    suba.l  %a1,%a1
    addq.l  #4,%sp                      | sin la vuelta a $7EBA
.endif
    rts

| $7DE6: el logotipo entero (sin --exacto no se copia: quien llama a $7DE2 no usa lo que deja la copia).
eng_menu_logo_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     16
    jsr     menu_logo
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    movea.l SOMBRA+0x406,%a0
.ifndef MENU_ORIGINAL
    addq.l  #4,%sp
.endif
    rts

| $80A6 (en $8092, imagen a0 reducida; d2-d3 tamaño, d0-d1 ya son la esquina en pantalla). Se engancha aquí y no en el
| muls del principio: el muls tarda según el dato y el banco no podría devolverlo al ciclo. Sin --exacto no se dibuja.
eng_menu_imagen_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %d3,-(%sp)
    move.l  %d2,-(%sp)
    move.l  %d1,-(%sp)
    move.l  %d0,-(%sp)
    move.l  %a0,-(%sp)
    jsr     menu_reducida
    lea     20(%sp),%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef MENU_ORIGINAL
    movea.l SOMBRA+0x406,%a1
.else
    addq.l  #4,%sp
.endif
    rts

| $7F12: línea a1 entera. La rutina sigue (deja a1 en el carácter 21 y otros registros que se usan después).
eng_menu_texto_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %a1,-(%sp)
    jsr     menu_texto
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    movea.l SOMBRA+0x406,%a0
    rts

| $85A4: estrella en (d0, d1), profundidad d2; la rutina sigue.
eng_menu_punto_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %d2,-(%sp)
    move.l  %d1,-(%sp)
    move.l  %d0,-(%sp)
    jsr     menu_punto
    lea     12(%sp),%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    movea.l SOMBRA+0x406,%a1
    rts

| $8FB0: copia de la pantalla a1 en la a0.
eng_menu_copiar_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %a1,-(%sp)
    move.l  %a0,-(%sp)
    jsr     menu_copiar
    addq.l  #8,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    move.w  #0x1F3F,%d0
    rts

| Enganches de 6 bytes (jsr abs.l directo aquí).
| $6BD2 lea $4C700,a0: borra las dos pantallas.
eng_menu_borrar_dos_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     menu_borrar_dos
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    lea     0x4C700,%a0
    rts

| $7F64 cmpi.w #16,$7DDA: línea a1 reducida (con 16, la rutina salta a $7F12, que la apunta entera).
eng_menu_zoom_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %a1,-(%sp)
    jsr     menu_texto_zoom
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    movea.w 0x7F76.w,%a0                | (a0 lo carga después la rutina, o $7F12)
    cmpi.w  #16,(%a0)
    rts

| $8B6A lea $B666,a3: fila a0 de 15 caracteres de 16x16 en la posición a1.
eng_menu_fila16_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %a1,-(%sp)
    move.l  %a0,-(%sp)
    jsr     menu_fila16
    addq.l  #8,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    lea     0xB666,%a3
    rts

| ---- la tienda (tienda.c) ---------------------------------------------------------------------------------------
| Se apunta lo que dibuja y se salta su dibujo en la pantalla del Amiga, que aquí no existe (solo el ruido de las 20
| casillas y las tiras de la cara eran más de la mitad de cada paso). Se queda lo que cambia algo más: la tirada de azar
| del ruido ($1F50) y el avance del cursor del texto ($4F6). Con EXACTO o DEPURAR sigue todo, para que el juego cueste
| lo mismo que en el Amiga.
    .set    T6, TIENDA_ROM - 0x54E00    | dirección del Amiga + T6 = dirección en la ROM
.ifndef EXACTO
.ifndef DEPURAR
    .set    TIENDA_CORTA, 1
.endif
.endif
eng_tienda_entrar_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     tienda_entrar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    addi.l  #0x54E42-0x54E36,(%sp)      | sin borrar la pantalla
.endif
    movea.l SOMBRA+0x406,%a0
    rts
eng_tienda_hecho_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     tienda_inicio_hecho
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    addi.l  #0x54EC8-0x54EBA,(%sp)      | sin copiarla en la otra
.endif
    movea.l SOMBRA+0x406,%a0
    rts
eng_tienda_marco_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     tienda_marco
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    addq.l  #4,%sp
    rts
.endif
    movea.l SOMBRA+0x406,%a0
    rts
eng_tienda_vaciar_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     tienda_vaciar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    addq.l  #4,%sp
    rts
.endif
    movea.l SOMBRA+0x406,%a0
    rts
eng_tienda_cifras_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     tienda_cifras
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    addq.l  #4,%sp
    rts
.endif
    move.l  SOMBRA+0xC9A,%d0
    rts
eng_tienda_ruido_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %a1,-(%sp)
    jsr     tienda_ruido
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    addq.l  #4,%sp
    jmp     0x1F50                      | el número al azar que gastaba el ruido
.endif
    move.w  2(%a1),%d0
    rts
| (en lugar del bsr: la vuelta ya está en la pila; se sigue en la rutina del juego)
eng_tienda_tira_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %d0,-(%sp)
    move.l  %a1,-(%sp)
    move.l  %a0,-(%sp)
    jsr     tienda_tira
    lea     12(%sp),%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    rts
.endif
    jmp     T6+0x56912
eng_tienda_negro_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %d0,-(%sp)
    move.l  %a1,-(%sp)
    jsr     tienda_negro
    addq.l  #8,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    mulu.w  #160,%d0                    | a1 queda en la línea de después (la persiana del panel va detrás)
    adda.l  %d0,%a1
    rts
.endif
    jmp     T6+0x553F2
| $56D94 lea $4C700,a0 (6 bytes): la letra d0
eng_tienda_letra_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %d0,-(%sp)
    jsr     tienda_letra
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifdef TIENDA_CORTA
    move.l  #T6+0x56E3E,(%sp)           | addq.w #1,$4F6; rts
.endif
    lea     0x4C700,%a0
    rts

| ---- cuerpo de los rayos anchos ($64A0) ---------------------------------------------------------------------------
| $6522 (6 bytes: add.w d1,d1; movea.l $406.w,a0), con d0 = x del cuerpo y d1 = su línea de abajo; en la pila, la vuelta
| a $64B0 y el registro del objeto (+$28 largo, +$42 ancho). El cuerpo se apunta como trozos (escena.c); el bucle que lo
| escribía en la pantalla del Amiga se salta (con EXACTO o DEPURAR sigue, para que el juego cueste lo mismo).
eng_rayo_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %d1,-(%sp)
    move.l  %d0,-(%sp)
    move.l  32(%sp),-(%sp)              | el registro (8 de la pila al entrar + 16 de movem + 8 de los dos de arriba)
    jsr     rayo_cuerpo
    lea     12(%sp),%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifndef EXACTO
.ifndef DEPURAR
    addq.l  #4,%sp                      | sin la vuelta a $6528: a $64B0, que saca a0 y vuelve
    rts
.endif
.endif
    add.w   %d1,%d1
    movea.l SOMBRA+0x406,%a0
    rts

| $56A5E (movea.l $406.w,a1) del módulo del nivel 5, con a0 = el objeto (+$20 x, +$24 línea de arriba, +$28 largo): su
| cuerpo se apunta como trozos y, sin EXACTO ni DEPURAR, se vuelve sin el bucle que lo escribía (lo que queda de la
| rutina, hasta su rts en $56B2A, no deja nada que se use).
eng_rayo_bajo_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %a0,-(%sp)
    jsr     rayo_bajo
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
.ifndef EXACTO
.ifndef DEPURAR
    addq.l  #4,%sp
    rts
.endif
.endif
    movea.l SOMBRA+0x406,%a1
    rts

| $233A mueve y pinta las 48 estrellas de un punto: se dice a la escena que las lleva (escena.c, las hace el VDP) y se
| vuelve a quien la llamó. Con EXACTO o DEPURAR el enganche va en $2346 (movea.l $406.w,a1) y el juego hace lo suyo.
eng_estrellas_c:
    st      estrellas_hay
.ifndef EXACTO
.ifndef DEPURAR
    addq.l  #4,%sp
    rts
.endif
.endif
    movea.l SOMBRA+0x406,%a1
    rts

| ---------------------------------------------------------------------------------------------------------------
| Escrituras del juego a DMACON ($DFF096): las 14 del motor de sonido residente y las 8 del reproductor de la tienda
| (módulo 6), "move.w dN,$DFF096" (6 bytes) o "move.w #v,$DFF096" (8: el jsr y un nop). Se hace la misma escritura y
| se avisa al sonido (sonido_dmacon) con las interrupciones cortadas: también se hacen fuera de la VBL (al parar la
| música). Al volver, las banderas como las dejaba el move.w.
    .macro  ENG_DMACON nombre, fuente
    .globl  \nombre
\nombre:
    move.w  \fuente,HW_BASE+0x096
    move.w  %sr,-(%sp)
    ori.w   #0x0700,%sr
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    moveq   #0,%d0
    move.w  HW_BASE+0x096,%d0
    move.l  %d0,-(%sp)
    jsr     sonido_dmacon
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    move.w  (%sp)+,%sr
    tst.w   HW_BASE+0x096
    rts
    .endm
    ENG_DMACON eng_dmacon_d1_c, %d1
    ENG_DMACON eng_dmacon_d2_c, %d2
    ENG_DMACON eng_dmacon_f_c, #0x000F
    ENG_DMACON eng_dmacon_2f_c, #0x002F

| Música grabada (construir.py --mp3, musica.c): music_init ($19F9E) y music_stop ($19FBA) empiezan por
| "movem.l ...,-(sp); bsr ...", 8 bytes que se cambian por "jmp eng_musica_X_c; nop". Se avisa a musica.c con la
| vuelta de quien llama y se hace lo que se quitó.
    .ifdef  MUSICA
    .section .text
    .globl  eng_musica_ini_c, eng_musica_fin_c
eng_musica_ini_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  16(%sp),-(%sp)          | la vuelta de quien llama a music_init
    jsr     musica_inicio
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    .word   0x48E7, 0xF1FE          | movem.l d0/d3-d7/a0-a6,-(sp)
    jsr     0x19FFC
    jmp     0x19FA6
eng_musica_fin_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  16(%sp),-(%sp)          | la vuelta de quien llama a music_stop
    jsr     musica_fin
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    .word   0x48E7, 0x0010          | movem.l a3,-(sp)
    jsr     0x1A09A
    jmp     0x19FC2

| Efectos de sonido con el FM (efectos.c): la VBL del juego lee las órdenes de $414 (AUD2) y $418 (AUD1) en $2170 y
| $2186 (move.w $41X.w,d0; bmi): se apuntan (-1 = ninguna) y quedan N y Z como con el move.w.
    .section .text.enganches,"ax"
    .globl  eng_efecto_aud2, eng_efecto_aud1
eng_efecto_aud2: jmp eng_efecto_aud2_c  | $2170 move.w $414,d0
eng_efecto_aud1: jmp eng_efecto_aud1_c  | $2186 move.w $418,d0
    .section .text
| La tienda ($647A6 órdenes, $6478A parar; construir.py los cambia por saltos aquí, y la rutina de cada VBL, $6477C, por
| un rts): sus muestras van al DAC (musica.c), así que de su controlador de Paula no se hace nada.
    .globl  eng_tienda_orden_c, eng_tienda_callar_c
eng_tienda_orden_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    move.l  %d0,-(%sp)
    jsr     tienda_orden
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    rts
eng_tienda_callar_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     tienda_callar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    rts
eng_efecto_aud2_c:
    move.w  SOMBRA+0x414,%d0
    move.w  %d0,HW_BASE+0x1DA       | EF.orden[1]
    rts
eng_efecto_aud1_c:
    move.w  SOMBRA+0x418,%d0
    move.w  %d0,HW_BASE+0x1D8       | EF.orden[0]
    rts
    .endif
