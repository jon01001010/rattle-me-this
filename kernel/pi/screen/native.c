/* A module's functions as machine code: the glue between the crate `native` (NEos's nb/nb_native.c, in Rattle), the code that it
 * makes, and the proven loop. Built in with -DNATIVE; run.c includes this file.
 *
 * The code only computes. Everything else stays where it was: a function is begun by whole::start, whole::call_in or a call from
 * another module, as before; when the code calls a name, the activation is marked as asking and whole::turn routes the call
 * (gate, clamp, bridge) exactly as for an interpreted module; when the code is done, its result is put on the stack and
 * whole::turn closes the activation. A trap ends it with whole::fall. So the tables never hold anything that the interpreter
 * would not have left there, but nothing proves that: the made code is tested against the interpreter, not proven.
 *
 * A module is compiled when one of its functions is first begun. If one of its functions can't be compiled, the whole module
 * stays with the interpreter. */
#define NAT_WORDS (12u << 20)                 /* 48 MB of code, for all modules; it is never given back */
#define NAT_TABLE 539904                      /* native::TABLE */
#define NAT_LIMIT 100
#define NAT_ENDED 100                         /* not a Turn of whole's: the activation ended below, `nat_ended` says how */

struct native_run {
    int64_t budget;                           /*  0: steps left */
    uint32_t* stack_end;                      /*  8 */
    core_option_Option_of_usize* map;         /* 16: the module's granules */
    uint8_t* bytes;                           /* 24 */
    uint64_t size;                            /* 32: bytes of its memory */
    uint32_t depth, depth_max;                /* 40, 44 */
    uint64_t floor;                           /* 48: the machine stack may not go below */
    uint32_t trap, ended;                     /* not read by the code */
    uint64_t nested;                          /* steps that what it called took: they are counted there */
    size_t who;
    uint64_t act;
};
_Static_assert(offsetof(struct native_run, floor) == 48 && offsetof(struct native_run, depth_max) == 44, "native.rt reads these");
_Static_assert(sizeof(core_option_Option_of_usize) == 16 && offsetof(core_option_Option_of_usize, u) == 8, "a granule's entry");

static uint32_t nat_code[NAT_WORDS] __attribute__((aligned(4096)));
static uint32_t nat_table[NAT_TABLE];
static uint32_t nat_n, nat_start[FUNCS], nat_deep[FUNCS];
static uint32_t* nat_of[MODS];                /* a module's code */
static uint8_t nat_state[MODS];               /* 0 not tried, 1 compiled, 2 left to the interpreter */
static struct ran nat_ended;
uint64_t nat_modules, nat_refused, nat_runs;
typedef int (*nat_entry_fn)(struct native_run*, const uint32_t* code, uint32_t* frame);

static struct ran until(uint64_t level);

static void nat_sync(const void* start, size_t len) {
    uint64_t ctr;
    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    size_t dline = 4u << ((ctr >> 16) & 15), iline = 4u << (ctr & 15);
    uintptr_t a, e = (uintptr_t)start + len;
    for (a = (uintptr_t)start & ~(dline - 1); a < e; a += dline) __asm__ volatile("dc cvau, %0" : : "r"(a) : "memory");
    __asm__ volatile("dsb ish" : : : "memory");
    for (a = (uintptr_t)start & ~(iline - 1); a < e; a += iline) __asm__ volatile("ic ivau, %0" : : "r"(a) : "memory");
    __asm__ volatile("dsb ish\n isb" : : : "memory");
}

extern uint32_t mem_refused[];

static void nat_trap(struct native_run* x, uint32_t kind, uint32_t fi, uint32_t arg) {
    (void)fi; (void)arg;
    if (!x->trap) x->trap = kind + 1;
}

/* A name that the kernel's own function answers, as NEos binds it: the proven loop routes the first call (gate, clamp), and when
 * that went to a native function whose numbers are plain, the answer is kept for this module's name. Later calls go straight to
 * the function, and are not counted against the caller's clamp. Kept until a module comes or goes (native_epoch). Not for the
 * functions that call in as their caller: those need their own activation. */
uint32_t native_epoch = 1;
uint64_t nat_direct;
static uint32_t nat_bound[HOSTS], nat_bound_at[HOSTS];

static void nat_learn(uint64_t level, size_t f) {
    const whole_Act* a = &acts[level];
    size_t g = progs[a->f0].f4 + a->f8;
    const struct service* s = &services[numbers[f]];
    if (g >= HOSTS || nat_state[a->f0] != 1) return;
    if ((s->name_len == 9 && memcmp(s->name, "host_call", 9) == 0) || (s->name_len == 9 && memcmp(s->name, "host_post", 9) == 0)) return;
    for (uint64_t k = 0; k < hosts[g].f0; k++) if (kinds[kinds_at[f] + k].tag != 0) return;
    nat_bound[g] = (uint32_t)f + 1;
    nat_bound_at[g] = native_epoch;
}

/* The code calls a name. As machine::act and whole::turn do it: the numbers are on the stack below `top`. */
static int nat_host(struct native_run* x, uint32_t hi, uint32_t* top, uint32_t fi) {
    whole_Act* a = &acts[x->act];
    const whole_Program* p = &progs[x->who];
    uint64_t sp = (uint64_t)(top - (stack + a->f3));
    if (hi >= p->f5) { nat_trap(x, 15, fi, 0); return 1; }
    const machine_Host* h = &hosts[p->f4 + hi];
    if (sp < h->f0) { nat_trap(x, 0, fi, 0); return 1; }
    if (h->f1 && sp - h->f0 >= STACK - a->f3) { nat_trap(x, 1, fi, 0); return 1; }
    a->f4 = sp; a->f8 = hi; a->f10 = 1;
    size_t g = p->f4 + hi;
    if (g < HOSTS && nat_bound_at[g] == native_epoch && nat_bound[g]) {
        /* (The activation says "asking" meanwhile: a function that calls in as the kernel begins above it, as a waking module does.) */
        size_t f = nat_bound[g] - 1;
        struct service* s = &services[numbers[f]];
        struct call c = {inside, x->who, top - h->f0, h->f0};
        budget = x->budget > 0 ? (uint64_t)x->budget : 0;
        uint64_t had = budget;
        s->calls++; service_calls++; nat_direct++;
        lately[lately_n++ % 8] = s;
        int32_t answer = s->fn ? s->fn(&c, s->op) : s->answer;
        x->nested += had - budget;
        x->budget = (int64_t)budget;
        if (given_up || acts_n != x->act + 1) { x->ended = 1; nat_ended = (struct ran){RAN_BUDGET, 0, 0, 0}; return 1; }
        acts[x->act].f10 = 0;
        if (h->f1) top[-(ptrdiff_t)h->f0] = (uint32_t)answer;
        return 0;
    }
    budget = x->budget > 0 ? (uint64_t)x->budget : 0;
    uint64_t before = budget;
    struct ran ran = until(x->act);
    x->nested += before - budget;
    x->budget = (int64_t)budget;
    x->size = pages[x->who] * 65536;
    if (ran.how == RAN_DONE && acts_n == x->act + 1) return 0;
    x->ended = 1;
    nat_ended = ran;
    return 1;
}

static int32_t nat_grow(struct native_run* x, uint32_t more) {
    const whole_Program* p = &progs[x->who];
    uint32_t old = (uint32_t)pages[x->who];
    if (more == 0) return (int32_t)old;
    if (more >= 0x80000000u) return -1;
    int ok = memory_grow(REF(core_option_Option_of_usize, maps + p->f8, p->f9), (uint8_t*)&pages[x->who], more);
    x->size = pages[x->who] * 65536;
    if (!ok) mem_refused[x->who]++;
    return ok ? (int32_t)old : -1;
}

/* An access that the code didn't do itself. The value read in the low half; above it 0, or why it stops (OutOfBounds 6, OutOfMemory 7). */
static uint64_t nat_mem(struct native_run* x, uint32_t addr, uint32_t sizeop, uint32_t value) {
    size_t n = sizeop & 255;
    uint8_t b[4] = {(uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24)};
    const whole_Program* p = &progs[x->who];
    if (sizeop & 256) {
        memory_Wrote wrote = memory_write(x->who, pages[x->who], MUT(core_option_Option_of_usize, maps + p->f8, p->f9),
                                          MUT(memory_Frame, frames, FRAMES), MUT(u8, bytes, sizeof bytes), addr, REF(u8, b, n));
        if (wrote.tag == 2) mem_refused[x->who]++;
        return wrote.tag == 0 ? 0 : wrote.tag == 1 ? 6ull << 32 : 7ull << 32;
    }
    b[0] = b[1] = b[2] = b[3] = 0;
    if (mem_get(x->who, addr, b, n) != 0) return 6ull << 32;
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

/* A word for f32: the interpreter's own. */
static void nat_real(struct native_run* x, uint32_t op, uint32_t* top) {
    static const uint8_t which[19] = {0, 1, 2, 3, 4, 5, 6, 0, 0, 7, 11, 12, 13, 14, 15, 16, 8, 9, 10};
    (void)x;
    uint64_t sp = (uint64_t)(top - stack);
    words_Real word = {which[op - 60]};
    steps_reals(word, MUT(u32, stack, STACK), (uint8_t*)&sp, 0);
}

/* A word for numbers of 64 bits: the interpreter's own. 0, 1 for a division by 0, 2 for the least number by -1. */
static uint32_t nat_pair(struct native_run* x, uint32_t op, uint32_t* top) {
    (void)x;
    uint64_t sp = (uint64_t)(top - stack);
    words_Did did = words_pair((uint8_t)op, MUT(u32, stack, STACK), (uint8_t*)&sp, 0);
    return did.tag == 4 ? 1 : did.tag == 5 ? 2 : 0;
}

/* Compiles a module. 1: its functions are machine code now. */
static int nat_make(size_t who) {
    const whole_Program* p = &progs[who];
    if (nat_n == 0) {
        nat_n = native_entry(MUT(u32, nat_code, NAT_WORDS));
        if (nat_n == 0) return 0;
        nat_sync(nat_code, nat_n * 4);
    }
    uint64_t lits[7] = {(uint64_t)(uintptr_t)(globals + p->f6), (uint64_t)(uintptr_t)nat_trap, (uint64_t)(uintptr_t)nat_host,
                        (uint64_t)(uintptr_t)nat_grow, (uint64_t)(uintptr_t)nat_mem, (uint64_t)(uintptr_t)nat_real,
                        (uint64_t)(uintptr_t)nat_pair};
    uint32_t* to = nat_code + nat_n;
    native_Made made = native_compile(
        REF(u8, code + p->f0, p->f1), REF(u32, ends + p->f0, p->f1), REF(u32, elses + p->f0, p->f1), REF(machine_Func, funcs + p->f2, p->f3),
        REF(machine_Host, hosts + p->f4, p->f5), p->f7, MUT(u32, to, NAT_WORDS - nat_n), MUT(u32, nat_table, NAT_TABLE),
        REF(u32, (const uint32_t*)lits, 14), MUT(u32, nat_start + p->f2, p->f3), MUT(u32, nat_deep + p->f2, p->f3));
    if (made.f0 == 0) {
        nat_refused++;
#ifdef NATIVE_SAYS
        say("native: "); say_bytes((const uint8_t*)mods[who].name, mods[who].name_len); say(" stays interpreted: reason ");
        say_number(made.f1); say(" in function "); say_number(made.f2); say("\n");
#endif
        return 0;
    }
    nat_sync(to, made.f0 * 4ull);
    nat_of[who] = to;
    nat_n += made.f0;
    nat_modules++;
    return 1;
}

/* A module comes or goes in this slot: what was made for it counts no more. */
void native_forget(size_t who) { if (who < MODS) { nat_state[who] = 0; nat_of[who] = NULL; } }

/* Is the newest activation a module's function that has just begun, and is there machine code for it? */
static int nat_fresh(void) {
    if (acts_n == 0) return 0;
    const whole_Act* a = &acts[acts_n - 1];
    if (a->f9 || a->f10 || a->f6 != 1 || calls[a->f5].f1 != 0 || progs[a->f0].f10) return 0;
    size_t who = a->f0;
    if (nat_state[who] == 0) nat_state[who] = nat_make(who) ? 1 : 2;
    return nat_state[who] == 1;
}

/* Runs it. What comes back is a Turn, as if whole::turn had run the function to its end. */
static whole_Turn nat_go(void) {
    whole_Turn t = {0};
    uint64_t mine = acts_n - 1;
    whole_Act* a = &acts[mine];
    size_t who = a->f0;
    const whole_Program* p = &progs[who];
    machine_Running* r = &calls[a->f5];
    size_t f = p->f2 + r->f0;
    uintptr_t here = (uintptr_t)__builtin_frame_address(0);
    struct native_run x = {(int64_t)budget, stack + STACK, maps + p->f8, bytes, pages[who] * 65536, 0, (uint32_t)(CALLS - a->f5),
                           here > 0x50000 ? here - 0x40000 : 0x10000, 0, 0, 0, who, mine};
    uint64_t before = budget;
    nat_runs++;
    int stopped = ((nat_entry_fn)(uintptr_t)nat_code)(&x, nat_of[who] + nat_start[f], stack + a->f3 + r->f2);
    budget = x.budget > 0 ? (uint64_t)x.budget : 0;
    steps_taken += before - budget > x.nested ? before - budget - x.nested : 0;
    if (x.ended) { t.tag = NAT_ENDED; return t; }
    if (!stopped) {
        /* Done: the interpreter finds the function at its end, with its result on the stack, and closes it. */
        a = &acts[mine];
        r->f1 = funcs[f].f1;
        a->f4 = r->f2 + (funcs[f].f4 ? 1 : 0);
        uint64_t left = 2;
        return turn(&left);
    }
    if (x.trap == NAT_LIMIT + 1) { budget = 0; t.tag = 4; return t; }
    int fell = whole_fall(REF(whole_Act, acts, ACTS), (uint8_t*)&acts_n, REF(route_Open, path, PATH), (uint8_t*)&depth,
                          REF(whole_Bridge, bridges, mods_n), MUT(usize, marks, mods_n));
    t.tag = fell ? 9 : 2;
    if (fell) t.u.v9.f0.tag = x.trap - 1; else t.u.v2.f0.tag = x.trap - 1;
    return t;
}
