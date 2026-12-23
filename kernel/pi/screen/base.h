/* What every part of the image uses: the serial line, the clock, and the stops. Nothing here is proven. */
#ifndef SCREEN_BASE_H
#define SCREEN_BASE_H
#include <stddef.h>
#include <stdint.h>
void uart_start(void);
void put(char c);
void say(const char* text);
void say_bytes(const uint8_t* text, size_t len);
void say_number(uint64_t value);
void say_signed(int64_t value);
void hex(uint64_t value);
uint32_t microseconds(void);
uint64_t milliseconds(void);
_Noreturn void stop(void);
void* memcpy(void* to, const void* from, size_t size);
void* memset(void* to, int byte, size_t size);
int memcmp(const void* a, const void* b, size_t size);
size_t strlen(const char* text);
int strcmp(const char* a, const char* b);
#endif
