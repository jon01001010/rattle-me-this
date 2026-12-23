// Runs the proven queue between threads of this computer: stress COUNT
// queue.c is `put` and `take` as mir2c.py translated them. What makes them work between threads is here and unproven, and is the
// same as in ../pi/cores/main.c: the loads and stores of the counters with their order, and the lock for more than one writer.
#include <pthread.h>
#include <sched.h>
#include "../arm/tests/hosted.h"
#include "queue.c"

typedef struct { uint64_t ring[512]; uint32_t head, tail; int lock; } queue;

static inline uint32_t load(const uint32_t *word) { return __atomic_load_n(word, __ATOMIC_ACQUIRE); }
static inline void store(uint32_t *word, uint32_t value) { __atomic_store_n(word, value, __ATOMIC_RELEASE); }

static void spin_lock(int *lock)
{
    while (__atomic_exchange_n(lock, 1, __ATOMIC_ACQUIRE))
        while (__atomic_load_n(lock, __ATOMIC_RELAXED)) sched_yield();
}
static void spin_unlock(int *lock) { __atomic_store_n(lock, 0, __ATOMIC_RELEASE); }

static int push_alone(queue *q, uint64_t value)
{
    uint32_t head_seen = load(&q->head);
    core_option_Option_of_u32 step = queue_put(SLICE(core_slice_MutSlice_of_usize, q->ring, 512), head_seen, q->tail, value);
    if (step.tag == 0) return 0;
    store(&q->tail, step.u.v1.f0);
    return 1;
}

static int pop_alone(queue *q, uint64_t *value)
{
    uint32_t tail_seen = load(&q->tail);
    queue_Taken step = queue_take(SLICE(core_slice_RefSlice_of_usize, q->ring, 512), q->head, tail_seen);
    if (step.tag == 0) return 0;
    *value = step.u.v1.f0;
    store(&q->head, step.u.v1.f1);
    return 1;
}

static int qpush(queue *q, uint64_t value)
{
    spin_lock(&q->lock);
    int ok = push_alone(q, value);
    spin_unlock(&q->lock);
    return ok;
}

#define WRITERS 3
static queue q;
static uint64_t count, taken, wrong, was_full, was_empty;
static uint32_t writers_left;
static int with_lock;

static void *writer(void *arg)
{
    uint64_t me = (uint64_t)(uintptr_t)arg, full = 0;
    for (uint64_t i = 0; i < count; i++)
        while (!(with_lock ? qpush(&q, me << 32 | i) : push_alone(&q, me << 32 | i))) { full++; sched_yield(); }
    __atomic_add_fetch(&was_full, full, __ATOMIC_RELAXED);
    __atomic_sub_fetch(&writers_left, 1, __ATOMIC_ACQ_REL);
    return 0;
}

// The reader takes without the lock, also beside several writers: the proof needs the lock only between writers.
static void *reader(void *arg)
{
    uint64_t next[WRITERS] = {0}, value = 0;
    for (;;) {
        uint32_t left = load(&writers_left);
        if (pop_alone(&q, &value)) {
            uint64_t from = value >> 32;
            if (from >= WRITERS || (value & 0xffffffffu) != next[from]) wrong++;
            else next[from]++;
            if (++taken > 4 * WRITERS * count) return 0;
        } else if (left == 0) {
            return 0;
        } else {
            was_empty++;
            sched_yield();
        }
    }
}

static int run(int writers, uint32_t from)
{
    pthread_t r, w[WRITERS];
    for (size_t i = 0; i < 512; i++) q.ring[i] = 0xA5A5A5A5A5A5A5A5ull;
    q.head = q.tail = from;
    q.lock = 0;
    taken = wrong = was_full = was_empty = 0;
    with_lock = writers > 1;
    writers_left = (uint32_t)writers;
    if (pthread_create(&r, 0, reader, 0)) return 1;
    for (int i = 0; i < writers; i++) if (pthread_create(&w[i], 0, writer, (void *)(uintptr_t)i)) return 1;
    for (int i = 0; i < writers; i++) pthread_join(w[i], 0);
    pthread_join(r, 0);
    int good = taken == (uint64_t)writers * count && wrong == 0 && q.head == q.tail && q.tail == (uint32_t)(from + (uint64_t)writers * count);
    printf("%d writer%s, 1 reader: %llu taken, %llu out of order, %s\n", writers, writers > 1 ? "s under the lock" : " without a lock",
        (unsigned long long)taken, (unsigned long long)wrong, good ? "good" : "WRONG");
    fprintf(stderr, "    the ring was full %llu times and empty %llu times\n", (unsigned long long)was_full, (unsigned long long)was_empty);
    return !good;
}

int main(int argc, char **argv)
{
    count = argc > 1 ? strtoull(argv[1], 0, 10) : 1000000;
    // The counters start just below where 32 bits wrap.
    int bad = run(1, 0xfffffe00u);
    bad |= run(WRITERS, 0xfffffff0u);
    puts(bad ? "FAIL" : "PASS");
    return bad;
}
