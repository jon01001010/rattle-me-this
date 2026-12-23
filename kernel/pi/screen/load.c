/* Hands the modules that the image carries to the proven crate `load`, which puts them into the kernel's tables and links their calls:
 * it reads each module's bytes with `built`, gives the module its place in every pool, turns the names of its calls into numbers,
 * offers its exported functions by name, and places its data and its bridge. Its proofs say that the tables are then what the loop
 * (`whole`) asks for.
 *
 * What is left here is not proven: the pools themselves, the list of carried modules and their headers, the text on the serial line,
 * and which native service or stub answers for a name that no carried module offers. */
#include "glue.h"

struct module mods[MODS];
size_t mods_n;

/* The kernel's tables, as whole/ takes them. */
uint8_t code[CODE];
uint32_t ends[CODE], elses[CODE];
machine_Func funcs[FUNCS];
machine_Host hosts[HOSTS];
uint32_t host_names[HOSTS];
whole_Program progs[MODS];
registry_Module modules[MODS];
gate_Place places[MODS];
clamp_Count counts[MODS];
uint64_t pages[MODS];
whole_Bridge bridges[MODS];
gate_Function functions[OFFERS];
uint64_t name_first[NAMES + 1], name_next[OFFERS];
route_Shape shapes[OFFERS];
uint64_t numbers[OFFERS], kinds_at[OFFERS];
bridge_Kind kinds[KINDS];
core_option_Option_of_usize maps[MAPS];
memory_Frame frames[FRAMES];
uint8_t bytes[FRAMES * 4096ull];
uint32_t globals[GLOBALS];
/* How much of them is used: copies of what the crate counts, for the other parts of the glue. */
uint64_t code_n, funcs_n, hosts_n, offers_n, kinds_n, maps_n, globals_n;

/* What only the loader needs. */
static load_Used used;
static load_Part parts[MODS];
static built_Extern externs[EXTERNS];
static built_Function bfuncs[FUNCS];
static built_Site sites[SITES];
static built_Piece pieces[PIECES];
static uint32_t func_names[FUNCS], extern_names[EXTERNS], site_names[SITES];
static load_Name names[NAMES];             /* each text once, with a number from 1 on */
static uint8_t texts[TEXTS];
static uint64_t slots[NAMES * 2];
static load_Known known;
static load_Offer offered[NAMES];          /* who offers each name */
static uint64_t func_at[NAMES], extern_at[NAMES], host_at[NAMES];
static load_Note notes[256];
static uint64_t notes_n;

struct refused refused[MODS];
size_t refused_n;

struct service services[SERVICES];
size_t services_n;

/* A module that cannot be loaded is left out, and said: the others load. (Running out of a pool that all modules share stops the
 * image instead: `refuse`.) */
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
    if (!make) return (uint32_t)load_find(REF(u8, text, len), REF(u8, texts, TEXTS), REF(load_Name, names, NAMES), REF(usize, slots, NAMES * 2));
    uint32_t id = load_name_of(REF(u8, text, len), MUT(u8, texts, TEXTS), MUT(load_Name, names, NAMES), MUT(usize, slots, NAMES * 2), (uint8_t*)&known);
    if (id == 0) refuse("too many names", NULL, 0);
    return id;
}

const char* name_text(uint32_t id, size_t* len) {
    *len = names[id].f1;
    return (const char*)texts + names[id].f0;
}

long function_named(uint32_t id) {
    return !id || offered[id].tag == 0 ? -1 : offered[id].tag == 1 ? (long)offered[id].u.v1.f0 : -2;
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

static void say_name(uint32_t id) {
    size_t len;
    const char* text = name_text(id, &len);
    say_bytes((const uint8_t*)text, len);
}

static void sync(void) {
    mods_n = used.f0; code_n = used.f1; funcs_n = used.f2; hosts_n = used.f3; offers_n = used.f7; kinds_n = used.f8; maps_n = used.f9;
    globals_n = used.f10;
}

/* Says what the crate noted. */
static void say_notes(void) {
    for (size_t i = 0; i < notes_n; i++) {
        const load_Note* n = &notes[i];
        const struct module* m = &mods[n->f1];
        if (n->f0.tag == 0) {
            say("load: two functions are named "); say_name(n->f2); say(": calls of that name are refused\n");
        } else if (n->f0.tag == 1) {
            say("load: "); say_bytes((const uint8_t*)m->name, m->name_len); say(" asks for "); say_name(n->f2); say(" with ");
            say_number(n->f3); say(" numbers, and it takes "); say_number(n->f4); say(": the call will be refused\n");
        } else {
            say("load: "); say_bytes((const uint8_t*)m->name, m->name_len); say(" and an earlier module disagree on the texts of ");
            say_name(n->f2); say("\n");
        }
    }
    notes_n = 0;
}

/* The native function for a name that no carried module offers. One that this image really has (services.c) is real. Any other
 * answers 0 and is counted: a stub. */
static void serve(size_t i) {
    struct service* s = &services[numbers[i]];
    uint32_t id = functions[i].f1;
    s->name = name_text(id, &s->name_len);
    const uint8_t* text = (const uint8_t*)s->name;
    s->fn = service_find(text, s->name_len, &s->op);
    s->kind = s->fn ? REAL : (s->name_len > 5 && memcmp(s->name, "host_", 5) == 0) ? STUB_HOST : STUB_ABSENT;
    s->answer = s->fn ? 0 : stub_answer(text, s->name_len);
    s->params = (uint8_t)shapes[i].f0;
    s->returns = shapes[i].f1;
    services_n++;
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

/* Loads one module, and offers its functions. */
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
    m->born_ms = milliseconds();
    m->footer = m->text_len;
    for (size_t at = 0; at + 9 <= m->text_len; at++)
        if (m->text[at] == '/' && memcmp(m->text + at, "// cas10:", 9) == 0) m->footer = at;

    load_Added added = load_add(
        REF(u8, c->built, c->built_end - c->built), m->name_id, MUT(u8, code, CODE), MUT(u32, ends, CODE), MUT(u32, elses, CODE),
        MUT(built_Extern, externs, EXTERNS), MUT(built_Function, bfuncs, FUNCS), MUT(built_Site, sites, SITES), MUT(built_Piece, pieces, PIECES),
        MUT(machine_Func, funcs, FUNCS), MUT(u32, globals, GLOBALS), REF(core_option_Option_of_usize, maps, MAPS), MUT(whole_Program, progs, MODS),
        MUT(load_Part, parts, MODS), MUT(usize, pages, MODS), MUT(whole_Bridge, bridges, MODS), MUT(registry_Module, modules, MODS),
        MUT(gate_Place, places, MODS), MUT(clamp_Count, counts, MODS), (uint8_t*)&used);
    switch (added.tag) {
    case 0: break;
    case 1: leave_out(c, m, "built::read refuses it"); return;
    case 2: leave_out(c, m, "built::lay refuses it"); return;
    case 3: leave_out(c, m, "it asks for more than 1008 pages, and memory::MOST is 1024 with the 16 to grow by"); return;
    case 4: leave_out(c, m, "a piece of its data is outside its memory"); return;
    case 5: leave_out(c, m, "two of its calls share bytes"); return;
    case 6: refuse("too many modules", c->path, strlen(c->path));
    case 7: refuse("no room for the code of", m->name, m->name_len);
    default: refuse("no room for the memory of", m->name, m->name_len);
    }
    sync();
    m->built = added.u.v0.f0;
    m->externs_at = parts[who].f0; m->bfuncs_at = progs[who].f2; m->sites_at = parts[who].f2; m->pieces_at = parts[who].f4;
    for (size_t i = 0; i < progs[who].f3; i++)
        if (!funcs[progs[who].f2 + i].f5) {
            say("load: "); say_bytes((const uint8_t*)m->name, m->name_len); say("."); say_function(who, i);
            say(": its blocks do not match up, so it will stop when it is called\n");
        }
    if (!load_offer_all(who, REF(u8, code, CODE), REF(built_Function, bfuncs, FUNCS), REF(whole_Program, progs, MODS), MUT(u8, texts, TEXTS),
                        MUT(load_Name, names, NAMES), MUT(usize, slots, NAMES * 2), (uint8_t*)&known, MUT(gate_Function, functions, OFFERS),
                        MUT(route_Shape, shapes, OFFERS), MUT(usize, numbers, OFFERS), MUT(usize, kinds_at, OFFERS), MUT(bridge_Kind, kinds, KINDS),
                        MUT(load_Offer, offered, NAMES), MUT(load_Note, notes, 256), (uint8_t*)&notes_n, (uint8_t*)&used))
        refuse("too many functions or names", NULL, 0);
    sync();
    say_notes();
}

/* Puts a module's pieces of data into its memory. */
void place_data(size_t who) {
    if (!load_place_data(who, REF(u8, code, CODE), REF(built_Piece, pieces, PIECES), REF(whole_Program, progs, mods_n), REF(load_Part, parts, MODS),
                         REF(usize, pages, MODS), MUT(core_option_Option_of_usize, maps, MAPS), MUT(memory_Frame, frames, FRAMES),
                         MUT(u8, bytes, sizeof bytes)))
        refuse("no frame is free for the data of", mods[who].name, mods[who].name_len);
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

/* Turns the names in a module's calls into numbers. */
static void link_one(size_t who) {
    const struct module* m = &mods[who];
    if (!load_name_calls(who, REF(u8, code, CODE), REF(built_Function, bfuncs, FUNCS), REF(built_Extern, externs, EXTERNS), REF(built_Site, sites, SITES),
                         REF(whole_Program, progs, MODS), REF(load_Part, parts, MODS), MUT(u32, func_names, FUNCS), MUT(u32, extern_names, EXTERNS),
                         MUT(u32, site_names, SITES), MUT(u8, texts, TEXTS), MUT(load_Name, names, NAMES), MUT(usize, slots, NAMES * 2),
                         (uint8_t*)&known, used))
        refuse("too many names", NULL, 0);
    size_t offers_before = offers_n;
    load_Linked linked = load_link(
        who, SERVICES, MUT(u8, code, CODE), REF(built_Extern, externs, EXTERNS), REF(built_Site, sites, SITES), MUT(whole_Program, progs, MODS),
        REF(load_Part, parts, MODS), REF(u32, func_names, FUNCS), REF(u32, extern_names, EXTERNS), REF(u32, site_names, SITES), MUT(usize, func_at, NAMES),
        MUT(usize, extern_at, NAMES), MUT(usize, host_at, NAMES), MUT(machine_Host, hosts, HOSTS), MUT(u32, host_names, HOSTS),
        MUT(gate_Function, functions, OFFERS), MUT(route_Shape, shapes, OFFERS), MUT(usize, numbers, OFFERS), MUT(usize, kinds_at, OFFERS),
        MUT(bridge_Kind, kinds, KINDS), MUT(load_Offer, offered, NAMES), MUT(load_Note, notes, 256), (uint8_t*)&notes_n, (uint8_t*)&used);
    sync();
    for (size_t i = offers_before; i < offers_n; i++) serve(i);
    say_notes();
    switch (linked.tag) {
    case 0: return;
    case 1:
        say("LOAD REFUSED: "); say_bytes((const uint8_t*)m->name, m->name_len); say(" calls "); say_name(linked.u.v1.f0);
        say(", has no extern line for it, and no carried module has it\n");
        stop();
    case 2: refuse("too many functions", NULL, 0);
    case 3: refuse("too many native functions", NULL, 0);
    default: refuse("too many asked functions", NULL, 0);
    }
}

void load_all(void) {
    /* Module 0 is the native one: the kernel's own code answers its functions. */
    static const char native[] = "native";
    known = load_begin_names(MUT(usize, slots, NAMES * 2));
    mods[0].name = native; mods[0].name_len = 6; mods[0].name_id = name_id((const uint8_t*)native, 6, 1);
    core_option_Option_of_load_Used begun = load_begin(
        mods[0].name_id, MUT(whole_Program, progs, MODS), MUT(load_Part, parts, MODS), MUT(usize, pages, MODS), MUT(whole_Bridge, bridges, MODS),
        MUT(registry_Module, modules, MODS), MUT(gate_Place, places, MODS), MUT(clamp_Count, counts, MODS), MUT(core_option_Option_of_usize, maps, MAPS),
        MUT(memory_Frame, frames, FRAMES), REF(u8, bytes, sizeof bytes), MUT(load_Offer, offered, NAMES));
    if (begun.tag != 1) refuse("the tables do not fit each other", NULL, 0);
    used = begun.u.v1.f0;
    sync();
    for (uint64_t i = 0; i < carried_count; i++) load_one(&carried[i]);
    for (size_t who = 1; who < mods_n; who++) link_one(who);
    /* Every function is there now, so those of one name are chained. Whatever adds or removes one later has to do this again. */
    if (!gate_index(REF(gate_Function, functions, offers_n), MUT(usize, name_first, NAMES + 1), MUT(usize, name_next, OFFERS))) refuse("too many functions or names", NULL, 0);
    for (size_t who = 1; who < mods_n; who++) place_data(who);
    for (size_t who = 1; who < mods_n; who++) {
        struct module* m = &mods[who];
        say("module "); say_number(who); say(" "); say_bytes((const uint8_t*)m->name, m->name_len);
        say(": "); say_number(progs[who].f1); say(" bytes built, "); say_number(m->built.f5); say(" functions, ");
        say_number(m->built.f6); say(" calls, "); say_number(progs[who].f5); say(" names asked, "); say_number(m->built.f7);
        say(" globals, "); say_number(m->built.f9); say(" pieces of data, "); say_number(pages[who]); say(" pages, bridge ");
        say_number(bridges[who].f0); say(" to "); say_number(bridges[who].f1);
        say("\n");
    }
    size_t real = 0, stub_host = 0, stub_absent = 0;
    for (size_t s = 0; s < services_n; s++) { if (services[s].kind == REAL) real++; else if (services[s].kind == STUB_HOST) stub_host++; else stub_absent++; }
    say("loaded "); say_number(mods_n - 1); say(" modules: "); say_number(code_n); say(" bytes, "); say_number(funcs_n); say(" functions, ");
    say_number(offers_n - services_n); say(" offered by name. native: "); say_number(real); say(" real, "); say_number(stub_host);
    say(" host stubs, "); say_number(stub_absent); say(" stubs for functions of modules that are not carried\n");
    say("pools used: "); say_number(used.f5); say(" calls, "); say_number(used.f6); say(" pieces, "); say_number(used.f4);
    say(" extern lines, "); say_number(hosts_n); say(" names asked, "); say_number(globals_n); say(" globals, "); say_number(known.f0);
    say(" names, "); say_number(kinds_n); say(" numbers of offered functions, "); say_number(maps_n); say(" granules of addresses\n");
    if (refused_n) { say("not loaded: "); say_number(refused_n); say(" modules\n"); }
}
