/* Loads the modules that the image carries into the kernel's tables.
 *
 * `built::read` reads each module's NBW1 bytes, and `built::lay` makes the interpreter's table of functions of them: both are the
 * proven crate. What this file adds is what that crate leaves to "whoever knows the other modules", and none of it is proven:
 *   - each call site's name becomes a number: a function of the same module, or one of the names that the module asks for outside;
 *   - each exported function is offered under its name, and each name that no carried module offers becomes a native service;
 *   - the module's first globals and its pieces of data are put in place, and its bridge is placed as NEos's shell places it. */
#include "glue.h"

struct module mods[MODS];
size_t mods_n;

/* The kernel's tables, as whole/ takes them. */
uint8_t code[CODE];
uint32_t ends[CODE], elses[CODE];
uint64_t code_n;
machine_Func funcs[FUNCS];
uint64_t funcs_n;
machine_Host hosts[HOSTS];
uint32_t host_names[HOSTS];
uint64_t hosts_n;
whole_Program progs[MODS];
registry_Module modules[MODS];
gate_Place places[MODS];
clamp_Count counts[MODS];
uint64_t pages[MODS];
whole_Bridge bridges[MODS];
gate_Function functions[OFFERS];
route_Shape shapes[OFFERS];
uint64_t numbers[OFFERS], kinds_at[OFFERS];
uint64_t offers_n;
bridge_Kind kinds[KINDS];
uint64_t kinds_n;
core_option_Option_of_usize maps[MAPS];
uint64_t maps_n;
memory_Frame frames[FRAMES];
uint8_t bytes[FRAMES * 4096ull];
uint32_t globals[GLOBALS];
uint64_t globals_n;

/* What built::read fills. */
static built_Extern externs[EXTERNS];
static built_Function bfuncs[FUNCS];
static built_Site sites[SITES];
static built_Piece pieces[PIECES];
static size_t externs_n, sites_n, pieces_n;

/* The names: each text once, with a number from 1 on. */
static struct { const uint8_t* text; size_t len; } names[NAMES];
static uint32_t names_n = 1;
static uint32_t buckets[NAMES * 2];
static long offered[NAMES];        /* the function that has the name, or -1; -2: two or more have it */
static uint32_t stamp_local[NAMES], stamp_host[NAMES], stamp_extern[NAMES];
static uint32_t at_local[NAMES], at_host[NAMES], at_extern[NAMES];

struct refused refused[MODS];
size_t refused_n;
int park_mode;

/* A module that cannot be loaded is left out, and said: the others load. What it had taken of the pools is given back by the
 * caller. (Running out of a pool that all modules share stops the image instead: `refuse`.) */
static void leave_out(const struct carried* c, const struct module* m, const char* why) {
    say("NOT LOADED: "); say(c->path); say(": "); say(why); say("\n");
    if (refused_n < MODS) refused[refused_n++] = (struct refused){c->path, m->name, m->name_len, why};
}

static _Noreturn void refuse(const char* what, const char* name, size_t len) {
    say("LOAD REFUSED: "); say(what);
    if (name) { say(" "); say_bytes((const uint8_t*)name, len); }
    say("\n");
    stop();
}

uint32_t name_id(const uint8_t* text, size_t len, int make) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) h = (h ^ text[i]) * 16777619u;
    size_t at = h % (NAMES * 2);
    while (buckets[at]) {
        uint32_t id = buckets[at];
        if (names[id].len == len && memcmp(names[id].text, text, len) == 0) return id;
        at = (at + 1) % (NAMES * 2);
    }
    if (!make) return 0;
    if (names_n >= NAMES) refuse("too many names", NULL, 0);
    names[names_n].text = text;
    names[names_n].len = len;
    offered[names_n] = -1;
    buckets[at] = names_n;
    return names_n++;
}

const char* name_text(uint32_t id, size_t* len) {
    *len = names[id].len;
    return (const char*)names[id].text;
}

long function_named(uint32_t id) {
    return id ? offered[id] : -1;
}

long module_named(const char* name, size_t len) {
    for (size_t m = 1; m < mods_n; m++)
        if (mods[m].name_len == len && memcmp(mods[m].name, name, len) == 0) return (long)m;
    return -1;
}

void say_function(size_t who, size_t func) {
    const built_Function* f = &bfuncs[mods[who].bfuncs_at + func];
    if (func < mods[who].built.f5) say_bytes(code + progs[who].f0 + f->f0.f0, f->f0.f1); else say("?");
}

/* Offers a function under a name. Two functions of one name make the name unusable, as in NEos. */
static size_t offer(size_t owner, uint32_t id, size_t number, uint32_t params, int returns) {
    if (offers_n >= OFFERS || kinds_n + params > KINDS) refuse("too many functions", NULL, 0);
    size_t i = offers_n++;
    functions[i] = (gate_Function){owner, id};
    shapes[i] = (route_Shape){params, (uint8_t)returns, 0};
    numbers[i] = number;
    kinds_at[i] = kinds_n;
    for (uint32_t k = 0; k < params; k++) kinds[kinds_n + k].tag = 0;
    kinds_n += params;
    if (offered[id] == -1) offered[id] = (long)i;
    else {
        say("load: two functions are named "); say_bytes(names[id].text, names[id].len); say(": calls of that name are refused\n");
        offered[id] = -2;
    }
    return i;
}

struct service services[SERVICES];
size_t services_n;

/* The native function for a name that no carried module offers. One that this image really has (services.c) is real. Any other
 * answers 0 and is counted: a stub. */
static size_t native_for(uint32_t id, uint32_t params, int returns) {
    if (services_n >= SERVICES) refuse("too many native functions", NULL, 0);
    struct service* s = &services[services_n];
    s->name = (const char*)names[id].text;
    s->name_len = names[id].len;
    s->fn = service_find(names[id].text, names[id].len, &s->op);
    s->kind = s->fn ? REAL : (s->name_len > 5 && memcmp(s->name, "host_", 5) == 0) ? STUB_HOST : STUB_ABSENT;
    s->answer = s->fn ? 0 : stub_answer(names[id].text, names[id].len);
    s->params = (uint8_t)params;
    s->returns = (uint8_t)returns;
    offer(0, id, services_n, params, returns);
    return services_n++;
}

static const uint8_t* line_value(const uint8_t* text, size_t len, const char* key, size_t* value_len) {
    size_t kl = strlen(key);
    for (size_t at = 0; at + kl < len; ) {
        size_t end = at;
        while (end < len && text[end] != '\n') end++;
        if (end - at >= kl && memcmp(text + at, key, kl) == 0) {
            size_t v = at + kl;
            while (v < end && (text[v] == ' ' || text[v] == '\t')) v++;
            size_t e = v;
            while (e < end && text[e] != ' ' && text[e] != '\r') e++;
            *value_len = e - v;
            return text + v;
        }
        at = end + 1;
    }
    return NULL;
}

static void put32(uint8_t* at, uint32_t v) {
    at[0] = (uint8_t)v; at[1] = (uint8_t)(v >> 8); at[2] = (uint8_t)(v >> 16); at[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t* at) {
    return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

/* Reads one module, and gives it its place in every pool. */
static void load_one(const struct carried* c) {
    if (mods_n >= MODS) refuse("too many modules", c->path, strlen(c->path));
    size_t who = mods_n;
    struct module* m = &mods[who];
    memset(m, 0, sizeof *m);
    m->text = c->text;
    m->text_len = (size_t)(c->text_end - c->text);
    size_t name_len = 0;
    const uint8_t* name = line_value(m->text, m->text_len, "// name:", &name_len);
    m->name = (const char*)name;
    m->name_len = name ? name_len : 0;
    if (!name || !name_len) { leave_out(c, m, "no // name: line at its top"); return; }
    if (module_named((const char*)name, name_len) >= 0) { leave_out(c, m, "a module of that name is loaded already"); return; }
    m->name_id = name_id(name, name_len, 1);
    m->init_how = INIT_NONE;
    m->born_ms = milliseconds();
    m->footer = m->text_len;
    for (size_t at = 0; at + 9 <= m->text_len; at++)
        if (m->text[at] == '/' && memcmp(m->text + at, "// cas10:", 9) == 0) m->footer = at;

    /* The built bytes go into the pool of code as they are: built::lay says that each function's code is where it is in them. */
    size_t len = (size_t)(c->built_end - c->built);
    if (len > CODE - code_n) refuse("no room for the code of", m->name, m->name_len);
    size_t code_at = code_n;
    memcpy(code + code_at, c->built, len);
    code_n += len;
    core_option_Option_of_built_Built read = built_read(
        REF(u8, code + code_at, len), MUT(built_Extern, externs + externs_n, EXTERNS - externs_n),
        MUT(built_Function, bfuncs + funcs_n, FUNCS - funcs_n), MUT(built_Site, sites + sites_n, SITES - sites_n),
        MUT(built_Piece, pieces + pieces_n, PIECES - pieces_n));
    if (read.tag != 1) { code_n = code_at; leave_out(c, m, "built::read refuses it"); return; }
    built_Built b = read.u.v1.f0;
    m->built = b;
    m->externs_at = externs_n; m->bfuncs_at = funcs_n; m->sites_at = sites_n; m->pieces_at = pieces_n;
    if (!built_lay(REF(u8, code + code_at, len), REF(built_Function, bfuncs + funcs_n, b.f5), MUT(u32, ends + code_at, len),
                   MUT(u32, elses + code_at, len), MUT(machine_Func, funcs + funcs_n, b.f5)))
        { code_n = code_at; leave_out(c, m, "built::lay refuses it"); return; }
    for (size_t i = 0; i < b.f5; i++)
        if (!funcs[funcs_n + i].f5) {
            const built_Function* f = &bfuncs[funcs_n + i];
            say("load: "); say_bytes((const uint8_t*)m->name, m->name_len); say("."); say_bytes(code + code_at + f->f0.f0, f->f0.f1);
            say(": its blocks do not match up, so it will stop when it is called\n");
        }

    /* Memory: `memory: N` pages of addresses, and room in the map to grow by 16 more. */
    uint64_t pg = b.f3 ? b.f3 : 1;
    uint64_t map_len = (pg + 16) * 16;
    if (pg + 16 > 1024) { code_n = code_at; leave_out(c, m, "it asks for more than 1008 pages, and memory::MOST is 1024 with the 16 to grow by"); return; }
    if (map_len > MAPS - maps_n || b.f7 > GLOBALS - globals_n) refuse("no room for the memory of", m->name, m->name_len);
    progs[who] = (whole_Program){code_at, len, funcs_n, b.f5, 0, 0, globals_n, b.f7, maps_n, map_len, 0};
    pages[who] = pg;
    for (size_t g = 0; g < b.f7; g++) globals[globals_n + g] = get32(code + code_at + b.f8 + 4 * g);
    globals_n += b.f7;
    uint64_t top = pg * 65536, data_end = 0;
    for (size_t p = 0; p < b.f9; p++) {
        const built_Piece* piece = &pieces[pieces_n + p];
        if (piece->f0 > top || piece->f2 > top - piece->f0) {
            code_n = code_at; globals_n -= b.f7;
            leave_out(c, m, "a piece of its data is outside its memory");
            return;
        }
        if (piece->f0 + piece->f2 > data_end) data_end = piece->f0 + piece->f2;
    }
    maps_n += map_len;
    /* The bridge, as NEos's bridge_place: the top 16 KB, and below that down to the end of the module's strings. */
    uint64_t base = top - 16384;
    if (top >= 24576 && data_end > top - 24576 && data_end <= base) base = (data_end + 15) & ~15ull;
    bridges[who] = (whole_Bridge){base, top};

    modules[who] = (registry_Module){m->name_id, {2}, {{0}, 0}, 0};
    places[who] = (gate_Place){1, {{1}}};
    counts[who] = (clamp_Count){0, 0};
    for (size_t i = 0; i < b.f5; i++) {
        const built_Function* f = &bfuncs[funcs_n + i];
        if (!f->f1) continue;
        offer(who, name_id(code + code_at + f->f0.f0, f->f0.f1, 1), i, (uint32_t)f->f2, f->f4);
    }
    funcs_n += b.f5; externs_n += b.f4; sites_n += b.f6; pieces_n += b.f9;
    mods_n++;
}

/* Puts a module's pieces of data into its memory: at the load, or, for a module that waits, when it is woken. */
void place_data(size_t who) {
    const struct module* m = &mods[who];
    const whole_Program* p = &progs[who];
    for (size_t i = 0; i < m->built.f9; i++) {
        const built_Piece* piece = &pieces[m->pieces_at + i];
        memory_Wrote wrote = memory_write(who, pages[who], MUT(core_option_Option_of_usize, maps + p->f8, p->f9), MUT(memory_Frame, frames, FRAMES),
                                          MUT(u8, bytes, sizeof bytes), piece->f0, REF(u8, code + p->f0 + piece->f1, piece->f2));
        if (wrote.tag != 0) refuse("no frame is free for the data of", m->name, m->name_len);
    }
}

/* The function that starts a module, as NEos's shell picks it: the one its header names (`// init:`, and an empty one means
 * none), else its `init`, else its only function without numbers whose name ends in `_init`. Its place among the offers, or -1. */
long init_function(size_t who) {
    const struct module* m = &mods[who];
    char pick[64];
    long f = -1;
    int named = header_get(m, "init", pick, sizeof pick);
    if (named > 0) f = function_named(name_id((const uint8_t*)pick, (size_t)named, 0));
    else if (named < 0) {
        int found = 0;
        for (size_t i = 0; i < offers_n; i++) {
            if (functions[i].f0 != who || shapes[i].f0 != 0) continue;
            size_t l;
            const char* n = name_text(functions[i].f1, &l);
            if (l == 4 && memcmp(n, "init", 4) == 0) { f = (long)i; found = 1; break; }
            if (l > 5 && memcmp(n + l - 5, "_init", 5) == 0) { f = (long)i; found++; }
        }
        if (found != 1) f = -1;
    }
    if (f < 0 || functions[f].f0 != who || shapes[f].f0 != 0) return -1;
    return f;
}

static int listed(const char* list, const struct module* m) {
    for (const char* at = list; *at; ) {
        while (*at == ' ') at++;
        const char* word = at;
        while (*at && *at != ' ') at++;
        if ((size_t)(at - word) == m->name_len && memcmp(word, m->name, m->name_len) == 0) return 1;
    }
    return 0;
}

/* Which modules wait for their first call, as NEos decides it (shell/shell_host.c: card_park_mode, app_lazy_at_load, and the
 * end of shell_load_nb_source). Only when the module `ramload` is carried and its footer says `disk: 1`: without it NEos keeps
 * every module loaded, and so does this. The modules that ramload's footer names in `first` and `loader`, and `storage`, which
 * the exo kernel reads before all others, never wait. */
static void decide_waits(void) {
    static char first[160], loader[160];
    char v[32];
    long ram = module_named("ramload", 7);
    if (ram < 0 || footer_get(&mods[ram], "disk", v, sizeof v) < 1 || v[0] != '1') return;
    park_mode = 1;
    if (footer_get(&mods[ram], "first", first, sizeof first) < 0) first[0] = 0;
    if (footer_get(&mods[ram], "loader", loader, sizeof loader) < 0) memcpy(loader, "i64 f64 checker", 16);
    for (size_t who = 1; who < mods_n; who++) {
        struct module* m = &mods[who];
        int exports = 0;
        for (size_t i = 0; i < offers_n; i++) if (functions[i].f0 == who) exports++;
        m->first = (uint8_t)(listed(first, m) || listed(loader, m) || (m->name_len == 7 && memcmp(m->name, "storage", 7) == 0));
        m->no_code = (uint8_t)(exports == 0);
        if (m->first) continue;
        if (m->no_code) { m->waits = 1; continue; }
        int open = footer_get(m, "open", v, sizeof v) > 0 && v[0] != '0' && v[0] != ' ';
        if (footer_get(m, "open", v, sizeof v) > 0) { open = 0; for (const char* d = v; *d >= '0' && *d <= '9'; d++) if (*d != '0') open = 1; }
        if (open) continue;
        if (header_get(m, "unload", v, sizeof v) >= 2 && memcmp(v, "no", 2) == 0) continue;
        if (header_get(m, "category", v, sizeof v) < 0) continue;
        if (strcmp(v, "service") == 0) continue;
        if (init_function(who) >= 0 && (strcmp(v, "system") == 0 || strcmp(v, "device") == 0 || strcmp(v, "input") == 0)) continue;
        m->waits = 1;
    }
}

/* Turns the names in a module's calls into numbers, and makes its list of functions to ask for outside. */
static void link_one(size_t who) {
    struct module* m = &mods[who];
    whole_Program* p = &progs[who];
    uint8_t* file = code + p->f0;
    uint32_t stamp = (uint32_t)who;
    for (size_t i = 0; i < m->built.f5; i++) {
        uint32_t id = name_id(file + bfuncs[m->bfuncs_at + i].f0.f0, bfuncs[m->bfuncs_at + i].f0.f1, 1);
        if (stamp_local[id] != stamp) { stamp_local[id] = stamp; at_local[id] = (uint32_t)i; }
    }
    for (size_t i = 0; i < m->built.f4; i++) {
        uint32_t id = name_id(file + externs[m->externs_at + i].f0.f0, externs[m->externs_at + i].f0.f1, 1);
        if (stamp_extern[id] != stamp) { stamp_extern[id] = stamp; at_extern[id] = (uint32_t)i; }
    }
    p->f4 = hosts_n;
    for (size_t s = 0; s < m->built.f6; s++) {
        const built_Site* site = &sites[m->sites_at + s];
        uint32_t id = name_id(file + site->f1.f0, site->f1.f1, 1);
        if (stamp_local[id] == stamp) { put32(file + site->f0, at_local[id]); continue; }
        if (stamp_host[id] != stamp) {
            /* A new name for this module. What it gives and takes is on the module's own extern line, as in NEos. Without a
             * line, it is what the function that has the name gives and takes. */
            const built_Extern* line = stamp_extern[id] == stamp ? &externs[m->externs_at + at_extern[id]] : NULL;
            long f = offered[id];
            uint32_t params; int returns;
            if (line) { params = line->f2; returns = line->f1 != 0; }
            else if (f >= 0) { params = shapes[f].f0; returns = shapes[f].f1; }
            else {
                say("LOAD REFUSED: "); say_bytes((const uint8_t*)m->name, m->name_len); say(" calls "); say_bytes(names[id].text, names[id].len);
                say(", has no extern line for it, and no carried module has it\n");
                stop();
            }
            if (f == -1) { native_for(id, params, returns); f = offered[id]; }
            if (f >= 0 && (shapes[f].f0 != params || (returns && !shapes[f].f1))) {
                say("load: "); say_bytes((const uint8_t*)m->name, m->name_len); say(" asks for "); say_bytes(names[id].text, names[id].len);
                say(" with "); say_number(params); say(" numbers, and it takes "); say_number(shapes[f].f0); say(": the call will be refused\n");
            }
            /* Which numbers are texts and buffers is on the caller's line in NEos, and in the kernel's table for the function
             * here. So the first caller's line with such numbers sets them for all callers. */
            if (f >= 0 && line && (line->f3 | line->f4 | line->f5) && functions[f].f0 != 0 && shapes[f].f0 == params) {
                for (uint32_t a = 0; a < params && a < 32; a++) {
                    uint32_t kind = (line->f3 >> a & 1) ? 1 : (line->f4 >> a & 1) ? 2 : (line->f5 >> a & 1) ? 3 : 0;
                    bridge_Kind* k = &kinds[kinds_at[f] + a];
                    if (k->tag != 0 && k->tag != kind) {
                        say("load: "); say_bytes((const uint8_t*)m->name, m->name_len); say(" and an earlier module disagree on the texts of ");
                        say_bytes(names[id].text, names[id].len); say("\n");
                    } else if (kind) k->tag = kind;
                }
            }
            if (hosts_n >= HOSTS) refuse("too many asked functions", NULL, 0);
            stamp_host[id] = stamp;
            at_host[id] = (uint32_t)(hosts_n - p->f4);
            hosts[hosts_n] = (machine_Host){params, (uint8_t)returns};
            host_names[hosts_n] = id;
            hosts_n++;
        }
        put32(file + site->f0, 0x80000000u | at_host[id]);
    }
    p->f5 = hosts_n - p->f4;
}

void load_all(void) {
    /* Module 0 is the native one: the kernel's own code answers its functions. */
    static const char native[] = "native";
    mods[0].name = native; mods[0].name_len = 6; mods[0].name_id = name_id((const uint8_t*)native, 6, 1);
    progs[0] = (whole_Program){0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 1};
    maps_n = 16;
    pages[0] = 1;
    modules[0] = (registry_Module){mods[0].name_id, {2}, {{0}, 0}, 0};
    places[0] = (gate_Place){1, {{1}}};
    mods_n = 1;
    for (uint64_t i = 0; i < carried_count; i++) load_one(&carried[i]);
    for (size_t who = 1; who < mods_n; who++) link_one(who);
    decide_waits();
    for (size_t who = 1; who < mods_n; who++) if (!mods[who].waits) place_data(who);
    for (size_t who = 1; who < mods_n; who++) {
        struct module* m = &mods[who];
        say("module "); say_number(who); say(" "); say_bytes((const uint8_t*)m->name, m->name_len);
        say(": "); say_number(progs[who].f1); say(" bytes built, "); say_number(m->built.f5); say(" functions, ");
        say_number(m->built.f6); say(" calls, "); say_number(progs[who].f5); say(" names asked, "); say_number(m->built.f7);
        say(" globals, "); say_number(m->built.f9); say(" pieces of data, "); say_number(pages[who]); say(" pages, bridge ");
        say_number(bridges[who].f0); say(" to "); say_number(bridges[who].f1);
        if (m->no_code) say(", no code"); else if (m->waits) say(", waits"); else if (m->first) say(", first");
        say("\n");
    }
    size_t real = 0, stub_host = 0, stub_absent = 0;
    for (size_t s = 0; s < services_n; s++) { if (services[s].kind == REAL) real++; else if (services[s].kind == STUB_HOST) stub_host++; else stub_absent++; }
    say("loaded "); say_number(mods_n - 1); say(" modules: "); say_number(code_n); say(" bytes, "); say_number(funcs_n); say(" functions, ");
    say_number(offers_n - services_n); say(" offered by name. native: "); say_number(real); say(" real, "); say_number(stub_host);
    say(" host stubs, "); say_number(stub_absent); say(" stubs for functions of modules that are not carried\n");
    if (park_mode) {
        size_t waiting = 0, empty = 0;
        for (size_t who = 1; who < mods_n; who++) { if (mods[who].no_code) empty++; else if (mods[who].waits) waiting++; }
        say("ramload says disk: 1: "); say_number(waiting); say(" modules wait for their first call, "); say_number(empty);
        say(" have no code; pools used: "); say_number(sites_n); say(" calls, "); say_number(pieces_n); say(" pieces, "); say_number(externs_n);
        say(" extern lines, "); say_number(hosts_n); say(" names asked, "); say_number(globals_n); say(" globals, "); say_number(names_n);
        say(" names, "); say_number(kinds_n); say(" numbers of offered functions, "); say_number(maps_n); say(" granules of addresses\n");
    }
    if (refused_n) { say("not loaded: "); say_number(refused_n); say(" modules\n"); }
}
