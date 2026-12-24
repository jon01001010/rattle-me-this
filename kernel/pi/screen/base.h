/* What every part of the image uses: the serial line, the clock, and the stops. Nothing here is proven. */
#ifndef SCREEN_BASE_H
#define SCREEN_BASE_H
#include <stddef.h>
#include <stdint.h>
void uart_start(void);
void boot_light_start(void);            /* boot.c: what a person sees before the desktop */
void boot_light(int on);
void boot_step(const char* what, const char* name, size_t len, size_t done, size_t total);
void boot_echo(void);
void boot_log_start(void);
void boot_log_show(void);
void boot_log_keep(void);
void boot_put(char c);
void put(char c);
int uart_take(void);
int idle_start(void);                 /* 1: sleeping really stops the processor until the timer */
void sleep_ms(uint64_t ms);
void say(const char* text);
void say_bytes(const uint8_t* text, size_t len);
void say_number(uint64_t value);
void say_signed(int64_t value);
void hex(uint64_t value);
uint32_t microseconds(void);
uint64_t milliseconds(void);
/* mmu.c */
void mmu_start(void);
int mmu_is_on(void);
void cache_flush(const void* addr, size_t size);  /* writes the range out of the cache and drops it; nothing while the MMU is off */
void mmu_uncache(const void* addr, size_t size);
_Noreturn void stop(void);
void* memcpy(void* to, const void* from, size_t size);
void* memset(void* to, int byte, size_t size);
int memcmp(const void* a, const void* b, size_t size);
size_t strlen(const char* text);
int strcmp(const char* a, const char* b);
#endif
