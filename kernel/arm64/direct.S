// The way from C into the blob: uint64_t direct_call(uint64_t entry, const uint64_t* args, uint64_t count, void* result)
//
// `entry` is an offset in the blob. `args` has at least six words, of which `count` count, and each is a value or the address of one, and
// then a multiple of 8, as `result` is. The blob's code has a stack of its own, which starts anew at each call. It calls nothing outside
// the blob, so no call is ever inside another. It uses x0-x6, x8-x11, x26-x28, x30, s0 and s1. C wants x26-x28 back, so they are kept here.
.text
.balign 4
.global direct_call
.type direct_call, %function
direct_call:
    stp x29, x30, [sp, #-48]!
    stp x27, x28, [sp, #16]
    str x26, [sp, #32]

    adrp x26, direct_image
    add x26, x26, :lo12:direct_image
    adrp x27, direct_stack
    add x27, x27, :lo12:direct_stack
    adrp x28, direct_stack_end
    add x28, x28, :lo12:direct_stack_end
    add x9, x26, x0
    mov x10, x1
    mov x8, x3

    // As in a frame of the blob's own (src/Core/Calls.antt): 256 bytes, and above them the arguments after the sixth.
    sub x28, x28, #256
    subs x2, x2, #6
    b.ls 2f
    add x11, x2, #1
    and x11, x11, #-2
    sub x28, x28, x11, lsl #3
1:  sub x2, x2, #1
    add x11, x10, #48
    ldr x11, [x11, x2, lsl #3]
    add x12, x28, x2, lsl #3
    str x11, [x12, #256]
    cbnz x2, 1b
2:  ldp x0, x1, [x10]
    ldp x2, x3, [x10, #16]
    ldp x4, x5, [x10, #32]
    blr x9

    ldr x26, [sp, #32]
    ldp x27, x28, [sp, #16]
    ldp x29, x30, [sp], #48
    ret
.size direct_call, . - direct_call

.bss
.balign 16
direct_stack:
    .skip 1048576
direct_stack_end:
