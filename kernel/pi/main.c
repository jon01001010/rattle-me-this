/* Boots, runs the call gate's cases on the board, and compares each answer with ../reference/answers.txt. */
#include <stdarg.h>
#include <stdint.h>
#include "stdio.h"

#define REGISTER(address) (*(volatile uint32_t*)(uintptr_t)(address))
#define GPFSEL1 REGISTER(0x3f200004)
#define GPFSEL2 REGISTER(0x3f200008)
#define GPSET0 REGISTER(0x3f20001c)
#define GPCLR0 REGISTER(0x3f200028)
#define MICROSECONDS REGISTER(0x3f003004)
#define GPPUD REGISTER(0x3f200094)
#define GPPUDCLK0 REGISTER(0x3f200098)
#define AUX(offset) REGISTER(0x3f215000 + (offset))

int answers_main(void);
extern const char expected[], expected_end[];

static const char* next = expected;
static unsigned different;

/* The mini UART, on pins 8 and 10 of the header, since the 3B+ gives its better UART to Bluetooth. */
static void uart_start(void) {
    GPFSEL1 = (GPFSEL1 & ~(077u << 12)) | (022u << 12); /* GPIO 14 and 15 to ALT5 */
    GPPUD = 0;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = 3u << 14;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = 0;
    AUX(0x04) |= 1;   /* enable */
    AUX(0x60) = 0;    /* off while it is set up */
    AUX(0x44) = 0;    /* no interrupts */
    AUX(0x4c) = 3;    /* 8 bits */
    AUX(0x50) = 0;
    AUX(0x48) = 0xc6; /* empty its queues */
    AUX(0x68) = 270;  /* 115200 baud from the 250 MHz that enable_uart=1 fixes */
    AUX(0x60) = 3;    /* send and receive */
}

static void put(char c) {
    while (!(AUX(0x54) & 0x20)) {}
    AUX(0x40) = (uint8_t)c;
}

/* An answer goes to be compared. All else goes to the UART. */
static void emit(int stream, char c) {
    if (stream != stdout) {
        if (c == '\n') put('\r');
        put(c);
    } else if (next == expected_end || *next++ != c) {
        different++;
    }
}

static void number(int stream, uint64_t value, unsigned base) {
    char digits[20];
    int count = 0;
    do digits[count++] = "0123456789abcdef"[value % base]; while (value /= base);
    while (count) emit(stream, digits[--count]);
}

/* Knows %d, %u, %x for unsigned long, and %s. */
int print_to(int stream, const char* format, ...) {
    va_list rest;
    va_start(rest, format);
    for (; *format; format++) {
        if (*format != '%') { emit(stream, *format); continue; }
        switch (*++format) {
        case 'd': {
            int value = va_arg(rest, int);
            if (value < 0) emit(stream, '-');
            number(stream, value < 0 ? -(uint64_t)value : (uint64_t)value, 10);
            break;
        }
        case 'u': number(stream, va_arg(rest, unsigned), 10); break;
        case 'l': format++; number(stream, va_arg(rest, unsigned long), 16); break;
        case 's': for (const char* s = va_arg(rest, const char*); *s; s++) emit(stream, *s); break;
        }
    }
    va_end(rest);
    return 0;
}

/* The system timer counts microseconds, whatever speed the processor runs at. */
static void wait(uint32_t milliseconds) {
    for (uint32_t start = MICROSECONDS; MICROSECONDS - start < milliseconds * 1000;) {}
}

static void light(int on, uint32_t milliseconds) {
    if (on) GPSET0 = 1u << 29; else GPCLR0 = 1u << 29;
    wait(milliseconds);
}

/* Repeats a number of flashes on the green light for ever. Only the 3B+ has it on GPIO 29.
 * It starts with three dark seconds, to tell it from the light's flicker while the card is read. */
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
    fprintf(stderr, "\nEXCEPTION %u: ESR %lx, ELR %lx, FAR %lx\n", (unsigned)vector, syndrome, address, fault);
    flash(FLASH_EXCEPTION);
}

void kernel_main(void) {
    uint64_t level, processor;
    __asm__("mrs %0, CurrentEL" : "=r"(level));
    __asm__("mrs %0, midr_el1" : "=r"(processor));
    uart_start();
    fprintf(stderr, "\nBooted at EL%u on processor %lx\n", (unsigned)(level >> 2), processor);
    /* The processor has a timer of its own, so each can check the other. */
    uint64_t rate, before, after;
    __asm__("mrs %0, cntfrq_el0" : "=r"(rate));
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(before));
    wait(1000);
    __asm__ volatile("isb; mrs %0, cntpct_el0" : "=r"(after));
    fprintf(stderr, "One second took %u microseconds by the processor's timer\n",
            rate ? (unsigned)((after - before) * 1000000 / rate) : 0);
#ifdef TEST_FAULT
    __asm__ volatile("brk #7");
#endif
    int broken = answers_main();
    int passed = !broken && !different && next == expected_end;
    fprintf(stderr, "%u characters differ from the expected answers\n%s\n", different, passed ? "PASS" : "FAIL");
    if (passed) flash(FLASH_PASS);
    flash(FLASH_FAIL);
}
