/* Mapa de la Mega Drive: ROM desde 0, RAM de trabajo 64 KB en $FF0000. Sin librería de SGDK. */
OUTPUT_ARCH(m68k)
ENTRY(_start)

MEMORY
{
    rom (rx)  : ORIGIN = 0x00000000, LENGTH = 0x00400000
    ram (rwx) : ORIGIN = 0x00FF0000, LENGTH = 0x00010000
}

SECTIONS
{
    .text : {
        KEEP(*(.text.vectors))
        KEEP(*(.text.header))
        *(.text.boot)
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

    __rom_end = __data_load + __data_size;

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
