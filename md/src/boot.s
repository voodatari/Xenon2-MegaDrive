| Arranque de la Mega Drive: vectores, cabecera, TMSS, Z80 parado, RAM a cero, .data copiada y salto a main().
| Sintaxis de GNU as para m68k (registros con %).

    .section .text.vectors,"ax"
    .globl _start
vectors:
    .long   0x01000000              | pila inicial: tope de la RAM ($FFFFFF + 1)
    .long   _start
    .rept   26                      | vectores 2-27: errores, spurious, IRQ 1-3
    .long   exc_default
    .endr
    .long   hint_handler            | 28: IRQ 4 = interrupción de línea (HInt)
    .long   exc_default             | 29: IRQ 5
    .long   vint_handler            | 30: IRQ 6 = vblank (VInt)
    .long   exc_default             | 31: IRQ 7
    .rept   32                      | 32-63: TRAP y reservados
    .long   exc_default
    .endr

    .section .text.header,"ax"
header:
    .ascii  "SEGA MEGA DRIVE "                                  | 16
    .ascii  "(C)VOOD 2026.DEC"                                  | 16
    .ascii  "X2MD ESQUELETO                                  "  | 48
    .ascii  "X2MD ESQUELETO                                  "  | 48
    .ascii  "GM 00000000-00"                                    | 14
    .word   0                                                   | suma de control (la pone build.py)
    .ascii  "J               "                                  | 16
    .long   0, __rom_end - 1                                    | ROM
    .long   0x00FF0000, 0x00FFFFFF                              | RAM
    .ascii  "            "                                      | 12: sin SRAM
    .ascii  "            "                                      | 12: módem
    .ascii  "                                        "          | 40: notas
    .ascii  "JUE             "                                  | 16: regiones

    .section .text.boot,"ax"
_start:
    move.w  #0x2700,%sr
    move.b  0xA10001,%d0            | versión del hardware: si no es 0 hay TMSS
    andi.b  #0x0F,%d0
    beq.s   1f
    move.l  #0x53454741,0xA14000    | 'SEGA'
1:
    move.w  #0x0100,0xA11100        | pedir el bus del Z80
    move.w  #0x0100,0xA11200        | y sacarlo de reset (queda parado con el bus pedido)
    lea     0x00FF0000,%a0          | RAM a cero
    move.w  #0x10000/4-1,%d0
    moveq   #0,%d1
2:  move.l  %d1,(%a0)+
    dbra    %d0,2b
    lea     __data_load,%a0         | copiar .data
    lea     __data_start,%a1
    move.l  #__data_size,%d0
    bra.s   4f
3:  move.b  (%a0)+,(%a1)+
4:  subq.l  #1,%d0
    bpl.s   3b
    jsr     main
5:  bra.s   5b

    .globl  exc_default
exc_default:
    move.w  #0x2700,%sr
    move.l  #0xC0000000,0xC00004    | CRAM 0 = rojo: se ve que algo falló
    move.w  #0x000E,0xC00000
6:  bra.s   6b

hint_handler:
    rte

vint_handler:
    movem.l %d0-%d1/%a0-%a1,-(%sp)  | registros que gcc no conserva
    jsr     vblank
    movem.l (%sp)+,%d0-%d1/%a0-%a1
    rte
