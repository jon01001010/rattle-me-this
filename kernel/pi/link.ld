ENTRY(_start)
SECTIONS {
    . = 0x80000;
    .text : { *(.text.start) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .bss : ALIGN(16) { bss_start = .; *(.bss*) *(COMMON) . = ALIGN(16); bss_end = .; }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
