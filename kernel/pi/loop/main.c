/* Boots, runs tied.rt as mir2c.py translated it, sends its text down the serial line, and compares it with expected.txt, which is what
 * the same tied.rt prints when Rattle's own compiler builds it. Nothing here is proven: see README.md. */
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

/* The memory for the kernel's tables and pools. It starts as zeros, and tied.rt fills each entry before the loop reads it. */
#define MUT(T, array) ((core_slice_MutSlice_of_##T){(uint8_t*)(array), sizeof(array) / sizeof((array)[0])})

static uint8_t out[16384];
static uint8_t code[2048];
static uint32_t ends[2048], elses[2048], names[32], globals[1], stack[1024], locals[4096];
static machine_Func funcs[32];
static machine_Host hosts[32];
static whole_Program progs[8];
static registry_Module modules[8];
static gate_Place places[8];
static gate_Function functions[32];
static uint64_t firsts[64], nexts[32];   /* the functions of one name, chained */
static route_Shape shapes[32];
static route_Allow allowed[1];
static uint64_t numbers[32], pages[8], kinds_at[32], used[8];
static clamp_Count counts[8];
static core_option_Option_of_usize maps[128];
static memory_Frame frames[16];
static uint8_t bytes[16 * 4096];
static machine_Running calls[256];
static steps_Area areas[256 * 32];
static whole_Act acts[40];
static route_Open path[32];
static whole_Bridge bridges[8];
static bridge_Kind kinds[64];
static bridge_Piece pieces[40 * 4];
static whole_Carried jobs[40];
static uint8_t stage[16384];

void kernel_main(void) {
    uint64_t level;
    __asm__("mrs %0, CurrentEL" : "=r"(level));
    uart_start();
    say("\nBooted at EL"); put((char)('0' + (level >> 2))); say("\n");
    core_slice_MutSlice_of_u8 text = MUT(u8, out);
#ifdef TEST_FAULT
    text.f1 = 100; /* Too short for the text, so the translated code has to stop at the first byte past it. */
#endif
    tied_Pools pools = {
        MUT(u8, code), MUT(u32, ends), MUT(u32, elses), MUT(machine_Func, funcs), MUT(machine_Host, hosts), MUT(u32, names),
        MUT(whole_Program, progs), MUT(registry_Module, modules), MUT(gate_Place, places), MUT(gate_Function, functions),
        MUT(usize, firsts), MUT(usize, nexts), MUT(route_Shape, shapes), MUT(route_Allow, allowed), MUT(usize, numbers), MUT(clamp_Count, counts), MUT(usize, pages),
        MUT(core_option_Option_of_usize, maps), MUT(memory_Frame, frames), MUT(u8, bytes), MUT(u32, globals), MUT(u32, stack),
        MUT(machine_Running, calls), MUT(u32, locals), MUT(steps_Area, areas), MUT(whole_Act, acts), MUT(route_Open, path),
        MUT(whole_Bridge, bridges), MUT(bridge_Kind, kinds), MUT(usize, kinds_at), MUT(usize, used), MUT(bridge_Piece, pieces),
        MUT(whole_Carried, jobs), MUT(u8, stage),
    };
    uint64_t len = tied_run(text, pools);
    int same = len == (uint64_t)(expected_end - expected);
    for (uint64_t i = 0; i < len; i++) {
        put((char)out[i]);
        if (same && out[i] != (uint8_t)expected[i]) same = 0;
    }
    say(same ? "PASS\n" : "FAIL\n");
    if (same) flash(FLASH_PASS);
    flash(FLASH_FAIL);
}
