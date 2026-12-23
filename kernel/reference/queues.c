/* What NEos's queue does for 2,000,000 puts and takes on one core. queues.rt prints ours, and the two have to be equal.
 * qpush, qpop and the lock are copied unchanged from NEos's kernel/kernel.c (commit d1ec3b33, 2026-12-23). Only the entry's type
 * differs: a number here, where NEos has a pointer to the waiting call. */
#include <stdio.h>
#include <stdint.h>
#include <stddef.h>
#define K_QUEUE 512
#define K_MAX_CORES 4
typedef uintptr_t kreq;
static inline void cpu_wfe(void) { }
static inline void cpu_sev(void) { }

static void spin_lock(int* v) {
    while (__atomic_exchange_n(v, 1, __ATOMIC_ACQUIRE))
        while (__atomic_load_n(v, __ATOMIC_RELAXED)) cpu_wfe();
}
static void spin_unlock(int* v) {
    __atomic_store_n(v, 0, __ATOMIC_RELEASE);
    cpu_sev();
}

static struct {
    kreq*    ring[K_QUEUE];
    unsigned head, tail;
    int      lock;
} g_q[K_MAX_CORES];

static int qpush(int core, kreq* r) {
    int ok = 0;
    spin_lock(&g_q[core].lock);
    if (g_q[core].tail - g_q[core].head < K_QUEUE) {
        g_q[core].ring[g_q[core].tail++ & (K_QUEUE - 1)] = r;
        ok = 1;
    }
    spin_unlock(&g_q[core].lock);
    return ok;
}
static kreq* qpop(int core) {
    kreq* r = NULL;
    if (__atomic_load_n(&g_q[core].head, __ATOMIC_RELAXED) ==
        __atomic_load_n(&g_q[core].tail, __ATOMIC_RELAXED)) return NULL;
    spin_lock(&g_q[core].lock);
    if (g_q[core].head != g_q[core].tail)
        r = g_q[core].ring[g_q[core].head++ & (K_QUEUE - 1)];
    spin_unlock(&g_q[core].lock);
    return r;
}

/* The counters start just below where 32 bits wrap. Whether a step puts or takes comes from a fixed row of numbers, which leans
 * to putting for 4,096 steps and then to taking, so that the ring gets full and empty many times. An entry is never 0. */
int main(void) {
    uint64_t seed = 1, put = 0, refused = 0, taken = 0, nothing = 0, sum = 0;
    g_q[1].head = g_q[1].tail = 0xfffffe00u;
    for (uint64_t i = 1; i <= 2000000; i++) {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        unsigned r = (unsigned)(seed >> 33) % 4;
        if ((i / 4096) % 2 == 0 ? r != 0 : r == 0) {
            if (qpush(1, (kreq*)(uintptr_t)i)) { put++; sum = sum * 31 + 1; } else { refused++; sum = sum * 31 + 2; }
        } else {
            uint64_t v = (uint64_t)(uintptr_t)qpop(1);
            if (v) taken++; else nothing++;
            sum = sum * 31 + 3 + v;
        }
        if (i % 50000 == 0)
            printf("%llu steps: %llu put, %llu refused, %llu taken, %llu times nothing, %u wait, sum %llu\n", (unsigned long long)i,
                (unsigned long long)put, (unsigned long long)refused, (unsigned long long)taken, (unsigned long long)nothing,
                g_q[1].tail - g_q[1].head, (unsigned long long)sum);
    }
    return 0;
}
