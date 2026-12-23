// What a test program on Linux adds to the translated C: how it stops, and reading a file whole.
#include <stdio.h>
#include <stdlib.h>
#include "rt.h"

_Noreturn void rt_fault(void) { fputs("fault: the translated code reached what MIR leaves undefined\n", stderr); exit(134); }
_Noreturn void rt_abort(int kind) { fprintf(stderr, "abort %d\n", kind); exit(133); }

// A slice of the type T, over `count` elements at `pointer`.
#define SLICE(T, pointer, count) ((T){(uint8_t *)(pointer), (count)})

static void *room(size_t count, size_t size)
{
    void *p = malloc(count * size + 1);
    if (!p) { fputs("no memory\n", stderr); exit(1); }
    // Not zero: the translated code has to fill what it reads.
    for (size_t i = 0; i < count * size; i++) ((unsigned char *)p)[i] = 0xA5;
    return p;
}

static unsigned char *whole(const char *path, size_t *size)
{
    FILE *f = fopen(path, "rb");
    if (!f || fseek(f, 0, SEEK_END)) { perror(path); exit(1); }
    *size = (size_t)ftell(f);
    rewind(f);
    unsigned char *p = malloc(*size + 1);
    if (!p || fread(p, 1, *size, f) != *size) { perror(path); exit(1); }
    fclose(f);
    return p;
}
