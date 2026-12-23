/* Runs a module's function through the proven loop: whole::start, then whole::turn until it is done, with whole::resume after
 * each native function. This file only hands the tables over and carries the native functions' answers: every step of a module,
 * every call between modules, and every byte that crosses between them is the crates' work.
 *
 * One thing here is not in the crates at all. NEos's host_call lets a native service call a module's function by a name that is
 * data. The loop has no such thing: a native function can only answer. So each level of host_call gets a list of activations, a
 * stack and a list of open calls of its own, and whole::start begins the named function there while the level below waits in
 * `Turn::Service`. The tables and the modules' memory are the same for all levels. Nothing is proven about levels together. */
#include "glue.h"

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

static struct level {
    uint32_t stack[STACK];
    machine_Running calls[CALLS];
    uint32_t locals[LOCALS];
    steps_Area areas[CALLS * 32];
    whole_Act acts[ACTS];
    route_Open path[PATH];
    bridge_Piece pieces[ACTS * 4];
    whole_Carried jobs[ACTS];
    uint64_t used[MODS];
    uint64_t n;
    uint32_t depth;
} levels[LEVELS];
static uint8_t stage[16384];
static route_Allow allowed[1];

uint64_t steps_taken, turns_taken, service_calls;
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
         : ran->how == RAN_BUDGET ? "out of steps" : ran->how == RAN_TOO_DEEP ? "too many levels of host_call" : "not started";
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

static whole_Turn turn(struct level* l, uint64_t* left) {
    return whole_turn(
        REF(u8, code, code_n), REF(u32, ends, code_n), REF(u32, elses, code_n), REF(machine_Func, funcs, funcs_n),
        REF(machine_Host, hosts, hosts_n), REF(u32, host_names, hosts_n), REF(whole_Program, progs, mods_n),
        REF(registry_Module, modules, mods_n), REF(gate_Place, places, mods_n), REF(gate_Function, functions, offers_n),
        REF(route_Shape, shapes, offers_n), REF(route_Allow, allowed, 0), REF(usize, numbers, offers_n), MUT(clamp_Count, counts, mods_n),
        (uint32_t)(milliseconds() / 1000), REF(whole_Bridge, bridges, mods_n), REF(bridge_Kind, kinds, kinds_n), REF(usize, kinds_at, offers_n),
        MUT(usize, pages, mods_n), MUT(core_option_Option_of_usize, maps, maps_n), MUT(memory_Frame, frames, FRAMES),
        MUT(u8, bytes, sizeof bytes), MUT(usize, l->used, mods_n), MUT(bridge_Piece, l->pieces, ACTS * 4), MUT(whole_Carried, l->jobs, ACTS),
        MUT(u8, stage, sizeof stage), MUT(u32, globals, globals_n), MUT(u32, l->stack, STACK), MUT(machine_Running, l->calls, CALLS),
        MUT(u32, l->locals, LOCALS), MUT(steps_Area, l->areas, CALLS * 32), MUT(whole_Act, l->acts, ACTS), (uint8_t*)&l->n,
        MUT(route_Open, l->path, PATH), (uint8_t*)&l->depth, (uint8_t*)left);
}

static whole_Turn resume(struct level* l, int returns, uint32_t value) {
    core_option_Option_of_u32 answer = {returns ? 1u : 0u, {{value}}};
    return whole_resume(
        REF(machine_Func, funcs, funcs_n), REF(machine_Host, hosts, hosts_n), REF(u32, host_names, hosts_n), REF(whole_Program, progs, mods_n),
        REF(gate_Place, places, mods_n), REF(gate_Function, functions, offers_n), REF(usize, numbers, offers_n), REF(whole_Bridge, bridges, mods_n),
        REF(usize, pages, mods_n), MUT(core_option_Option_of_usize, maps, maps_n), MUT(memory_Frame, frames, FRAMES), MUT(u8, bytes, sizeof bytes),
        MUT(usize, l->used, mods_n), REF(bridge_Piece, l->pieces, ACTS * 4), REF(whole_Carried, l->jobs, ACTS), MUT(u8, stage, sizeof stage),
        MUT(u32, l->stack, STACK), REF(machine_Running, l->calls, CALLS), REF(u32, l->locals, LOCALS), MUT(whole_Act, l->acts, ACTS),
        (uint8_t*)&l->n, REF(route_Open, l->path, PATH), (uint8_t*)&l->depth, answer);
}

/* The most steps that one call from the script, with all that it calls, may take. */
#ifndef BUDGET
#define BUDGET 300000000ull
#endif

struct ran run_function(int level, size_t who, size_t func, const uint32_t* args, size_t n, const char* const* texts) {
    struct ran ran = {RAN_DONE, 0, 0, 0};
    if (level >= LEVELS) { ran.how = RAN_TOO_DEEP; return ran; }
    struct level* l = &levels[level];
    if (l->n != 0 || l->depth != 0 || n > STACK) { ran.how = RAN_BUSY; return ran; }
    for (size_t i = 0; i < n; i++) l->stack[i] = args[i];
    /* whole::start asks that every bridge's mark is at its base. */
    for (size_t m = 0; m < mods_n; m++) l->used[m] = bridges[m].f0;
    /* A text for the function goes into its module's bridge, above the base, as NEos's shell does for its own calls. The
     * module is the one that runs, and the loop asks nothing of the mark of a module that runs until it is done. */
    for (size_t i = 0; texts && i < n; i++) {
        if (!texts[i]) continue;
        size_t len = strlen(texts[i]) + 1;
        uint64_t at = l->used[who];
        if (len > bridges[who].f1 - at || mem_put(who, (uint32_t)at, (const uint8_t*)texts[i], len) != 0) {
            say("run: no room in the bridge for a text\n");
            l->stack[i] = 0xffffff00u;
            continue;
        }
        l->stack[i] = (uint32_t)at;
        l->used[who] = at + len;
    }
    whole_Began began = whole_start(REF(machine_Func, funcs, funcs_n), REF(whole_Program, progs, mods_n), REF(u32, l->stack, STACK),
                                    MUT(machine_Running, l->calls, CALLS), MUT(u32, l->locals, LOCALS), MUT(whole_Act, l->acts, ACTS),
                                    (uint8_t*)&l->n, MUT(whole_Carried, l->jobs, ACTS), l->depth, who, func, n);
    if (began.tag != 0) {
        ran.how = began.tag == 1 ? RAN_BUSY : began.tag == 2 ? RAN_BAD : RAN_TRAPPED;
        if (began.tag == 3) ran.detail = (int)began.u.v3.f0.tag;
        return ran;
    }
    uint64_t budget = BUDGET;
    for (;;) {
        uint64_t left = budget > 100000000 ? 100000000 : budget, before = left;
        whole_Turn t = turn(l, &left);
        steps_taken += before - left;
        budget -= before - left;
        turns_taken++;
        if (t.tag == 5) {
            /* A native function is asked for. Its numbers are the newest activation's part of the stack. */
            size_t f = t.u.v5.f0;
            struct service* s = &services[numbers[f]];
            const whole_Act* top = &l->acts[l->n - 1];
            struct call c = {level, l->acts[l->n - 2].f0, l->stack + top->f3, top->f4};
            s->calls++;
            service_calls++;
            lately[lately_n++ % 8] = s;
            int32_t value = s->fn ? s->fn(&c, s->op) : s->answer;
            t = resume(l, shapes[f].f1, (uint32_t)value);
        }
        switch (t.tag) {
        case 0: continue;
        case 1: ran.has_value = t.u.v1.f0.tag == 1; ran.value = ran.has_value ? t.u.v1.f0.u.v1.f0 : 0; return ran;
        case 2: ran.how = RAN_TRAPPED; ran.detail = (int)t.u.v2.f0.tag; return ran;
        case 3: ran.how = RAN_STOPPED; ran.detail = (int)t.u.v3.f0.tag; return ran;
        case 4:
            if (budget == 0) {
                /* Out of steps. Says who was running, and forgets the activations, which the loop has no function for. */
                say("\nout of steps in:");
                for (uint64_t a = 0; a < l->n; a++) {
                    const struct module* m = &mods[l->acts[a].f0];
                    say(" "); say_bytes((const uint8_t*)m->name, m->name_len); say(".");
                    if (l->acts[a].f0 == 0) say("(native)"); else say_function(l->acts[a].f0, l->acts[a].f1);
                }
                say("; the last native calls:");
                for (int k = 0; k < 8; k++) {
                    const struct service* s = lately[(lately_n + (unsigned)k) % 8];
                    if (s) { say(" "); say_bytes((const uint8_t*)s->name, s->name_len); }
                }
                say("\n");
                l->n = 0; l->depth = 0;
                ran.how = RAN_BUDGET;
                return ran;
            }
            continue;
        default: ran.how = RAN_BAD; return ran;
        }
    }
}
