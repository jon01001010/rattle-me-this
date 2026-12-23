/* Boots, runs demo.rt as mir2c.py translated it, sends its text down the serial line, and compares it with expected.txt, which is what
 * the same demo.rt prints when Rattle's own compiler builds it. Nothing here is proven: see README.md. */
#include <stddef.h>
#include <stdint.h>
#include "kernel.h"

#define REGISTER(address) (*(volatile uint32_t*)(uintptr_t)(address))
#define GPFSEL1 REGISTER(0x3f200004)
#define GPFSEL2 REGISTER(0x3f200008)
#define GPSET0 REGISTER(0x3f20001c)
#define GPCLR0 REGISTER(0x3f200028)
#define MICROSECONDS REGISTER(0x3f003004)
#define GPPUD REGISTER(0x3f200094)
#define GPPUDCLK0 REGISTER(0x3f200098)
#define AUX(offset) REGISTER(0x3f215000 + (offset))

extern const char expected[], expected_end[];

/* The mini UART, on pins 8 and 10 of the header, as in ../main.c. */
static void uart_start(void) {
    GPFSEL1 = (GPFSEL1 & ~(077u << 12)) | (022u << 12);
    GPPUD = 0;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = 3u << 14;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = 0;
    AUX(0x04) |= 1;
    AUX(0x60) = 0;
    AUX(0x44) = 0;
    AUX(0x4c) = 3;
    AUX(0x50) = 0;
    AUX(0x48) = 0xc6;
    AUX(0x68) = 270;
    AUX(0x60) = 3;
}

static void put(char c) {
    if (c == '\n') put('\r');
    while (!(AUX(0x54) & 0x20)) {}
    AUX(0x40) = (uint8_t)c;
}

static void say(const char* text) {
    while (*text) put(*text++);
}

static void hex(uint64_t value) {
    for (int shift = 60; shift >= 0; shift -= 4) put("0123456789abcdef"[(value >> shift) & 15]);
}

static void wait(uint32_t milliseconds) {
    for (uint32_t start = MICROSECONDS; MICROSECONDS - start < milliseconds * 1000;) {}
}

static void light(int on, uint32_t milliseconds) {
    if (on) GPSET0 = 1u << 29; else GPCLR0 = 1u << 29;
    wait(milliseconds);
}

/* The green light of the 3B+, with the same meanings as in ../main.c. */
static _Noreturn void flash(int count, uint32_t milliseconds, uint32_t pause) {
    GPFSEL2 = (GPFSEL2 & ~(7u << 27)) | (1u << 27);
    light(0, 3000);
    for (;;) {
        for (int i = 0; i < count; i++) {
            light(1, milliseconds);
            light(0, milliseconds);
        }
        wait(pause);
    }
}

#define FLASH_PASS 1, 1000, 0
#define FLASH_FAIL 3, 400, 2000
#define FLASH_EXCEPTION 5, 400, 2000

void exception(uint64_t vector, uint64_t syndrome, uint64_t address, uint64_t fault) {
    say("\nEXCEPTION "); hex(vector); say(": ESR "); hex(syndrome); say(", ELR "); hex(address); say(", FAR "); hex(fault); say("\n");
    flash(FLASH_EXCEPTION);
}

/* What the translated code calls when it reaches what MIR leaves undefined, or aborts. The proofs say that the crates never do. */
_Noreturn void rt_fault(void) {
    say("\nFAULT\n");
    flash(FLASH_EXCEPTION);
}

_Noreturn void rt_abort(int kind) {
    say("\nABORT "); hex((uint64_t)kind); say("\n");
    flash(FLASH_EXCEPTION);
}

/* The compiler may call these for a struct that it copies or clears. */
void* memcpy(void* to, const void* from, size_t size) {
    for (size_t i = 0; i < size; i++) ((volatile uint8_t*)to)[i] = ((const uint8_t*)from)[i];
    return to;
}

void* memset(void* to, int byte, size_t size) {
    for (size_t i = 0; i < size; i++) ((volatile uint8_t*)to)[i] = (uint8_t)byte;
    return to;
}

/* The kernel's tables and the two modules' rooms. They start as zeros, and demo.rt fills each before it reads it. */
#define MODULES 4
#define FUNCTIONS 8
#define FRAMES 8
#define SLICE(T, array) ((T){(uint8_t*)(array), sizeof(array) / sizeof((array)[0])})

static uint8_t out[4096];
static registry_Module modules[MODULES];
static gate_Place places[MODULES];
static clamp_Count counts[MODULES];
static gate_Function functions[FUNCTIONS];
static uint64_t firsts[64], nexts[FUNCTIONS];   /* the functions of one name, chained */
static route_Shape shapes[FUNCTIONS];
static route_Open path[8];
static memory_Frame frames[FRAMES];
static uint8_t bytes[FRAMES * 4096];

struct room {
    uint32_t stack[64], locals[64], globals[4], ends[64], elses[64];
    steps_Area areas[8 * 32];
    machine_Running calls[8];
    core_option_Option_of_usize map[16];
};
static struct room asks, maths;

static demo_Room room_of(struct room* r) {
    return (demo_Room){
        SLICE(core_slice_MutSlice_of_u32, r->stack), SLICE(core_slice_MutSlice_of_u32, r->locals),
        SLICE(core_slice_MutSlice_of_u32, r->globals), SLICE(core_slice_MutSlice_of_steps_Area, r->areas),
        SLICE(core_slice_MutSlice_of_machine_Running, r->calls), SLICE(core_slice_MutSlice_of_core_option_Option_of_usize, r->map),
        SLICE(core_slice_MutSlice_of_u32, r->ends), SLICE(core_slice_MutSlice_of_u32, r->elses),
    };
}

void kernel_main(void) {
    uint64_t level;
    __asm__("mrs %0, CurrentEL" : "=r"(level));
    uart_start();
    say("\nBooted at EL"); put((char)('0' + (level >> 2))); say("\n");
    core_slice_MutSlice_of_u8 text = SLICE(core_slice_MutSlice_of_u8, out);
#ifdef TEST_FAULT
    text.f1 = 100; /* Too short for the text, so the translated code has to stop at the first byte past it. */
#endif
    uint64_t len = demo_run(
        text, SLICE(core_slice_MutSlice_of_registry_Module, modules), SLICE(core_slice_MutSlice_of_gate_Place, places),
        SLICE(core_slice_MutSlice_of_clamp_Count, counts), SLICE(core_slice_MutSlice_of_gate_Function, functions),
        SLICE(core_slice_MutSlice_of_usize, firsts), SLICE(core_slice_MutSlice_of_usize, nexts),
        SLICE(core_slice_MutSlice_of_route_Shape, shapes), SLICE(core_slice_MutSlice_of_route_Open, path),
        SLICE(core_slice_MutSlice_of_memory_Frame, frames), SLICE(core_slice_MutSlice_of_u8, bytes), room_of(&asks), room_of(&maths));
    int same = len == (uint64_t)(expected_end - expected);
    for (uint64_t i = 0; i < len; i++) {
        put((char)out[i]);
        if (same && out[i] != (uint8_t)expected[i]) same = 0;
    }
    say(same ? "PASS\n" : "FAIL\n");
    if (same) flash(FLASH_PASS);
    flash(FLASH_FAIL);
}
