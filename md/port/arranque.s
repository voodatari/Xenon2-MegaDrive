| SPDX-License-Identifier: GPL-3.0-or-later
| Controlador de Xenon 2 para la Mega Drive: vectores, cabecera, arranque, interrupciones y sustitutos de las rutinas
| del juego que tocaban el hardware del Amiga. Sintaxis de GNU as para m68k (registros con %).
|
| El juego (imagen reubicada por md/gen/reubicar.py --consola) ve el hardware del Amiga como RAM: HW_BASE + registro.
| Este controlador rellena lo que el juego lee (mando, interrupción de imagen) y lleva lo que escribe al VDP.

    .include "juego.inc"

    .section .text.vectores,"ax"
    .globl  _start
vectores:
    .long   0x00FFFE00              | pila inicial (provisional; el juego pone la suya)
    .long   _start
    .long   exc_bus, exc_dir, exc_ilegal, exc_div, exc_chk, exc_trapv, exc_priv, exc_traza
    .long   exc_linea_a, exc_linea_f
    .rept   12
    .long   exc_otra                | 12-23: reservados, espuria
    .endr
    .long   exc_otra                | 24: espuria
    .long   exc_otra, exc_otra, exc_otra    | IRQ 1-3
    .long   int_linea               | 28: IRQ 4 = interrupción de línea
    .long   exc_otra                | 29: IRQ 5
    .long   int_imagen              | 30: IRQ 6 = vblank
    .long   exc_otra                | 31: IRQ 7
    .long   trap_estrellas          | 32: TRAP #0  ($22EE: tabla de velocidades que se sale hacia el código)
    .long   trap_mapa_a             | 33: TRAP #1  (nivel 3 $5636A: tst.w (a1) fuera del mapa)
    .long   trap_mapa_b             | 34: TRAP #2  (nivel 3 $5638C: tst.w 0(a1,d3.w) fuera del mapa)
    .rept   29
    .long   exc_otra
    .endr

    .section .text.cabecera,"ax"
cabecera:
    .ascii  "SEGA MEGA DRIVE "                                  | 16
    .ascii  "(C)VOOD 2026.DEC"                                  | 16
    .ascii  "XENON 2 MEGABLAST MD (GENERADA EN TU PC)        "  | 48
    .ascii  "XENON 2 MEGABLAST MD (GENERADA EN TU PC)        "  | 48
    .ascii  "GM 00000000-00"                                    | 14
    .word   0                                                   | suma de control (la pone construir.py)
    .ascii  "J               "                                  | 16
    .long   0, 0                                                | ROM (fin: lo pone construir.py)
    .long   0x00FF0000, 0x00FFFFFF                              | RAM
    .ascii  "            "                                      | 12: sin SRAM
    .ascii  "            "                                      | 12: módem
    .ascii  "                                        "          | 40: notas
    .ascii  "JUE             "                                  | 16: regiones

| ---------------------------------------------------------------------------------------------------------------
| Arranque: TMSS, Z80 parado, RAM a cero, valores iniciales del juego, VDP, y salto a la entrada del juego ($400).

    .section .text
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
    bsr     valores_iniciales
    lea     __data_load,%a0         | .data del controlador
    lea     __data_start,%a1
    move.l  #__data_size,%d0
    bra.s   7f
6:  move.b  (%a0)+,(%a1)+
7:  subq.l  #1,%d0
    bpl.s   6b
    lea     pila_controlador_fin,%sp
    jsr     controlador_iniciar     | VDP, mando, registros del Amiga en RAM
    jsr     aviso_mostrar           | qué es esta ROM y su versión (aviso.c)
    jsr     intro_correr            | la intro del disco 1 (intro_s.s), si la hay
    tst.w   %d0
    beq.s   8f
    lea     0x00FF0000,%a0          | lo que ha usado la intro (RAM del juego) como al arrancar
    move.w  #(HW_BASE-0xFF0000)/2-1,%d0
    moveq   #0,%d1
81: move.w  %d1,(%a0)+
    dbra    %d0,81b
    bsr     valores_iniciales
    jsr     controlador_vdp
8:
    move.l  #JUEGO_SSP,%sp
    move.w  #0x2700,%sr             | como en el Amiga: el juego activa las interrupciones cuando quiere
    jmp     JUEGO_PC

| Valores iniciales del juego: (origen en ROM, destino en RAM, bytes), hasta un origen 0.
valores_iniciales:
    lea     tabla_init,%a0
3:  move.l  (%a0)+,%a1
    move.l  %a1,%d0
    beq.s   5f
    move.l  (%a0)+,%a2
    move.l  (%a0)+,%d0
    bra.s   4f
40: move.b  (%a1)+,(%a2)+
4:  subq.l  #1,%d0
    bpl.s   40b
    bra.s   3b
5:  rts

| ---------------------------------------------------------------------------------------------------------------
| Excepciones no esperadas: pantalla de color con el número y la dirección (en la RAM, para el depurador).

    .section .text
    .macro  EXC n
    move.w  #0x2700,%sr
    move.w  #\n,exc_numero
    bra     exc_comun
    .endm
exc_bus:     EXC 2
exc_dir:     EXC 3
exc_ilegal:  EXC 4
exc_div:     EXC 5
exc_chk:     EXC 6
exc_trapv:   EXC 7
exc_priv:    EXC 8
exc_traza:   EXC 9
exc_linea_a: EXC 10
exc_linea_f: EXC 11
exc_otra:    EXC 99
exc_comun:
    move.l  %sp,exc_pila
    movem.l %d0-%d7/%a0-%a6,exc_regs
    lea     pila_controlador_fin,%sp
    jsr     controlador_fallo
8:  bra.s   8b

| ---------------------------------------------------------------------------------------------------------------
| Interrupción de imagen (vblank, nivel 6). Hace lo que en el Amiga hacía el hardware antes de la interrupción de
| nivel 3 del juego: deja el mando en JOY1DAT y en el puerto A de la CIA-A, marca VERTB en INTREQR y llama a la rutina
| que el juego tenga en su vector de nivel 3 (la VBL del juego termina en RTE: se le prepara un marco de excepción).
| Después, con la pila del controlador, el trabajo del VDP.

int_imagen:
    .ifdef  MUSICA
    st      HW_BASE+0x1A6           | EN_IMAGEN (vdp.h): los DMA de aquí dejan el veto hasta MUSICA_SOLTAR
    .endif
    tst.b   intro_activa            | mientras dura la intro, su propia interrupción (intro_s.s)
    bne     int_intro
    movem.l %d0-%d7/%a0-%a6,-(%sp)
    move.l  %sp,pila_juego_guardada
    lea     pila_controlador_fin,%sp
    jsr     imagen_entrada          | d0 = 1 si toca la VBL del juego en esta imagen (en NTSC, 5 de cada 6)
    move.w  %d0,-(%sp)
    jsr     escena_imagen           | tabla de sprites y scroll interpolados, lo primero del vblank
    move.w  (%sp)+,%d0
    beq.s   1f
    move.w  #0x0020,HW_BASE+0x01E   | INTREQR: VERTB
    move.l  SOMBRA+0x6C,%a0         | vector de nivel 3 del juego
    move.l  %a0,%d0
    beq.s   1f
    pea     1f(%pc)
    move.w  %sr,-(%sp)
    jmp     (%a0)
1:
    jsr     imagen_tecla            | d0 = 1 si hay una tecla que entregar por la interrupción de nivel 2 del juego
    tst.w   %d0
    beq.s   2f
    move.l  SOMBRA+0x68,%a0
    move.l  %a0,%d0
    beq.s   2f
    pea     2f(%pc)
    move.w  %sr,-(%sp)
    jmp     (%a0)
2:
    jsr     imagen_vdp
    .ifdef  MUSICA
    jsr     musica_imagen           | efectos y páginas de la ROM para la música, una vez por imagen
    .endif
    move.l  pila_juego_guardada,%sp
    movem.l (%sp)+,%d0-%d7/%a0-%a6
    .ifdef  MUSICA
    sf      HW_BASE+0x1A6
    .endif
    rte

| Interrupción de línea (una por imagen, en la línea que equivale a la 256 del Amiga): pone el bit V8 de VPOSR en la
| sombra, que es lo que mira el primer bucle de la espera del haz de $204E.
int_linea:
    bset    #0,HW_BASE+5
    .ifdef  MUSICA
| Música grabada (musica.c): veto del bus del 68000 para el Z80 antes de los DMA del vblank. Bus del Z80 pedido el
| menor rato posible y sin interrupciones (el RTE devuelve el SR de antes).
    tst.b   HW_BASE+0x1A0           | musica.c: musica_listo, musica_aviso, musica_seguro
    beq.s   9f
    ori.w   #0x0700,%sr
    movem.l %d0-%d1/%a0-%a1,-(%sp)
    lea     0xA11100,%a0
    lea     0xA00D00,%a1            | AVISO: veto nuevo (bits 1-3 + 1, bit 0), la orden (bits 4-7) igual
    move.b  HW_BASE+0x1A1,%d0
    move.b  %d0,%d1
    andi.b  #0xF0,%d1
    addq.b  #2,%d0
    andi.b  #0x0E,%d0
    or.b    %d1,%d0
    ori.b   #1,%d0
    move.b  %d0,HW_BASE+0x1A1
    clr.b   HW_BASE+0x1A2
    move.w  #0x0100,(%a0)
1:  btst    #0,(%a0)
    bne.s   1b
    move.b  %d0,(%a1)
    move.w  #0,(%a0)
    movem.l (%sp)+,%d0-%d1/%a0-%a1
9:
    .endif
    rte

| ---------------------------------------------------------------------------------------------------------------
| Cargador ($921A disk_read_sectors): d0.w sector del disco 2, d1.w sectores, a0 destino.
| Devuelve a0 = destino + sectores*512, d0 = 0 y Z, como el cargador del juego tras una lectura buena.
| Las reglas (qué copiar a la RAM para cada módulo) las genera el reubicador; el módulo ya está en la ROM.

    .globl  cargador
cargador:
    movem.l %d1-%d4/%a1-%a3,-(%sp)
    movem.l %d0-%d1/%a0,-(%sp)
    moveq   #0,%d2
    move.w  %d0,%d2
    move.l  %d2,-(%sp)
    jsr     escena_carga            | antes de copiar: la zona libre deja de valer si llega la tienda
    addq.l  #4,%sp
    movem.l (%sp)+,%d0-%d1/%a0
    lea     tabla_cargas,%a1
1:  move.w  (%a1)+,%d2              | sector (-1 = fin)
    bmi.s   9f
    move.w  (%a1)+,%d3              | entradas
    cmp.w   %d0,%d2
    beq.s   3f
    mulu.w  #12,%d3
    adda.l  %d3,%a1
    bra.s   1b
3:  subq.w  #1,%d3
    bmi.s   9f
4:  move.l  (%a1)+,%a2              | origen
    move.l  (%a1)+,%a3              | destino (0 = el de la llamada: datos del disco tal cual)
    move.l  (%a1)+,%d4              | bytes (0 = los pedidos)
    move.l  %a3,%d2
    bne.s   5f
    movea.l %a0,%a3
5:  tst.l   %d4
    bne.s   6f
    moveq   #0,%d4
    move.w  %d1,%d4
    lsl.l   #8,%d4
    add.l   %d4,%d4
6:  bra.s   8f
7:  move.b  (%a2)+,(%a3)+
8:  subq.l  #1,%d4
    bpl.s   7b
    dbra    %d3,4b
9:  moveq   #0,%d2
    move.w  %d1,%d2
    lsl.l   #8,%d2
    add.l   %d2,%d2
    adda.l  %d2,%a0
    movem.l (%sp)+,%d1-%d4/%a1-%a3
    moveq   #0,%d0                  | d0 = 0, Z = 1, C = 0
    rts

| ---------------------------------------------------------------------------------------------------------------
| TRAP #0 en $22EE (move.w $22B8(pc,d5.w),d5): la tabla de velocidades de las estrellas se lee con índices negativos
| y cae en el código de antes ($17A8-$2155); lo leído decide cuántas vueltas dan los bucles siguientes (tiempo de CPU
| del paso). Se lee la copia de los bytes originales del juego.

trap_estrellas:
    move.l  %a0,-(%sp)
    lea     juego_original+(0x22B8-ORIGINAL_DESDE),%a0
    move.w  0(%a0,%d5.w),%d5
    move.l  (%sp)+,%a0
    addq.l  #2,2(%sp)               | vuelve detrás del nop de relleno
    rte

| TRAP #1 en el nivel 3 $5636A (tst.w (a1)) y TRAP #2 en $5638C (tst.w 0(a1,d3.w)): pruebas del mapa que se salen
| de él (fallo del original). En el Amiga, pasado el final del mapa ($80000) se lee el principio de la memoria de chip
| (espejo de 512 KB): el código residente. Se reproduce lo que veía el Amiga y se ponen N y Z como tst.w.

trap_mapa_a:
    movem.l %d0-%d1/%a0,-(%sp)
    movea.l %a1,%a0
    bra.s   1f
trap_mapa_b:
    movem.l %d0-%d1/%a0,-(%sp)
    movea.l %a1,%a0
    adda.w  %d3,%a0
    addq.l  #2,14(%sp)              | vuelve detrás del nop de relleno
1:  jsr     palabra_amiga           | d0.w = la palabra que habría leído el Amiga en (a0)
    move.w  12(%sp),%d1             | SR apilado
    andi.w  #0xFFF0,%d1             | N Z V C a 0 (X se queda)
    tst.w   %d0
    bne.s   2f
    ori.w   #0x0004,%d1             | Z
2:  tst.w   %d0
    bpl.s   3f
    ori.w   #0x0008,%d1             | N
3:  move.w  %d1,12(%sp)
    movem.l (%sp)+,%d0-%d1/%a0
    rte

| d0.w = palabra en la vista del Amiga de la dirección a0 (dirección de la consola dentro o cerca del mapa).
palabra_amiga:
    move.l  %a0,%d0
    sub.l   #MAPA_RAM,%d0           | desplazamiento desde el principio del mapa en la consola
    add.l   #MAPA_AMIGA,%d0         | misma posición en el Amiga
    andi.l  #0x7FFFF,%d0            | 512 KB de chip con espejo
    cmp.l   #MAPA_AMIGA,%d0
    blo.s   1f
    sub.l   #MAPA_AMIGA,%d0         | dentro del mapa: la RAM viva
    movea.l %d0,%a0
    adda.l  #MAPA_RAM,%a0
    move.b  (%a0)+,%d0
    lsl.w   #8,%d0
    move.b  (%a0),%d0
    rts
1:  cmp.l   #0x400,%d0
    bhs.s   2f
    movea.l %d0,%a0                 | vectores y variables bajas: su sitio en la RAM
    adda.l  #SOMBRA,%a0
    move.b  (%a0)+,%d0
    lsl.w   #8,%d0
    move.b  (%a0),%d0
    rts
2:  cmp.l   #ORIGINAL_HASTA,%d0
    bhs.s   3f
    lea     juego_original,%a0      | código residente: los bytes originales
    suba.l  #ORIGINAL_DESDE,%a0
    adda.l  %d0,%a0
    move.b  (%a0)+,%d0
    lsl.w   #8,%d0
    move.b  (%a0),%d0
    rts
3:  movea.l %d0,%a0                 | resto (no visto en las partidas): la ROM del módulo del nivel 3
    adda.l  #NIVEL3_ROM-0x54E00,%a0
    move.b  (%a0)+,%d0
    lsl.w   #8,%d0
    move.b  (%a0),%d0
    rts

    .section .bss
    .globl  pila_juego_guardada, exc_numero, exc_pila, exc_regs
    .even
pila_juego_guardada: .space 4
exc_numero:  .space 2
exc_pila:    .space 4
exc_regs:    .space 60
pila_controlador: .space 244             | medido: 229 bytes como mucho (banco.exe --pila)
pila_controlador_fin:
