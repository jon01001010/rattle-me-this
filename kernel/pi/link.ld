ENTRY(_start)
SECTIONS {
    . = 0x80000;
    .text : { *(.text.start) *(.text*) }
    .rodata : { *(.rodata*) }
    .data : { *(.data*) }
    .noinit (NOLOAD) : ALIGN(4096) { *(.bss.noinit) }
    .bss : ALIGN(16) { bss_start = .; *(.bss*) *(COMMON) . = ALIGN(16); bss_end = .; }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
