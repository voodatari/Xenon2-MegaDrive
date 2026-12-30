/* SPDX-License-Identifier: GPL-3.0-or-later
   Controlador de Xenon 2 para la Mega Drive. Vectores, cabecera y trampolines de los enganches en $000-$3FF (antes del
   código del juego, que empieza en $400); el resto del controlador en CONTROLADOR_ROM; su RAM entre RAM_LO y RAM_HI (lo que deja
   libre el reubicador). build_rom.py pasa esos símbolos con --defsym. */
OUTPUT_ARCH(m68k)
ENTRY(_start)

MEMORY
{
    bajo (rx)  : ORIGIN = 0x00000000, LENGTH = 0x400
    rom (rx)   : ORIGIN = CONTROLADOR_ROM, LENGTH = 0x200000
    ram (rwx)  : ORIGIN = RAM_LO, LENGTH = RAM_HI - RAM_LO
}

SECTIONS
{
    .bajo : {
        KEEP(*(.text.vectores))
        . = 0x100;
        KEEP(*(.text.cabecera))
        . = 0x200;
        KEEP(*(.text.enganches))
    } > bajo

    .text : {
        KEEP(*(.text.juego))
        *(.text .text.*)
        *(.rodata .rodata.*)
        . = ALIGN(2);
    } > rom

    .data : {
        __data_start = .;
        *(.data .data.*)
        . = ALIGN(2);
        __data_end = .;
    } > ram AT > rom
    __data_load = LOADADDR(.data);
    __data_size = __data_end - __data_start;

    .bss (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.* COMMON)
        . = ALIGN(2);
        __bss_end = .;
    } > ram

    __controlador_fin = __data_load + __data_size;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
