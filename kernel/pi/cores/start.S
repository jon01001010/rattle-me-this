// The first code that runs on each core of the Pi 3B+. The firmware loads the image at 0x80000 and enters it on core 0 at EL2.
// The other cores wait in the firmware's stub, each for an address in its own word at 0xe0, 0xe8 and 0xf0: main.c writes
// `secondary_start` there, as NEos's arch_smp_start does. This is ../rattle/start.S with that entry added. None of it is proven.

.macro to_el1 done
    mrs x0, CurrentEL
    lsr x0, x0, #2
    cmp x0, #2
    b.lo \done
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
    mov x1, #0x3c5
    msr spsr_el2, x1
    adr x1, \done
    msr elr_el2, x1
    eret
.endm

.macro el1_setup
    // The MMU and caches stay off. The other bits are those that ARMv8.0 fixes at 1.
    ldr x1, =0x30d00800
    msr sctlr_el1, x1
    mov x1, #(3 << 20)      // EL1 may use the floating-point registers, which gcc uses to copy structs.
    msr cpacr_el1, x1
    isb
    adrp x1, vectors
    add x1, x1, :lo12:vectors
    msr vbar_el1, x1
    isb
.endm

.section .text.start, "ax"
.global _start
_start:
    // A core other than 0 that comes here was not held by the firmware. It stays out.
    mrs x0, mpidr_el1
    tst x0, #0xff
    b.ne halt
    to_el1 at_el1
at_el1:
    el1_setup
    adrp x1, _start
    add x1, x1, :lo12:_start
    mov sp, x1              // Core 0's stack grows down from the image.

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

// Cores 1 to 3, once core 0 has let them go. Each gets a stack of its own, and calls secondary_main with its number.
.global secondary_start
secondary_start:
    msr daifset, #0xf
    to_el1 secondary_at_el1
secondary_at_el1:
    el1_setup
    mrs x0, mpidr_el1
    and x0, x0, #3
    adrp x1, stacks
    add x1, x1, :lo12:stacks
    add x1, x1, x0, lsl #14     // 16 KB each: core n's stack ends where slot n would begin.
    mov sp, x1
    bl secondary_main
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
