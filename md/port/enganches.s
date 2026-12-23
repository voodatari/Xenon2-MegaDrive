| SPDX-License-Identifier: GPL-3.0-or-later
| Enganches en las rutinas de dibujo del juego. construir.py cambia una instrucción del juego por "jsr eng_X" (del
| mismo tamaño: jsr abs.w de 4 bytes o jsr abs.l de 6) y apunta en ganchos.txt lo que costaba la instrucción original
| (el banco de pruebas se lo cobra al juego y no cuenta el resto, así la lógica sigue al ciclo con el Amiga).
| Cada enganche avisa al controlador (C) guardando lo que este pueda tocar, hace la instrucción que se quitó y vuelve.
|
| Los trampolines están en $200-$3FF (alcanzables con direcciones cortas); el código, en la ROM del controlador.

    .include "juego.inc"

    .section .text.enganches,"ax"
    .globl  eng_marco, eng_cambio, eng_panel
eng_marco:  jmp     eng_marco_c         | $17D6 movea.l [cabecera+0],a0: empieza el dibujo de un paso
eng_cambio: jmp     eng_cambio_c        | $205E move.l $406,d0: cambio de pantallas (tras la espera del haz)
eng_panel:  jmp     eng_panel_c         | $6C16 lea $19A9E,a2: fondo del marcador tras borrar las pantallas
    .globl  eng_grafico, eng_grafico_destello, eng_bob_detras
eng_grafico: jmp    eng_grafico_c       | $129A bsr $107E: dibuja el gráfico a0 en d0, d1
eng_grafico_destello: jmp eng_grafico_destello_c  | $137C lo mismo, en blanco
eng_bob_detras: jmp eng_bob_detras_c    | $1438 move.w $20(a0),d0: el objeto a0, detrás del decorado
    .globl  eng_marcador_energia, eng_marcador_iconos, eng_marcador_puntos, eng_marcador_inicio
eng_marcador_energia: jmp eng_marcador_energia_c  | $16BE tst.b $A6B
eng_marcador_iconos: jmp eng_marcador_iconos_c    | $176E move.w $CCA,d0
eng_marcador_puntos: jmp eng_marcador_puntos_c    | $6766 move.l $C92,d0
eng_marcador_inicio: jmp eng_marcador_inicio_c    | $668C tst.w $428
    .globl  eng_tiles, eng_tiles_destello
eng_tiles:  jmp     eng_tiles_c         | $E8A jmp $18B6: bloque de tiles de un objeto (a1 tiles, d0-d3)
eng_tiles_destello: jmp eng_tiles_destello_c  | $E96 jmp $1BD0: lo mismo, en blanco

    .section .text
eng_marco_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     escena_empezar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    movea.l CABECERA_RAM,%a0
    rts

eng_cambio_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    jsr     escena_lista
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    move.l  SOMBRA+0x406,%d0
    rts

| El fondo del marcador se pinta en las dos pantallas con los punteros que deja el borrado (líneas 192 de cada una):
| aquí los dos van al búfer del marcador (la reubicación lleva ahí las líneas 192-199 de ambas).
eng_panel_c:
    lea     MARCADOR_RAM,%a0
    movea.l %a0,%a1
    lea     0x19A9E,%a2
    rts

| Gráficos y objetos: se apuntan y la rutina del juego sigue igual (su blitter no existe en la consola).
eng_grafico_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     0.w
    bra.s   1f
eng_grafico_destello_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     1.w
1:  move.l  %d1,-(%sp)
    move.l  %d0,-(%sp)
    move.l  %a0,-(%sp)
    jsr     escena_grafico
    lea     16(%sp),%sp
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    jmp     0x107E                      | el bsr que se quitó (vuelve a la instrucción siguiente)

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
| a1 = números de tile, d0 + 1 columnas, d1 + 1 filas, d2 = y, d3 = x / 2. Se apuntan y sigue la rutina del juego.
eng_tiles_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     0.w
    bsr.s   eng_tiles_apuntar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    jmp     0x18B6

eng_tiles_destello_c:
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    pea     1.w
    bsr.s   eng_tiles_apuntar
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    jmp     0x1BD0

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

| Rutinas del marcador: el vblank lo vuelve a mirar en las dos imágenes siguientes (escena_cada_imagen).
eng_marcador_energia_c:
    move.b  #2,marcador_sucio
    tst.b   SOMBRA+0xA6B
    rts
eng_marcador_iconos_c:
    move.b  #2,marcador_sucio
    move.w  SOMBRA+0xCCA,%d0
    rts
eng_marcador_puntos_c:
    move.b  #2,marcador_sucio
    move.l  SOMBRA+0xC92,%d0
    rts
eng_marcador_inicio_c:
    move.b  #2,marcador_sucio
    tst.w   SOMBRA+0x428
    rts
