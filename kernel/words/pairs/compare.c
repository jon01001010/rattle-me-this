/* Compares words::pair, as translated to C, with the cases of NEos's interpreter: every word, on chosen and on random numbers.
 * 0 and one line when all are the same. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "words64.h"
#define CELLS(p, n) ((core_slice_MutSlice_of_u32){(uint8_t*)(p), (uint64_t)(n)})

/* NEos's cases: 0 done, 1 a trap, 2 no such word, 3 too few on the stack. */
static int neos(int op, int32_t* stack, size_t* sp, size_t sp_base, char* trap_msg) {
    struct { const char* name; } fn = {"f"}, *f = &fn;
    size_t trap_msg_sz = 64;
    int trap = 0;
#define POP() (stack[--*sp])
#define PUSH(v) (stack[(*sp)++] = (int32_t)(v))
#define NEED(n) do { if (*sp - sp_base < (size_t)(n)) return 3; } while (0)
    switch (op) {
#include "neos_cases.inc"
        default: return 2;
    }
done:
    return trap;
}

_Noreturn void rt_fault(void) { printf("rt_fault\n"); exit(2); }
_Noreturn void rt_abort(int kind) { printf("rt_abort\n"); exit(2); }

static uint64_t seed = 88172645463325252ull;
static uint64_t next(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed; }

static const uint64_t chosen[] = {
    0, 1, 2, 3, 31, 32, 33, 63, 64, 65, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x100000000ull, 0x7FFFFFFFFFFFFFFFull, 0x8000000000000000ull,
    0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFEull, 0x8000000000000001ull,
    0x3FF0000000000000ull, 0xBFF0000000000000ull, 0x3FE0000000000000ull, 0xBFE0000000000000ull, 0x3FF8000000000000ull, 0x4004000000000000ull,
    0xC004000000000000ull, 0x7FF0000000000000ull, 0xFFF0000000000000ull, 0x7FF8000000000000ull, 0x7FF0000000000001ull, 0xFFF8000000000123ull,
    0x0000000000000001ull, 0x000FFFFFFFFFFFFFull, 0x0010000000000000ull, 0x7FEFFFFFFFFFFFFFull, 0x41DFFFFFFFC00000ull, 0x41E0000000000000ull,
    0xC1E0000000000000ull, 0xC1E0000000200000ull, 0x41EFFFFFFFE00000ull, 0x41F0000000000000ull, 0x43E0000000000000ull, 0xC3E0000000000000ull,
    0x43F0000000000000ull, 0x43DFFFFFFFFFFFFFull, 0x4330000000000000ull, 0x4340000000000000ull, 0x432FFFFFFFFFFFFFull, 0x3FDFFFFFFFFFFFFFull,
    0x47EFFFFFE0000000ull, 0x47EFFFFFF0000000ull, 0x36A0000000000000ull, 0x3690000000000000ull, 0x7F800000, 0x7FC00000, 0xFF800001, 0x3F800000,
    0x00000001, 0x80000000, 0x7F7FFFFF,
};
#define CHOSEN (sizeof chosen / sizeof chosen[0])

static long differ, ran;
static void one(int op, uint64_t a, uint64_t b, size_t under) {
    int32_t s1[8] = {0x11111111, 0x22222222}, s2[8];
    size_t n = words_takes((uint8_t)op), sp = 2;
    if (n == 1) s1[sp++] = (int32_t)a;
    if (n >= 2) { s1[sp++] = (int32_t)a; s1[sp++] = (int32_t)(a >> 32); }
    if (n == 4) { s1[sp++] = (int32_t)b; s1[sp++] = (int32_t)(b >> 32); }
    if (n == 0) { s1[sp++] = (int32_t)a; s1[sp++] = (int32_t)b; }
    sp -= under;                                    /* (one cell too few, to see the same refusal) */
    memcpy(s2, s1, sizeof s1);
    size_t sp1 = sp, sp2 = sp;
    char msg[64] = "";
    int want = neos(op, s1, &sp1, 2, msg);
    uint64_t sp2w = sp2;
    words_Did did = words_pair((uint8_t)op, CELLS(s2, 8), (uint8_t*)&sp2w, 2);
    sp2 = sp2w;
    /* Done, Unknown, Underflow, Overflow, ByZero, TooLarge */
    int got = did.tag == 0 ? 0 : did.tag == 1 ? 2 : did.tag == 2 ? 3 : did.tag == 3 ? 4 : 1;
    int same = want == got;
    if (same && want == 0) same = sp1 == sp2 && memcmp(s1, s2, sp1 * 4) == 0;
    if (same && want == 1) same = (did.tag == 4) == (strstr(msg, "div by zero") != NULL);
    ran++;
    if (!same && differ++ < 20)
        printf("DIFFERENT: word %d a %016llx b %016llx: NEos %d sp %zu top %08x %08x, here %d sp %zu top %08x %08x\n", op,
               (unsigned long long)a, (unsigned long long)b, want, sp1, (unsigned)s1[sp1 - 1], (unsigned)s1[sp1 - 2], got, sp2,
               (unsigned)s2[sp2 - 1], (unsigned)s2[sp2 - 2]);
}

int main(int argc, char** argv) {
    long random = argc > 1 ? atol(argv[1]) : 200000;
    for (int op = 0; op < 256; op++) {
        if (op < 81 && op != 0) continue;           /* (the old words are `words` and `steps`; 0 stands for them here) */
        for (size_t i = 0; i < CHOSEN; i++)
            for (size_t j = 0; j < CHOSEN; j++) one(op, chosen[i], chosen[j], 0);
        one(op, 5, 7, 1);
        for (long k = 0; k < random; k++) {
            uint64_t a = next(), b = next();
            /* Half of them near each other and of middling size, where sums, differences and rounding do something. */
            if (k & 1) { a = (a & 0x800FFFFFFFFFFFFFull) | ((uint64_t)(1023 + (int)(next() % 120) - 60) << 52);
                         b = (b & 0x800FFFFFFFFFFFFFull) | ((uint64_t)(1023 + (int)(next() % 120) - 60) << 52); }
            if ((k & 7) == 2) b &= 127;
            one(op, a, b, 0);
        }
    }
    printf("%ld cases, %ld different\n", ran, differ);
    return differ != 0;
}
