/* The mini UART, the clock, and what the compiler and the translated crates call. The UART is ../loop/main.c's. Nothing here is proven. */
#include "base.h"

#define REGISTER(address) (*(volatile uint32_t*)(uintptr_t)(address))
#define GPFSEL1 REGISTER(0x3f200004)
#define MICROSECONDS REGISTER(0x3f003004)
#define GPPUD REGISTER(0x3f200094)
#define GPPUDCLK0 REGISTER(0x3f200098)
#define AUX(offset) REGISTER(0x3f215000 + (offset))

void uart_start(void) {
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

void put(char c) {
    if (c == '\n') put('\r');
    while (!(AUX(0x54) & 0x20)) {}
    AUX(0x40) = (uint8_t)c;
}

void say(const char* text) {
    while (*text) put(*text++);
}

void say_bytes(const uint8_t* text, size_t len) {
    for (size_t i = 0; i < len; i++) put((char)text[i]);
}

void say_number(uint64_t value) {
    char digits[20];
    int n = 0;
    do { digits[n++] = (char)('0' + value % 10); value /= 10; } while (value);
    while (n) put(digits[--n]);
}

void say_signed(int64_t value) {
    if (value < 0) { put('-'); say_number((uint64_t)-value); } else say_number((uint64_t)value);
}

void hex(uint64_t value) {
    for (int shift = 60; shift >= 0; shift -= 4) put("0123456789abcdef"[(value >> shift) & 15]);
}

uint32_t microseconds(void) { return MICROSECONDS; }

/* Since the start, from the processor's own counter, as NEos's host/host_time.c reads it. */
uint64_t milliseconds(void) {
    uint64_t count, rate;
    __asm__("mrs %0, cntvct_el0" : "=r"(count));
    __asm__("mrs %0, cntfrq_el0" : "=r"(rate));
    return rate ? count * 1000 / rate : 0;
}

_Noreturn void stop(void) {
    for (;;) __asm__ volatile("wfe");
}

void exception(uint64_t vector, uint64_t syndrome, uint64_t address, uint64_t fault) {
    say("\nEXCEPTION "); hex(vector); say(": ESR "); hex(syndrome); say(", ELR "); hex(address); say(", FAR "); hex(fault); say("\n");
    stop();
}

/* What the translated code calls when it reaches what MIR leaves undefined, or aborts. The proofs say that the crates never do,
 * as long as their caller keeps their `requires`. The glue here is such a caller, and is not proven to keep them. */
_Noreturn void rt_fault(void) {
    say("\nFAULT at "); hex((uint64_t)(uintptr_t)__builtin_return_address(0)); say("\n");
    stop();
}

_Noreturn void rt_abort(int kind) {
    say("\nABORT "); hex((uint64_t)kind); say("\n");
    stop();
}

void* memcpy(void* to, const void* from, size_t size) {
    uint8_t* t = to;
    const uint8_t* f = from;
    for (size_t i = 0; i < size; i++) t[i] = f[i];
    return to;
}

void* memmove(void* to, const void* from, size_t size) {
    uint8_t* t = to;
    const uint8_t* f = from;
    if (t < f) for (size_t i = 0; i < size; i++) t[i] = f[i];
    else for (size_t i = size; i > 0; i--) t[i - 1] = f[i - 1];
    return to;
}

void* memset(void* to, int byte, size_t size) {
    uint8_t* t = to;
    for (size_t i = 0; i < size; i++) t[i] = (uint8_t)byte;
    return to;
}

int memcmp(const void* a, const void* b, size_t size) {
    const uint8_t* x = a;
    const uint8_t* y = b;
    for (size_t i = 0; i < size; i++) if (x[i] != y[i]) return x[i] < y[i] ? -1 : 1;
    return 0;
}

size_t strlen(const char* text) {
    size_t n = 0;
    while (text[n]) n++;
    return n;
}

int strcmp(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return (uint8_t)*a - (uint8_t)*b;
}
