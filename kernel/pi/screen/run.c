/* Runs a module's function through the proven loop: whole::start, then whole::turn until it is done, with whole::resume after
 * each native function. This file only hands the tables over and carries the native functions' answers: every step of a module,
 * every call between modules, and every byte that crosses between them is the crates' work.
 *
 * A native function may itself call a module's function (NEos's host_call, and the USB module that is asked for a key): then
 * whole::call_in begins it above the native function's activation, on the same stack and in the same list of open calls, and this
 * file takes turns again until it is done. When a call goes to a module that waits, the loop says so before anything is counted:
 * the module's own init runs then, and the call goes again. */
#include "glue.h"
#include "input.h"

extern uint8_t code[];
extern uint32_t ends[], elses[];
extern uint64_t code_n;
extern machine_Func funcs[];
extern uint64_t funcs_n;
extern machine_Host hosts[];
extern uint32_t host_names[];
extern uint64_t hosts_n;
extern registry_Module modules[];
extern gate_Place places[];
extern clamp_Count counts[];
extern uint64_t pages[];
extern whole_Bridge bridges[];
extern uint64_t kinds_at[], offers_n, kinds_n, maps_n, globals_n;
extern bridge_Kind kinds[];
extern core_option_Option_of_usize maps[];
extern memory_Frame frames[];
extern uint8_t bytes[FRAMES * 4096ull];
extern uint32_t globals[];

/* What is open: load.c hands these to the crate `load` too, when a module comes or goes meanwhile. */
uint32_t stack[STACK], locals[LOCALS];
machine_Running calls[CALLS];
whole_Act acts[ACTS];
route_Open path[PATH];
bridge_Piece carried_pieces[ACTS * 4];
whole_Carried jobs[ACTS];
uint64_t marks[MODS], acts_n;
uint32_t depth;
static steps_Area areas[CALLS * 32];
static uint8_t stage[16384];
static route_Allow allowed[1];

uint64_t steps_taken, turns_taken, service_calls, woken_n;
static const struct service* lately[8];
static unsigned lately_n;

const char* trap_name(int trap) {
    static const char* const names[] = {
        "Underflow", "Overflow", "BadLocal", "BadGlobal", "ByZero", "TooLarge", "OutOfBounds", "OutOfMemory", "TooNested", "StrayElse",
        "BadLabel", "Unknown", "Truncated", "TooLong", "TooDeep", "BadFunction", "NoResult", "Malformed",
    };
    return trap >= 0 && trap < 18 ? names[trap] : "?";
}

const char* ran_text(const struct ran* ran) {
    return ran->how == RAN_TRAPPED ? trap_name(ran->detail) : ran->how == RAN_STOPPED ? refusal_name(ran->detail)
         : ran->how == RAN_BUDGET ? "out of steps" : ran->how == RAN_FULL ? "no room in the bridge" : "not started";
}

const char* refusal_name(int refusal) {
    static const char* const names[] = {
        "Nothing", "Several", "NotReady", "Dead", "BadArgs", "OverBudget", "ChangesAnother", "NotListed", "TooDeep",
    };
    return refusal >= 0 && refusal < 9 ? names[refusal] : "?";
}

uint64_t mem_size(size_t who) { return pages[who] * 65536; }

int mem_get(size_t who, uint32_t addr, uint8_t* to, size_t n) {
    uint64_t size = pages[who] * 65536;
    if (addr > size || n > size - addr) return -1;
    const core_option_Option_of_usize* map = maps + progs[who].f8;
    for (size_t i = 0; i < n; i++) {
        uint64_t a = (uint64_t)addr + i;
        const core_option_Option_of_usize* g = &map[a / 4096];
        to[i] = g->tag == 1 ? bytes[g->u.v1.f0 * 4096 + a % 4096] : 0;
    }
    return 0;
}

size_t mem_text(size_t who, uint32_t addr, char* to, size_t max) {
    size_t n = 0;
    uint8_t b;
    while (n + 1 < max && mem_get(who, addr + (uint32_t)n, &b, 1) == 0 && b) to[n++] = (char)b;
    to[n] = 0;
    return n;
}

int mem_put(size_t who, uint32_t addr, const uint8_t* from, size_t n) {
    if (n == 0) return 0;
    memory_Wrote wrote = memory_write(who, pages[who], MUT(core_option_Option_of_usize, maps + progs[who].f8, progs[who].f9),
                                      MUT(memory_Frame, frames, FRAMES), MUT(u8, bytes, sizeof bytes), addr, REF(u8, from, n));
    return wrote.tag == 0 ? 0 : -1;
}

static whole_Turn turn(uint64_t* left) {
    return whole_turn(
        REF(u8, code, code_n), REF(u32, ends, code_n), REF(u32, elses, code_n), REF(machine_Func, funcs, funcs_n),
        REF(machine_Host, hosts, hosts_n), REF(u32, host_names, hosts_n), REF(whole_Program, progs, mods_n),
        REF(registry_Module, modules, mods_n), REF(gate_Place, places, mods_n), REF(gate_Function, functions, offers_n),
        REF(usize, name_first, NAMES + 1), REF(usize, name_next, offers_n), REF(route_Shape, shapes, offers_n),
        REF(route_Allow, allowed, 0), REF(usize, numbers, offers_n), MUT(clamp_Count, counts, mods_n),
        (uint32_t)(milliseconds() / 1000), REF(whole_Bridge, bridges, mods_n), REF(bridge_Kind, kinds, kinds_n), REF(usize, kinds_at, offers_n),
        MUT(usize, pages, mods_n), MUT(core_option_Option_of_usize, maps, maps_n), MUT(memory_Frame, frames, FRAMES),
        MUT(u8, bytes, sizeof bytes), MUT(usize, marks, mods_n), MUT(bridge_Piece, carried_pieces, ACTS * 4), MUT(whole_Carried, jobs, ACTS),
        MUT(u8, stage, sizeof stage), MUT(u32, globals, globals_n), MUT(u32, stack, STACK), MUT(machine_Running, calls, CALLS),
        MUT(u32, locals, LOCALS), MUT(steps_Area, areas, CALLS * 32), MUT(whole_Act, acts, ACTS), (uint8_t*)&acts_n,
        MUT(route_Open, path, PATH), (uint8_t*)&depth, (uint8_t*)left);
}

static whole_Turn resume(int returns, uint32_t value) {
    core_option_Option_of_u32 answer = {returns ? 1u : 0u, {{value}}};
    return whole_resume(
        REF(machine_Func, funcs, funcs_n), REF(machine_Host, hosts, hosts_n), REF(u32, host_names, hosts_n), REF(whole_Program, progs, mods_n),
        REF(gate_Place, places, mods_n), REF(gate_Function, functions, offers_n), REF(usize, numbers, offers_n), REF(whole_Bridge, bridges, mods_n),
        REF(usize, pages, mods_n), MUT(core_option_Option_of_usize, maps, maps_n), MUT(memory_Frame, frames, FRAMES), MUT(u8, bytes, sizeof bytes),
        MUT(usize, marks, mods_n), REF(bridge_Piece, carried_pieces, ACTS * 4), REF(whole_Carried, jobs, ACTS), MUT(u8, stage, sizeof stage),
        MUT(u32, stack, STACK), REF(machine_Running, calls, CALLS), REF(u32, locals, LOCALS), MUT(whole_Act, acts, ACTS),
        (uint8_t*)&acts_n, REF(route_Open, path, PATH), (uint8_t*)&depth, answer);
}

static whole_Called call_in(enum in_name as, uint32_t name, const uint32_t* args, const uint8_t* is_text, size_t n, uint64_t total) {
    core_option_Option_of_usize own = {as == AS_KERNEL ? 1u : 0u, {{0}}};      /* module 0 is the native one */
    return whole_call_in(
        REF(machine_Func, funcs, funcs_n), REF(machine_Host, hosts, hosts_n), REF(u32, host_names, hosts_n), REF(whole_Program, progs, mods_n),
        REF(registry_Module, modules, mods_n), REF(gate_Place, places, mods_n), REF(gate_Function, functions, offers_n),
        REF(usize, name_first, NAMES + 1), REF(usize, name_next, offers_n), REF(route_Shape, shapes, offers_n),
        REF(route_Allow, allowed, 0), REF(usize, numbers, offers_n), MUT(clamp_Count, counts, mods_n),
        (uint32_t)(milliseconds() / 1000), REF(whole_Bridge, bridges, mods_n), REF(usize, pages, mods_n),
        MUT(core_option_Option_of_usize, maps, maps_n), MUT(memory_Frame, frames, FRAMES), MUT(u8, bytes, sizeof bytes),
        MUT(usize, marks, mods_n), REF(bridge_Piece, carried_pieces, ACTS * 4), MUT(whole_Carried, jobs, ACTS), REF(u8, stage, sizeof stage),
        MUT(u32, stack, STACK), MUT(machine_Running, calls, CALLS), MUT(u32, locals, LOCALS), MUT(whole_Act, acts, ACTS),
        (uint8_t*)&acts_n, MUT(route_Open, path, PATH), (uint8_t*)&depth, own, name, REF(u32, args, n), REF(bool, is_text, n), total);
}

/* The most steps that one call from the script, with all that it calls, may take. */
#ifndef BUDGET
#define BUDGET 300000000ull
#endif
static uint64_t budget;
static int inside;              /* how many calls of `run_function` are under way */
static int given_up;            /* the steps are used up: nothing runs any more, and all of them end */

/* NEos gives a module whose header says `// budget: N` N steps for a call of it, in place of the usual (nb_runtime_set_budget in its
 * shell: a picture's decoder needs them). Here the steps of a call from outside are one sum, so a call of such a module adds its N
 * to what is left. 0: the module names none. */
static const uint8_t* budget_text[MODS];
static uint64_t budget_named[MODS];
static uint64_t own_budget(size_t who) {
    if (who >= MODS) return 0;
    if (budget_text[who] != mods[who].text) {
        char v[24];
        uint64_t n = 0;
        int len = header_get(&mods[who], "budget", v, sizeof v);
        for (int i = 0; i < len && v[i] >= '0' && v[i] <= '9' && n < 4000000000ull; i++) n = n * 10 + (uint64_t)(v[i] - '0');
        budget_named[who] = n < 2147483648ull ? n : 0;       /* as NEos's atoi: what does not fit an int is not a budget */
        budget_text[who] = mods[who].text;
    }
    return budget_named[who];
}

/* Out of steps. Says who was running, and gives all of it up. */
static void abandon(void) {
    say("\nout of steps in:");
    for (uint64_t a = 0; a < acts_n; a++) {
        const struct module* m = &mods[acts[a].f0];
        say(" "); say_bytes((const uint8_t*)m->name, m->name_len); say(".");
        if (acts[a].f0 == 0) say("(native)"); else say_function(acts[a].f0, acts[a].f1);
    }
    say("; the last native calls:");
    for (int k = 0; k < 8; k++) {
        const struct service* s = lately[(lately_n + (unsigned)k) % 8];
        if (s) { say(" "); say_bytes((const uint8_t*)s->name, s->name_len); }
    }
    say("\n");
    whole_give_up(REF(route_Open, path, PATH), (uint8_t*)&depth, (uint8_t*)&acts_n, REF(whole_Bridge, bridges, mods_n), MUT(usize, marks, mods_n));
    given_up = 1;
}

/* A module that waited: it is ready from here on, and its init runs first. As in NEos, one that does not finish is said, and the
 * call that woke the module goes on. */
static void wake(size_t who) {
    modules[who].f1.tag = READY;
    woken_n++;
    long f = init_function(who);
    if (f < 0) return;
    uint64_t start = milliseconds(), steps = steps_taken, turns = turns_taken;
    struct ran ran = run_function(AS_KERNEL, f, NULL, 0, NULL);
    uint64_t took = milliseconds() - start;
    if (ran.how == RAN_DONE && took < 500) return;
    say("wake: "); say_bytes((const uint8_t*)mods[who].name, mods[who].name_len); say("'s init took "); say_number(took); say(" ms, ");
    say_number(steps_taken - steps); say(" steps, "); say_number(turns_taken - turns); say(" turns");
    if (ran.how != RAN_DONE) { say(", and did not finish: "); say(ran_text(&ran)); }
    say("\n");
}

int run_has_module(size_t who) {
    for (uint64_t a = 0; a < acts_n; a++) if (acts[a].f0 == who) return 1;
    return 0;
}

#define ALL (~0ull)
#ifdef NATIVE
#include "native.c"
#endif

/* Turn after turn, until the function that was begun last is done or stopped; or, for machine code that has called a name, until
 * its activation `level` is the newest again and has its answer. */
static uint8_t stopped[MODS];
static int stopped_any;

static struct ran until(uint64_t level) {
    struct ran ran = {RAN_DONE, 0, 0, 0};
    for (;;) {
        if (level != ALL && acts_n == level + 1 && !acts[level].f10) return ran;
        uint64_t left = budget > 100000000 ? 100000000 : budget, before = left, open = acts_n;
#ifdef NATIVE
        whole_Turn t = nat_fresh() ? nat_go() : turn(&left);
        if (t.tag == NAT_ENDED) return nat_ended;
#else
        whole_Turn t = turn(&left);
#endif
        steps_taken += before - left;
        budget -= before - left;
        for (uint64_t k = open; k < acts_n && k < ACTS; k++) budget += own_budget(acts[k].f0);
        /* What stopped never put back what it took of its own stack (C's, in a translated module): NAME__nb_after_trap, below. */
        if (t.tag == 2 || t.tag == 9)
            for (uint64_t k = acts_n; k < open && k < ACTS; k++) { stopped[acts[k].f0] = 1; stopped_any = 1; }
        turns_taken++;
        const core_option_Option_of_u32* value = NULL;
        switch (t.tag) {
        case 0: continue;
        case 1: value = &t.u.v1.f0; break;                                                    /* Done */
        case 8: value = &t.u.v8.f0; break;                                                    /* Answered */
        case 2: ran.how = RAN_TRAPPED; ran.detail = (int)t.u.v2.f0.tag; return ran;
        case 9: ran.how = RAN_TRAPPED; ran.detail = (int)t.u.v9.f0.tag; return ran;           /* Failed */
        case 3: ran.how = RAN_STOPPED; ran.detail = (int)t.u.v3.f0.tag; return ran;
        case 10: ran.how = RAN_STOPPED; ran.detail = (int)t.u.v10.f0.tag; return ran;         /* Barred */
        case 4:
            if (budget > 0) continue;
            abandon();
            ran.how = RAN_BUDGET;
            return ran;
        case 5: {
            /* A native function is asked for. Its numbers are the newest activation's part of the stack. */
            size_t f = t.u.v5.f0;
            struct service* s = &services[numbers[f]];
            const whole_Act* top = &acts[acts_n - 1];
            struct call c = {inside, acts[acts_n - 2].f0, stack + top->f3, top->f4};
#ifdef NATIVE
            if (level != ALL && acts_n == level + 2) nat_learn(level, f);
#endif
            usb_between();        /* (it comes back with the stack and `c` as they are: its own calls are above, and done) */
            s->calls++;
            service_calls++;
            lately[lately_n++ % 8] = s;
            int32_t answer = s->fn ? s->fn(&c, s->op) : s->answer;
            if (given_up) { ran.how = RAN_BUDGET; return ran; }
            resume(shapes[f].f1, (uint32_t)answer);
            continue;
        }
        case 7:
            wake(t.u.v7.f0);
            if (given_up) { ran.how = RAN_BUDGET; return ran; }
            continue;
        default: ran.how = RAN_BAD; return ran;
        }
        ran.has_value = value->tag == 1;
        ran.value = ran.has_value ? value->u.v1.f0 : 0;
        return ran;
    }
}

/* Nothing runs yet: whole::start begins the function. A text for it goes into its module's bridge, above the base, as NEos's shell
 * does for its own calls. The module is the one that runs, and the loop asks nothing of the mark of a module that runs until it is
 * done. */
static struct ran run_first(size_t f, const uint32_t* args, size_t n, const struct give* gives) {
    struct ran ran = {RAN_DONE, 0, 0, 0};
    size_t who = functions[f].f0;
    if (depth != 0 || n > STACK) { ran.how = RAN_BUSY; return ran; }
    if (modules[who].f1.tag == WAITS) {
        wake(who);
        if (given_up) { ran.how = RAN_BUDGET; return ran; }
    }
    for (size_t m = 0; m < mods_n; m++) marks[m] = bridges[m].f0;
    for (size_t i = 0; i < n; i++) {
        stack[i] = args[i];
        if (!gives || !gives[i].len) continue;
        uint64_t at = marks[who];
        if (gives[i].len > bridges[who].f1 - at || mem_put(who, (uint32_t)at, gives[i].from, gives[i].len) != 0) { ran.how = RAN_FULL; return ran; }
        stack[i] = (uint32_t)at;
        marks[who] = at + gives[i].len;
    }
    whole_Began began = whole_start(REF(machine_Func, funcs, funcs_n), REF(whole_Program, progs, mods_n), REF(u32, stack, STACK),
                                    MUT(machine_Running, calls, CALLS), MUT(u32, locals, LOCALS), MUT(whole_Act, acts, ACTS),
                                    (uint8_t*)&acts_n, MUT(whole_Carried, jobs, ACTS), depth, who, numbers[f], n);
    if (began.tag != 0) {
        ran.how = began.tag == 1 ? RAN_BUSY : began.tag == 2 ? RAN_BAD : RAN_TRAPPED;
        if (began.tag == 3) ran.detail = (int)began.u.v3.f0.tag;
        return ran;
    }
    ran = until(ALL);
    uint64_t at = bridges[who].f0;
    for (size_t i = 0; gives && ran.how == RAN_DONE && i < n; i++) {
        if (gives[i].back) mem_get(who, (uint32_t)at, gives[i].back, gives[i].len);
        at += gives[i].len;
    }
    return ran;
}

/* A native function calls in, or a module that waited begins under a call. */
static struct ran run_above(enum in_name as, size_t f, const uint32_t* args, size_t n, const struct give* gives) {
    struct ran ran = {RAN_DONE, 0, 0, 0};
    uint32_t values[32];
    uint8_t is_text[32];
    if (n > 32) { ran.how = RAN_BAD; return ran; }
    for (;;) {
        size_t total = 0;
        for (size_t i = 0; i < n; i++) {
            is_text[i] = gives && gives[i].len;
            values[i] = is_text[i] ? (uint32_t)total : args[i];
            if (!is_text[i]) continue;
            if (gives[i].len > sizeof stage - total) { ran.how = RAN_FULL; return ran; }
            memcpy(stage + total, gives[i].from, gives[i].len);
            total += gives[i].len;
        }
        whole_Called called = call_in(as, functions[f].f1, values, is_text, n, total);
        switch (called.tag) {
        case 0: break;
        case 1:
            wake(called.u.v1.f0);
            if (given_up) { ran.how = RAN_BUDGET; return ran; }
            continue;
        case 2: ran.how = RAN_STOPPED; ran.detail = (int)called.u.v2.f0.tag; return ran;
        case 3: ran.how = RAN_FULL; return ran;
        case 5: ran.how = RAN_TRAPPED; ran.detail = (int)called.u.v5.f0.tag; return ran;
        default: ran.how = RAN_BAD; return ran;
        }
        ran = until(ALL);
        /* What it was given is on the stage again. */
        for (size_t i = 0; gives && ran.how == RAN_DONE && i < n; i++)
            if (gives[i].back) memcpy(gives[i].back, stage + values[i], gives[i].len);
        return ran;
    }
}

struct ran run_function(enum in_name as, long f, const uint32_t* args, size_t n, const struct give* gives) {
    if (inside == 0) { budget = BUDGET + (f >= 0 && (size_t)f < funcs_n ? own_budget(functions[f].f0) : 0); given_up = 0; }
    if (given_up) return (struct ran){RAN_BUDGET, 0, 0, 0};
    inside++;
    struct ran ran = acts_n == 0 ? run_first((size_t)f, args, n, gives) : run_above(as, (size_t)f, args, n, gives);
    inside--;
    /* As NEos's shell: once no call into a module that trapped is under way, the module is told, if it has a function for it. */
    while (inside == 0 && stopped_any && !given_up) {
        stopped_any = 0;
        for (size_t who = 1; who < mods_n; who++) {
            if (!stopped[who]) continue;
            stopped[who] = 0;
            char name[80];
            size_t l = mods[who].name_len;
            if (!mods[who].name || l + 16 >= sizeof name) continue;
            memcpy(name, mods[who].name, l);
            memcpy(name + l, "__nb_after_trap", 15);
            long after = function_named(name_id((const uint8_t*)name, l + 15, 0));
            if (after < 0 || functions[after].f0 != who || shapes[after].f0 != 0) continue;
            inside++;
            if (acts_n == 0) run_first((size_t)after, NULL, 0, NULL);
            inside--;
        }
    }
    return ran;
}

struct ran run_unlimited(long f, const uint32_t* args, size_t n, const struct give* gives) {
    uint64_t left = budget;
    if (inside > 0) budget = ~0ull / 2;
    struct ran ran = run_function(AS_KERNEL, f, args, n, gives);
    if (inside > 0) budget = left;
    return ran;
}
