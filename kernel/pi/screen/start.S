// The first code that runs on the Pi 3B+. The firmware loads the image at 0x80000 and enters it at EL2.
// This is ../rattle/start.S without the text to compare with.

.section .text.start, "ax"
.global _start
_start:
    // Only core 0 goes on.
    mrs x0, mpidr_el1
    tst x0, #0xff
    b.ne halt

    mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #2
    b.lo at_el1
    b.hi halt

    // From EL2 to EL1, in 64-bit mode, with interrupts masked and EL1 free to use the timer.
    mov x1, #(1 << 31)
    msr hcr_el2, x1
    mov x1, #3
    msr cnthctl_el2, x1
    msr cntvoff_el2, xzr
    mov x1, #0x33ff
    msr cptr_el2, x1
    msr hstr_el2, xzr
    ldr x1, =0x30d00800     // EL1 starts with the MMU and caches off, whatever was there before.
    msr sctlr_el1, x1
    mov x1, #0x3c5
    msr spsr_el2, x1
    adr x1, at_el1
    msr elr_el2, x1
    eret

at_el1:
    // The MMU and caches are off. The other bits are those that ARMv8.0 fixes at 1.
    ldr x1, =0x30d00800
    msr sctlr_el1, x1
    mov x1, #(3 << 20)      // EL1 may use the floating-point registers, which NB's f32 words need.
    msr cpacr_el1, x1
    isb
    adrp x1, vectors
    add x1, x1, :lo12:vectors
    msr vbar_el1, x1
    isb
    adrp x1, _start
    add x1, x1, :lo12:_start
    mov sp, x1              // The stack grows down from the image.

#if MMU_ON
    // The tables are not in .bss. There are hundreds of megabytes to zero, which would take seconds without the caches.
    bl mmu_start
#endif
    adrp x1, bss_start
    add x1, x1, :lo12:bss_start
    adrp x2, bss_end
    add x2, x2, :lo12:bss_end
1:  cmp x1, x2
    b.hs 2f
    str xzr, [x1], #8
    b 1b
2:  bl kernel_main
halt:
    wfe
    b halt

// Every exception is reported, and none returns.
.macro vector number
    .balign 128
    mov x0, #\number
    b report
.endm

.text
report:
    mrs x1, esr_el1
    mrs x2, elr_el1
    mrs x3, far_el1
    bl exception
    b halt

.balign 2048
vectors:
.irp number, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    vector \number
.endr

