/* Boots four cores, and passes numbers between them through the proven queue, `queue/`, as mir2c.py translated it.
 *
 * The translated code only computes: `queue_put` and `queue_take` get the two counters as plain numbers. Everything that makes it
 * work between cores is here, in C that nobody proved, and follows NEos's kernel.c: the loads and stores of the counters with
 * their order (`load`, `store`), the lock that lets one writer in at a time (`spin_lock`), and how a core waits and is woken
 * (`wfe`, `sev`). See README.md. */
#include <stddef.h>
#include <stdint.h>
#include "kernel.h"

#define REGISTER(address) (*(volatile uint32_t*)(uintptr_t)(address))
#define GPFSEL1 REGISTER(0x3f200004)
#define GPFSEL2 REGISTER(0x3f200008)
#define GPSET0 REGISTER(0x3f20001c)
#define GPCLR0 REGISTER(0x3f200028)
#define MICROSECONDS REGISTER(0x3f003004)
#define GPPUD REGISTER(0x3f200094)
#define GPPUDCLK0 REGISTER(0x3f200098)
#define AUX(offset) REGISTER(0x3f215000 + (offset))

/* The mini UART, on pins 8 and 10 of the header, as in ../main.c. Only core 0 uses it. */
static void uart_start(void) {
    GPFSEL1 = (GPFSEL1 & ~(077u << 12)) | (022u << 12);
    GPPUD = 0;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = 3u << 14;
    for (volatile int i = 0; i < 150; i++) {}
    GPPUDCLK0 = 0;
    AUX(0x04) |= 1;
    AUX(0x60) = 0;
    AUX(0x44) = 0;
    AUX(0x4c) = 3;
    AUX(0x50) = 0;
    AUX(0x48) = 0xc6;
    AUX(0x68) = 270;
    AUX(0x60) = 3;
}

static void put(char c) {
    if (c == '\n') put('\r');
    while (!(AUX(0x54) & 0x20)) {}
    AUX(0x40) = (uint8_t)c;
}

static void say(const char* text) {
    while (*text) put(*text++);
}

static void hex(uint64_t value) {
    for (int shift = 60; shift >= 0; shift -= 4) put("0123456789abcdef"[(value >> shift) & 15]);
}

static void number(uint64_t value) {
    char digits[20];
    int n = 0;
    do { digits[n++] = (char)('0' + value % 10); value /= 10; } while (value);
    while (n) put(digits[--n]);
}

static void wait(uint32_t milliseconds) {
    for (uint32_t start = MICROSECONDS; MICROSECONDS - start < milliseconds * 1000;) {}
}

static void light(int on, uint32_t milliseconds) {
    if (on) GPSET0 = 1u << 29; else GPCLR0 = 1u << 29;
    wait(milliseconds);
}

/* The green light of the 3B+, with the same meanings as in ../main.c. */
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

/* ─── What the proofs leave to this file ──────────────────────────────── */

/* A load and a store of a word that another core stores and loads. On ARMv8.0 gcc makes `ldar` and `stlr` of these. */
static inline uint32_t load(const uint32_t* word) { return __atomic_load_n(word, __ATOMIC_ACQUIRE); }
static inline void store(uint32_t* word, uint32_t value) { __atomic_store_n(word, value, __ATOMIC_RELEASE); }

/* How a core waits, and how it is woken, as NEos's cpu_wfe and cpu_sev. */
static inline void cpu_wfe(void) { __asm__ volatile("wfe"); }
static inline void cpu_sev(void) { __asm__ volatile("dsb ish\n sev"); }

/* NEos's spin_lock: one swap, made of `ldaxr` and `stlxr` on this processor. */
static void spin_lock(int* lock) {
    while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE))
        while (__atomic_load_n(lock, __ATOMIC_RELAXED)) cpu_wfe();
}
static void spin_unlock(int* lock) {
    __atomic_store_n(lock, 0, __ATOMIC_RELEASE);
    cpu_sev();
}

/* NEos's g_q[core]: the ring, the two counters, and the writers' lock. */
typedef struct {
    uint64_t ring[512];
    uint32_t head, tail;
    int lock;
} queue;

#define RING(q) ((uint8_t*)(q)->ring), 512

/* The writer's side. It loads `head`, lets the proven step decide and write the entry, and then stores `tail`. Only one core may be
 * in here for a queue at a time. */
static int push_alone(queue* q, uint64_t value) {
    uint32_t head_seen = load(&q->head);
    core_option_Option_of_u32 step = queue_put((core_slice_MutSlice_of_usize){RING(q)}, head_seen, q->tail, value);
    if (step.tag == 0) return 0;
    store(&q->tail, step.u.v1.f0);
    cpu_sev();
    return 1;
}

/* The reader's side. It loads `tail`, lets the proven step read the entry, and then stores `head`. */
static int pop_alone(queue* q, uint64_t* value) {
    uint32_t tail_seen = load(&q->tail);
    queue_Taken step = queue_take((core_slice_RefSlice_of_usize){RING(q)}, q->head, tail_seen);
    if (step.tag == 0) return 0;
    *value = step.u.v1.f0;
    store(&q->head, step.u.v1.f1);
    cpu_sev();
    return 1;
}

/* NEos's qpush: any core may call it, and the lock lets one in at a time. */
static int qpush(queue* q, uint64_t value) {
#ifdef TEST_NO_LOCK
    return push_alone(q, value);
#else
    spin_lock(&q->lock);
    int ok = push_alone(q, value);
    spin_unlock(&q->lock);
    return ok;
#endif
}

/* NEos's qpop: a look without the lock first, and then the take under it. */
static int qpop(queue* q, uint64_t* value) {
    if (load(&q->head) == load(&q->tail)) return 0;
    spin_lock(&q->lock);
    int ok = pop_alone(q, value);
    spin_unlock(&q->lock);
    return ok;
}

/* ─── The cores ───────────────────────────────────────────────────────── */

#define CORES 4
#ifndef COUNT
#define COUNT 100000u
#endif

uint8_t stacks[CORES - 1][16384] __attribute__((aligned(16)));
extern void secondary_start(void);

static uint32_t alive[CORES], job[CORES], finished[CORES], writers_left;
static uint64_t taken[CORES], wrong[CORES];
static queue alone, shared;

enum { JOB_NONE, JOB_PUT_ALONE, JOB_TAKE_ALONE, JOB_PUT_SHARED, JOB_TAKE_SHARED };

/* Wakes a core that waits about every 0.2 ms even if a `sev` was missed, as NEos's event_stream_on. */
static void event_stream_on(void) {
    uint64_t v;
    __asm__ volatile("mrs %0, cntkctl_el1" : "=r"(v));
    v &= ~0xf4ull;
    v |= (11ull << 4) | (1ull << 2);
    __asm__ volatile("msr cntkctl_el1, %0\n isb" : : "r"(v));
}

/* Puts COUNT numbers, each with the core's number above them. A full ring makes it wait. */
static void put_all(int core, int with_lock) {
    for (uint64_t i = 0; i < COUNT; i++) {
        uint64_t value = ((uint64_t)core << 32) | i;
        while (!(with_lock ? qpush(&shared, value) : push_alone(&alone, value))) cpu_wfe();
    }
    __atomic_sub_fetch(&writers_left, 1, __ATOMIC_ACQ_REL);
    cpu_sev();
}

/* Takes until the writers are done and nothing waits. Each writer's numbers have to come in the order in which it put them. */
static void take_all(int core, int with_lock) {
    uint64_t next[CORES] = {0}, value = 0;
    for (;;) {
        /* Whether the writers are done is asked before the look into the queue, so that nothing put last is missed. */
        uint32_t left = load(&writers_left);
        if (with_lock ? qpop(&shared, &value) : pop_alone(&alone, &value)) {
            uint64_t from = value >> 32;
            if (from >= CORES || (value & 0xffffffffu) != next[from]) wrong[core]++;
            else next[from]++;
            taken[core]++;
            /* More came out than was ever put. Only a broken queue does that, and it would go on for a long time. */
            if (taken[core] > 4 * (uint64_t)COUNT) return;
        } else if (left == 0) {
            return;
        } else {
            cpu_wfe();
        }
    }
}

static void work(int core, uint32_t what) {
    if (what == JOB_PUT_ALONE) put_all(core, 0);
    if (what == JOB_TAKE_ALONE) take_all(core, 0);
    if (what == JOB_PUT_SHARED) put_all(core, 1);
    if (what == JOB_TAKE_SHARED) take_all(core, 1);
}

/* start.S calls this on cores 1 to 3. */
void secondary_main(uint64_t core) {
    event_stream_on();
    store(&alive[core], 1);
    cpu_sev();
    for (;;) {
        uint32_t what = load(&job[core]);
        if (what == JOB_NONE) { cpu_wfe(); continue; }
        work((int)core, what);
        store(&job[core], JOB_NONE);
        store(&finished[core], 1);
        cpu_sev();
    }
}

static void give(int core, uint32_t what) {
    store(&finished[core], 0);
    store(&job[core], what);
    cpu_sev();
}

static void until_finished(int core) {
    while (!load(&finished[core])) cpu_wfe();
}

void exception(uint64_t vector, uint64_t syndrome, uint64_t address, uint64_t fault) {
    say("\nEXCEPTION "); hex(vector); say(": ESR "); hex(syndrome); say(", ELR "); hex(address); say(", FAR "); hex(fault); say("\n");
    flash(FLASH_EXCEPTION);
}

/* What the translated code calls when it reaches what MIR leaves undefined, or aborts. The proofs say that the crate never does. */
_Noreturn void rt_fault(void) {
    say("\nFAULT\n");
    flash(FLASH_EXCEPTION);
}

_Noreturn void rt_abort(int kind) {
    say("\nABORT "); hex((uint64_t)kind); say("\n");
    flash(FLASH_EXCEPTION);
}

/* The compiler may call these for a struct that it copies or clears. */
void* memcpy(void* to, const void* from, size_t size) {
    for (size_t i = 0; i < size; i++) ((volatile uint8_t*)to)[i] = ((const uint8_t*)from)[i];
    return to;
}

void* memset(void* to, int byte, size_t size) {
    for (size_t i = 0; i < size; i++) ((volatile uint8_t*)to)[i] = (uint8_t)byte;
    return to;
}

static int failed;

static void check(int ok, const char* what) {
    if (ok) return;
    say("WRONG: "); say(what); say("\n");
    failed = 1;
}

/* On one core, with counters that are about to wrap: 512 fit and no more, and they come out in order. */
static void one_core(void) {
    static queue q;
    q.head = q.tail = 0xffffff00u;
#ifdef TEST_FAULT
    /* A ring that is too short for the code: the translated code has to stop at once. */
    queue_put((core_slice_MutSlice_of_usize){(uint8_t*)q.ring, 100}, q.head, q.tail, 0);
#endif
    uint64_t fit = 0, out = 0, value = 0, in_order = 1;
    while (fit < 2000 && push_alone(&q, 1000 + fit)) fit++;
    check(fit == 512, "a ring takes 512 entries");
    check(queue_count(q.head, q.tail) == 512, "512 wait");
    check(q.tail < q.head, "the tail has wrapped");
    check(!push_alone(&q, 7), "a full ring refuses");
    while (out < 2000 && pop_alone(&q, &value)) {
        if (value != 1000 + out) in_order = 0;
        out++;
    }
    check(out == 512, "512 come out");
    check(in_order == 1, "they come out in order");
    check(!pop_alone(&q, &value), "then nothing waits");
    check(queue_count(q.head, q.tail) == 0, "none wait");
    say("One core: "); number(fit); say(" fit and the next is refused, "); number(out); say(" come out in order, then nothing\n");
}

void kernel_main(void) {
    uint64_t level;
    __asm__("mrs %0, CurrentEL" : "=r"(level));
    uart_start();
    say("\nBooted at EL"); put((char)('0' + (level >> 2))); say("\n");
    event_stream_on();
    one_core();

    /* The other cores, as NEos's arch_smp_start lets them go: the address into the core's word, and an event. */
    int cores = 1;
    for (int c = 1; c < CORES; c++) {
        *(volatile uint64_t*)(uintptr_t)(0xd8 + 8 * c) = (uint64_t)(uintptr_t)secondary_start;
        __asm__ volatile("dsb sy\n sev");
        for (uint32_t start = MICROSECONDS; !load(&alive[c]) && MICROSECONDS - start < 1000000;) {}
        if (load(&alive[c])) cores++;
    }
    say("Cores that run: "); number((uint64_t)cores); say("\n");
    check(cores == CORES, "four cores run");
    if (cores != CORES) { say("FAIL\n"); flash(FLASH_FAIL); }

    /* One writer and one reader, with no lock at all. The counters wrap after 512 entries. */
    alone.head = alone.tail = 0xfffffe00u;
    store(&writers_left, 1);
    give(2, JOB_TAKE_ALONE);
    give(1, JOB_PUT_ALONE);
    until_finished(1);
    until_finished(2);
    say("Core 1 puts and core 2 takes, without a lock: "); number(taken[2]); say(" taken, "); number(wrong[2]); say(" out of order\n");
    check(taken[2] == COUNT && wrong[2] == 0, "all of them, in order");
    check(load(&alone.head) == load(&alone.tail), "none wait");
    check(load(&alone.tail) == 0xfffffe00u + COUNT, "the tail went on by one for each");

    /* NEos's way: any core puts, under the queue's lock, and the queue's own core takes. */
    taken[2] = wrong[2] = 0;
    store(&writers_left, 3);
    give(2, JOB_TAKE_SHARED);
    give(1, JOB_PUT_SHARED);
    give(3, JOB_PUT_SHARED);
    put_all(0, 1);
    until_finished(1);
    until_finished(3);
    until_finished(2);
#ifdef TEST_NO_LOCK
    say("Cores 0, 1 and 3 put WITHOUT the lock and core 2 takes: ");
#else
    say("Cores 0, 1 and 3 put under the lock and core 2 takes: ");
#endif
    number(taken[2]); say(" taken, "); number(wrong[2]);
    say(" out of order\n");
    check(taken[2] == 3 * (uint64_t)COUNT && wrong[2] == 0, "all of them, each core's in order");
    check(load(&shared.head) == load(&shared.tail), "none wait");
    check(load(&shared.tail) == 3 * COUNT, "the tail went on by one for each");

    say(failed ? "FAIL\n" : "PASS\n");
    if (failed) flash(FLASH_FAIL);
    flash(FLASH_PASS);
}
