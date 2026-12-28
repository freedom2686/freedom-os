ENTRY(_start)
SECTIONS
{
    . = 1M;
    .text   : { *(.multiboot) *(.text .text.*) }
    . = ALIGN(4K);
    .rodata : { *(.rodata .rodata.*) }
    . = ALIGN(4K);
    .data   : { *(.data .data.*) }
    .bss    : { *(COMMON) *(.bss .bss.*) }
    kernel_end = .;
    /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
