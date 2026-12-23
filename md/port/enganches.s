| SPDX-License-Identifier: GPL-3.0-or-later
| Enganches en las rutinas de dibujo del juego. construir.py cambia una instrucción del juego por "jsr eng_X" (del
| mismo tamaño: jsr abs.w de 4 bytes o jsr abs.l de 6) y apunta en ganchos.txt lo que costaba la instrucción original
| (el banco de pruebas se lo cobra al juego y no cuenta el resto, así la lógica sigue al ciclo con el Amiga).
| Cada enganche avisa al controlador (C) guardando lo que este pueda tocar, hace la instrucción que se quitó y vuelve.
|
| Los trampolines están en $200-$3FF (alcanzables con direcciones cortas); el código, en la ROM del controlador.

    .include "juego.inc"

    .section .text.enganches,"ax"
    .globl  eng_marco, eng_cambio
eng_marco:  jmp     eng_marco_c         | $17D6 movea.l [cabecera+0],a0: empieza el dibujo de un paso
eng_cambio: jmp     eng_cambio_c        | $205E move.l $406,d0: cambio de pantallas (tras la espera del haz)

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
