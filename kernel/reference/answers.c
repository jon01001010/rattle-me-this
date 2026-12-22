/* Prints what gate_core.h answers, for the Rattle version to be compared with.
 * One line a case: the function, its arguments, its answer. Build: cc -O2 answers.c -o answers */
#include <stdio.h>
#include <stdint.h>
#define K_DOMAIN_NOBODY 0u
#define K_DOMAIN_NONE 0xFFFFFFFFu
#define K_DOMAIN_ALL 0xFFFFFFFEu
#define K_SHARE_MAX 8
#define K_OK 0
#define K_ERR_BAD_ARGS -7
#define K_ERR_OOM -9
#define K_ERR_REFUSED -11
#define K_RATE 6
#define K_FOREIGN_BUDGET 1000
#define K_MAX_DEPTH 32
#include "gate_core.h"
#define COUNT(a) (int)(sizeof(a) / sizeof *(a))
#define SYSTEM 100u

/* Rules N, D and F, written again from their words and not from the code. */
static int allowed(uint32_t d, int own, uint32_t f, int all, int n, const uint32_t* share) {
    int shared = all;
    for (int i = 0; i < n; i++) shared |= share[i] == d;
    if (own) return 1;                    /* a module always reaches its own functions */
    if (d == K_DOMAIN_NOBODY) return 0;   /* N */
    if (d == SYSTEM) return f == SYSTEM;  /* F */
    return f == d || (f == SYSTEM && shared); /* D */
}

int main(void) {
    static const uint32_t domains[] = {0, 1, 7, SYSTEM, K_DOMAIN_ALL, K_DOMAIN_NONE};
    static const uint32_t lists[][K_SHARE_MAX] = {{0}, {1}, {7}, {1, 7}, {0}, {9, 9, 9, 9, 9, 9, 9, 7}};
    static const int sizes[] = {0, 1, 1, 2, 1, 8};
    int cases = 0, wrong = 0;
    for (int d = 0; d < COUNT(domains); d++) for (int f = 0; f < COUNT(domains); f++)
    for (int own = 0; own < 2; own++) for (int all = 0; all < 2; all++) for (int l = 0; l < COUNT(sizes); l++) {
        int got = gate_visible(domains[d], SYSTEM, own, domains[f], all, sizes[l], lists[l]);
        printf("visible %u %u %d %u %d %d -> %d\n", domains[d], SYSTEM, own, domains[f], all, l, got);
        cases++; wrong += got != allowed(domains[d], own, domains[f], all, sizes[l], lists[l]);
    }
    for (int caller = 0; caller < 2; caller++) for (int fn = 0; fn < 2; fn++)
    for (int d = 0; d < COUNT(domains); d++) for (int l = 0; l < COUNT(sizes); l++) {
        uint8_t all = 0, n = (uint8_t)sizes[l]; uint32_t share[K_SHARE_MAX];
        for (int i = 0; i < K_SHARE_MAX; i++) share[i] = lists[l][i];
        int got = gate_share(caller, fn, &all, &n, share, domains[d]);
        printf("share %d %d %u %d -> %d %d %d\n", caller, fn, domains[d], l, got, all, n);
        cases++; wrong += n > K_SHARE_MAX || (got == K_OK && (!caller || !fn || domains[d] == 0));
    }
    fprintf(stderr, "%d cases, %d against the rules\n", cases, wrong);
    return wrong != 0;
}
