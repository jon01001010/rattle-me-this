/* What NEos's card drivers ask of <stdio.h>. The functions are in ../card.c: %d %u %x %s %c, with a width and `ll`. */
#ifndef SCREEN_STDIO_H
#define SCREEN_STDIO_H
#include <stddef.h>
int printf(const char* format, ...);
int snprintf(char* to, size_t max, const char* format, ...);
#endif
