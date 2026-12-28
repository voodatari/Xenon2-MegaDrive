| SPDX-License-Identifier: GPL-3.0-or-later
| La intro del disco 1 (gen/intro.py, port/intro.c): entrada desde el arranque, interrupción de imagen mientras dura y
| las rutinas de la intro que dibujaban en la pantalla del Amiga (su código, movido a la ROM, salta aquí con jmp; se
| vuelve con rts a quien la llamó). Se guardan todos los registros: la intro no espera nada de ellos.

    .include "juego.inc"

    .set    INTRO_RAM, 0xFF0000     | intro.c: IntroRam (+0: la pila del arranque)
    .set    INTRO_PILA, 0xFF8000    | pila de la intro (hacia abajo)
    .set    INTRO_PILA_INT, 0xFF7C00 | pila de la interrupción de imagen mientras dura la intro

    .section .text
    .globl  intro_correr, int_intro
    .globl  intro_e_cambio, intro_e_entero, intro_e_entero4, intro_e_zoom, intro_e_borrar, intro_e_texto
    .globl  intro_e_musica, intro_e_nada, intro_e_salir

| Desde el arranque (interrupciones cortadas, VDP y sonido listos). d0 = 1 si ha habido intro (la RAM del juego hay
| que dejarla otra vez como al arrancar), 0 si no.
intro_correr:
    moveq   #0,%d0
    tst.w   intro_ntabla
    beq.s   9f
    movem.l %d2-%d7/%a2-%a6,-(%sp)
    move.l  %sp,INTRO_RAM
    lea     INTRO_PILA,%sp
    jsr     intro_preparar          | d0 = entrada de la intro en la ROM
    movea.l %d0,%a0
    move.w  #0x2000,%sr
    jmp     (%a0)
| La intro se va al juego ($64194) o se ha saltado: se vuelve al arranque.
intro_e_salir:
    lea     INTRO_PILA,%sp
    jsr     intro_terminar          | espera a que se suelte el botón; deja la paleta a negro
    move.w  #0x2700,%sr
    clr.b   intro_activa
    movea.l INTRO_RAM,%sp
    movem.l (%sp)+,%d2-%d7/%a2-%a6
    moveq   #1,%d0
9:  rts

| Interrupción de imagen mientras dura la intro (arranque.s salta aquí si intro_activa).
int_intro:
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    move.l  62(%sp),%d0             | PC interrumpido (tras los 60 bytes de registros y el SR)
    move.l  %sp,%a5
    lea     INTRO_PILA_INT,%sp
    move.l  %d0,-(%sp)
    jsr     intro_imagen
    movea.l %a5,%sp
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    .ifdef  MUSICA
    sf      HW_BASE+0x1A6           | EN_IMAGEN (vdp.h)
    .endif
    rte

| Llamada a la rutina en C f(a0, d0, d1, d2, d3) con todos los registros guardados.
    .macro  LLAMAR f
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    move.l  %d3,-(%sp)
    move.l  %d2,-(%sp)
    move.l  %d1,-(%sp)
    move.l  %d0,-(%sp)
    move.l  %a0,-(%sp)
    jsr     \f
    lea     20(%sp),%sp
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    rts
    .endm

intro_e_cambio:                     | $C80: espera y cambio de pantallas (d0 = 1: se salta la intro)
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    jsr     intro_cambio
    tst.l   %d0
    bne.s   intro_e_salir
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    rts
intro_e_entero:  LLAMAR intro_entero    | $CD4: logotipo entero (a0 = su versión de 2 planos)
intro_e_entero4: LLAMAR intro_entero4   | $CE2: imagen entera de 4 planos
intro_e_zoom:    LLAMAR intro_zoom      | $D1A: imagen reducida (tamaño en $C3C)
intro_e_borrar:  LLAMAR intro_borrar    | $E6C: borrar la pantalla de atrás
intro_e_musica:  LLAMAR intro_musica    | $B010: empieza la música
intro_e_texto:                      | $F56: línea de letras (a0 texto, a3 dónde)
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    move.l  %a3,-(%sp)
    move.l  %a0,-(%sp)
    jsr     intro_texto
    addq.l  #8,%sp
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    rts
intro_e_nada:                       | $B01E / $B02C: la música sigue (la del título continúa la misma canción)
    rts
