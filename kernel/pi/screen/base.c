/* The mini UART, the clock, and what the compiler and the translated crates call. The UART is ../loop/main.c's. Nothing here is proven. */
#include "base.h"

#define REGISTER(address) (*(volatile uint32_t*)(uintptr_t)(address))
#define GPFSEL1 REGISTER(0x3f200004)
#define MICROSECONDS REGISTER(0x3f003004)
#define GPFSEL3 REGISTER(0x3f20000c)
#define GPPUD REGISTER(0x3f200094)
#define GPPUDCLK0 REGISTER(0x3f200098)
#define AUX(offset) REGISTER(0x3f215000 + (offset))

static void pull(uint32_t pins, uint32_t way) {
    GPPUD = way;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = pins;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = 0;
    GPPUD = 0;
}

void uart_start(void) {
    GPFSEL1 = (GPFSEL1 & ~(077u << 12)) | (022u << 12);
    /* As in NEos's lib/syscalls.c: a pull-up on RX (GPIO 15), so that with no cable on it the pin idles high. Left to float, it
     * feeds noise in as key presses, without end: on the real Pi the desktop's first pump then never came to draw (2026-12-24). */
    pull(1u << 14, 0);
    pull(1u << 15, 2);
    GPFSEL3 &= ~((7u << 6) | (7u << 9));       /* GPIO 32 and 33, the way to the Bluetooth chip, are plain inputs */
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
    boot_put(c);
}

/* The next byte that came in on the serial line, or -1. */
int uart_take(void) {
    if (!(AUX(0x54) & 1)) return -1;
    return (int)(AUX(0x40) & 0xff);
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
    static uint64_t rate;   /* the same always, so it is read once: this runs at each turn of the loop */
    uint64_t count;
    __asm__("mrs %0, cntvct_el0" : "=r"(count));
    if (!rate) __asm__("mrs %0, cntfrq_el0" : "=r"(rate));
    return rate ? count * 1000 / rate : 0;
}

/* Sleeping, as NEos's arch/arm64/arch_idle.c does it: the processor's timer is set, and its interrupt, which stays masked and is
 * never taken, ends a WFI. idle_start checks that the interrupt really becomes pending; if not, sleep_ms waits by the clock. */
#define CORE0_TIMER_IRQCNTL REGISTER(0x40000040)
#define CORE0_IRQ_SOURCE REGISTER(0x40000060)
static int wfi_works;
static uint64_t rate;

static uint64_t count_now(void) { uint64_t v; __asm__ volatile("mrs %0, cntpct_el0" : "=r"(v)); return v; }

int idle_start(void) {
    __asm__("mrs %0, cntfrq_el0" : "=r"(rate));
    if (!rate) return 0;
    CORE0_TIMER_IRQCNTL |= 2;
    __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(rate / 1000));
    __asm__ volatile("msr cntp_ctl_el0, %0\n isb" :: "r"((uint64_t)1));
    for (uint64_t end = count_now() + rate / 50; count_now() < end;)
        if (CORE0_IRQ_SOURCE & 2) { wfi_works = 1; break; }
    __asm__ volatile("msr cntp_ctl_el0, %0\n isb" :: "r"((uint64_t)0));
    return wfi_works;
}

void sleep_ms(uint64_t ms) {
    if (!ms || !rate) return;
    uint64_t ticks = rate / 1000 * ms;
    if (!wfi_works) { for (uint64_t end = count_now() + ticks; count_now() < end;) {} return; }
    __asm__ volatile("msr cntp_tval_el0, %0" :: "r"(ticks));
    __asm__ volatile("msr cntp_ctl_el0, %0\n isb" :: "r"((uint64_t)1));
    __asm__ volatile("wfi");
    __asm__ volatile("msr cntp_ctl_el0, %0\n isb" :: "r"((uint64_t)0));
}

_Noreturn void stop(void) {
    for (;;) __asm__ volatile("wfe");
}

void exception(uint64_t vector, uint64_t syndrome, uint64_t address, uint64_t fault) {
    boot_echo();
    say("\nEXCEPTION "); hex(vector); say(": ESR "); hex(syndrome); say(", ELR "); hex(address); say(", FAR "); hex(fault); say("\n");
    stop();
}

/* What the translated code calls when it reaches what MIR leaves undefined, or aborts. The proofs say that the crates never do,
 * as long as their caller keeps their `requires`. The glue here is such a caller, and is not proven to keep them. */
_Noreturn void rt_fault(void) {
    boot_echo();
    say("\nFAULT at "); hex((uint64_t)(uintptr_t)__builtin_return_address(0)); say("\n");
    stop();
}

_Noreturn void rt_abort(int kind) {
    boot_echo();
    say("\nABORT "); hex((uint64_t)kind); say("\n");
    stop();
}

void* memcpy(void* to, const void* from, size_t size) {
    uint8_t* t = to;
    const uint8_t* f = from;
    size_t i = 0;
    if ((((uintptr_t)t | (uintptr_t)f) & 7) == 0)
        for (; size - i >= 8; i += 8) *(uint64_t*)(void*)(t + i) = *(const uint64_t*)(const void*)(f + i);
    for (; i < size; i++) t[i] = f[i];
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
