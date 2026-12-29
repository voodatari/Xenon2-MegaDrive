| SPDX-License-Identifier: GPL-3.0-or-later
| Las 48 estrellas de un punto del juego ($233A) en los últimos sprites de la tabla (escena.c, "estrellas de un punto").
| void estrellas_avanzar(uint32_t* p, int n): n estrellas (n >= 1) desde p (+0 velocidad, +4 posición: líneas del VDP
| en 16.16, 128 a 319) avanzan una imagen y su y va al puerto de datos del VDP, que ya apunta a la y del primer sprite
| y avanza de 8 en 8. Todas van hacia el mismo lado: el signo de la primera dice por dónde dan la vuelta.
    .section .text
    .globl  estrellas_avanzar
estrellas_avanzar:
    movea.l 4(%sp),%a0
    move.w  10(%sp),%d1
    move.l  %d2,-(%sp)
    lea     0xC00000,%a1
    subq.w  #1,%d1
    tst.w   (%a0)
    bmi.s   5f
    move.l  #320*65536,%d2
1:  move.l  (%a0)+,%d0
    add.l   (%a0),%d0
    cmp.l   %d2,%d0
    bcc.s   3f
2:  move.l  %d0,(%a0)+
    swap    %d0
    move.w  %d0,(%a1)
    dbf     %d1,1b
    move.l  (%sp)+,%d2
    rts
3:  subi.l  #192*65536,%d0
    bra.s   2b
5:  move.l  #128*65536,%d2
6:  move.l  (%a0)+,%d0
    add.l   (%a0),%d0
    cmp.l   %d2,%d0
    bcs.s   8f
7:  move.l  %d0,(%a0)+
    swap    %d0
    move.w  %d0,(%a1)
    dbf     %d1,6b
    move.l  (%sp)+,%d2
    rts
8:  addi.l  #192*65536,%d0
    bra.s   7b
