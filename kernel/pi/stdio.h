/* What ../reference/answers.c needs of stdio.h. main.c has the code. */
#pragma once
#define stderr 2
#define stdout 1
int print_to(int stream, const char* format, ...) __attribute__((format(printf, 2, 3)));
#define printf(...) print_to(stdout, __VA_ARGS__)
#define fprintf(stream, ...) print_to(stream, __VA_ARGS__)
