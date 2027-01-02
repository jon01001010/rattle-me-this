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
/* Not zeroed at the start, which would take a while: a granule is cleared when a module gets it (memory::hold). */
uint8_t bytes[FRAMES * 4096ull] __attribute__((section(".bss.noinit"), aligned(4096)));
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
size_t services_n;                         /* how many native functions have a number: the crate's `natives` */
static uint8_t is_real[SERVICES];          /* which of them this image really has: a module that is loaded later can't take their names */

/* A module that cannot be loaded is left out, and said: the others load. (Running out of a pool that all modules share stops the
 * image instead: `refuse`.) */
static void leave_out(const struct carried* c, const struct module* m, const char* why) {
    say("NOT LOADED: "); say(c->path); say(": "); say(why); say("\n");
    if (refused_n < MODS) refused[refused_n++] = (struct refused){c->path, m->name, m->name_len, why};
}

static _Noreturn void refuse(const char* what, const char* name, size_t len) {
    boot_echo(); say("LOAD REFUSED: "); say(what);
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
    for (size_t m = 1; len && m < mods_n; m++)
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
#ifdef NATIVE
    native_epoch++;
#endif
    mods_n = used.f0; code_n = used.f1; funcs_n = used.f2; hosts_n = used.f3; offers_n = used.f7; kinds_n = used.f8; maps_n = used.f9;
    globals_n = used.f10; services_n = used.f11;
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
    s->calls = 0;
    is_real[numbers[i]] = s->fn != NULL;
}

/* Finds the native function for every entry from `from` on that is the native module's. */
static void serve_from(size_t from) {
    for (size_t i = from; i < offers_n; i++) if (functions[i].f0 == 0 && functions[i].f1 != 0) serve(i);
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

/* A module's text, and where its footer begins. */
void set_text(struct module* m, const uint8_t* text, size_t len) {
    memset(m, 0, sizeof *m);
    m->text = text;
    m->text_len = m->footer = len;
    m->born_ms = milliseconds();
    for (size_t at = 0; at + 9 <= len; at++)
        if (text[at] == '/' && memcmp(text + at, "// cas10:", 9) == 0) m->footer = at;
}

/* Where the crate put its parts, and which of its functions can't run. */
static void look_at(size_t who) {
    struct module* m = &mods[who];
    m->externs_at = parts[who].f0; m->bfuncs_at = progs[who].f2; m->sites_at = parts[who].f2; m->pieces_at = parts[who].f4;
    for (size_t i = 0; i < progs[who].f3; i++)
        if (!funcs[progs[who].f2 + i].f5) {
            say("load: "); say_bytes((const uint8_t*)m->name, m->name_len); say("."); say_function(who, i);
            say(": its blocks do not match up, so it will stop when it is called\n");
        }
}

/* How many pages a module may have. NEos gives every module's memory room to grow when it grows. Here the room is a part of `maps`
 * that is set aside at load, so only a module whose text has the word mem_grow gets any: as far as memory::MOST, or as far as
 * there is room with some kept for the modules after it. */
static size_t most_pages(const uint8_t* text, size_t len) {
    static const char word[] = "mem_grow";
    const size_t w = sizeof word - 1;
    int is_comment = 0;
    for (size_t i = 0; i < len; i++) {
        if (text[i] == '\n') is_comment = 0;
        else if (text[i] == '/' && i + 1 < len && text[i + 1] == '/') is_comment = 1;
        if (is_comment || text[i] != 'm' || len - i < w || memcmp(text + i, word, w) != 0) continue;
        size_t left = (MAPS - maps_n) / 16, kept = 8192;
        return left > kept ? left - kept : 0;
    }
    return 0;
}

/* Loads one module, and offers its functions. */
static void load_one(const struct carried* c) {
    if (mods_n >= MODS) refuse("too many modules", c->path, strlen(c->path));
    size_t who = mods_n;
    struct module* m = &mods[who];
    set_text(m, c->text, (size_t)(c->text_end - c->text));
    size_t name_len = 0;
    const uint8_t* name = line_value(m->text, m->text_len, "// name:", &name_len);
    m->name = (const char*)name;
    m->name_len = name ? name_len : 0;
    if (!name || !name_len) { leave_out(c, m, "no // name: line at its top"); return; }
    if (module_named((const char*)name, name_len) >= 0) { leave_out(c, m, "a module of that name is loaded already"); return; }
    m->name_id = name_id(name, name_len, 1);
    load_Added added = load_add(
        REF(u8, c->built, c->built_end - c->built), m->name_id, most_pages(m->text, m->text_len), MUT(u8, code, CODE), MUT(u32, ends, CODE), MUT(u32, elses, CODE),
        MUT(built_Extern, externs, EXTERNS), MUT(built_Function, bfuncs, FUNCS), MUT(built_Site, sites, SITES), MUT(built_Piece, pieces, PIECES),
        MUT(machine_Func, funcs, FUNCS), MUT(u32, globals, GLOBALS), REF(core_option_Option_of_usize, maps, MAPS), MUT(whole_Program, progs, MODS),
        MUT(load_Part, parts, MODS), MUT(usize, pages, MODS), MUT(whole_Bridge, bridges, MODS), MUT(registry_Module, modules, MODS),
        MUT(gate_Place, places, MODS), MUT(clamp_Count, counts, MODS), (uint8_t*)&used);
    switch (added.tag) {
    case 0: break;
    case 1: leave_out(c, m, "built::read refuses it"); return;
    case 2: leave_out(c, m, "built::lay refuses it"); return;
    case 3: leave_out(c, m, "it asks for more than 3072 pages, which is memory::MOST"); return;
    case 4: leave_out(c, m, "a piece of its data is outside its memory"); return;
    case 5: leave_out(c, m, "two of its calls share bytes"); return;
    case 6: refuse("too many modules", c->path, strlen(c->path));
    case 7: refuse("no room for the code of", m->name, m->name_len);
    default: refuse("no room for the memory of", m->name, m->name_len);
    }
    sync();
    m->built = added.u.v0.f0;
    look_at(who);
    if (!load_offer_all(who, REF(u8, code, CODE), REF(built_Function, bfuncs, FUNCS), REF(whole_Program, progs, MODS), MUT(u8, texts, TEXTS),
                        MUT(load_Name, names, NAMES), MUT(usize, slots, NAMES * 2), (uint8_t*)&known, MUT(gate_Function, functions, OFFERS),
                        MUT(route_Shape, shapes, OFFERS), MUT(usize, numbers, OFFERS), MUT(usize, kinds_at, OFFERS), MUT(bridge_Kind, kinds, KINDS),
                        MUT(load_Offer, offered, NAMES), MUT(load_Note, notes, 256), (uint8_t*)&notes_n, (uint8_t*)&used))
        refuse("too many functions or names", NULL, 0);
    sync();
    say_notes();
}

/* The card's file that a module came from, as it is now. */
void came_from(size_t who, const char* file) {
    struct module* m = &mods[who];
    size_t n = strlen(file);
    if (n >= sizeof m->file) return;
    memcpy(m->file, file, n + 1);
    m->file_foot = m->footer;
    m->file_len = m->text_len;
}

/* A file that was left out because two of its functions have one name: the person is told which (source.c). */
static void left_twice(const char* path, const uint8_t* text, size_t len) {
    static char whys[16][96];
    static size_t n;
    char* why = whys[n < 16 ? n++ : 15];
    size_t l = strlen(same_name);
    memcpy(why, same_name, l + 1);
    struct module m = {0};
    m.name = (const char*)line_value(text, len, "// name:", &m.name_len);
    leave_out(&(struct carried){path, text, text + len, NULL, NULL}, &m, why);
}

/* Loads a module from its text alone, as a file of the card has it: `parse` makes its bytes here. The text stays where it is. */
void load_file(const char* path, const uint8_t* text, size_t len) {
    const uint8_t* built;
    long n = parse_text(path, (const char*)text, len, &built);
    struct carried c = {path, text, text + len, built, built + (n < 0 ? 0 : n)};
    size_t before = mods_n;
    if (n < 0 && same_name[0]) left_twice(path, text, len);
    else if (n < 0) leave_out(&c, &(struct module){0}, "it could not be parsed");
    else load_one(&c);
    if (mods_n > before) came_from(before, path);
}

/* Puts a module's pieces of data into its memory. */
void place_data(size_t who) {
    if (!load_place_data(who, REF(u8, code, CODE), REF(built_Piece, pieces, PIECES), REF(whole_Program, progs, mods_n), REF(load_Part, parts, MODS),
                         REF(usize, pages, MODS), MUT(core_option_Option_of_usize, maps, MAPS), MUT(memory_Frame, frames, FRAMES),
                         MUT(u8, bytes, sizeof bytes)))
        refuse("no frame is free for the data of", mods[who].name, mods[who].name_len);
}

/* DATA LINES, as NEos's app_place: a module's data blocks put at their places in its memory, as its header's `// place:` lines say.
 * Before the first call into it, each time it is built. 0, or -1 with the reason in place_error: the module must not run then. */
#include "place.h"
const char* place_error;
static int place_rd(void* u, const char* block, uint32_t off, char* out, uint32_t n) {
    long got = block_read(u, block, off, (uint8_t*)out, n);
    return got < 0 ? -1 : (int)got;
}
static int place_wr(void* u, uint32_t addr, const uint8_t* p, size_t n) { return mem_put((size_t)((struct module*)u - mods), addr, p, n); }
int place_lines(size_t who) {
    static char why[96];
    struct module* m = &mods[who];
    if (!m->text || nb_place_all((const char*)m->text, m->text_len, place_rd, place_wr, m, why, sizeof why) >= 0) return 0;
    place_error = why;
    say("[nb] "); say_bytes((const uint8_t*)m->name, m->name_len); say(" cannot run: "); say(why); say("\n");
    return -1;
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
    serve_from(offers_before);
    say_notes();
    switch (linked.tag) {
    case 0: return;
    case 1:
        boot_echo(); say("LOAD REFUSED: "); say_bytes((const uint8_t*)m->name, m->name_len); say(" calls "); say_name(linked.u.v1.f0);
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
    if (carried_count == 0) card_load();       /* the kernel's own way. Only the images of test.sh carry modules */
    for (uint64_t i = 0; i < carried_count; i++) {
        load_one(&carried[i]);
        boot_step("loading", mods[mods_n - 1].name, mods[mods_n - 1].name_len, i + 1, carried_count);
    }
    boot_step("connecting the modules", "", 0, 1, 1);
    for (size_t who = 1; who < mods_n; who++) link_one(who);
    /* Every function is there now, so those of one name are chained. Whatever adds or removes one later has to do this again. */
    if (!gate_index(REF(gate_Function, functions, offers_n), MUT(usize, name_first, NAMES + 1), MUT(usize, name_next, OFFERS))) refuse("too many functions or names", NULL, 0);
    for (size_t who = 1; who < mods_n; who++) place_data(who);
    for (size_t who = 1; who < mods_n; who++) if (place_lines(who) != 0) modules[who].f1.tag = 3;      /* Dead: no call goes to it */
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

/* ── While the system runs ──────────────────────────────────────────── */

extern uint32_t stack[], locals[], depth;
extern machine_Running calls[];
extern whole_Act acts[];
extern route_Open path[];
extern bridge_Piece carried_pieces[];
extern whole_Carried jobs[];
extern uint64_t marks[], acts_n;

/* What is open, as load::load_new and load::take_out take it at their end. */
#define OPEN REF(u32, stack, STACK), REF(machine_Running, calls, CALLS), REF(u32, locals, LOCALS), REF(whole_Act, acts, ACTS), acts_n, \
    REF(route_Open, path, PATH), depth, REF(bridge_Piece, carried_pieces, ACTS * 4), REF(whole_Carried, jobs, ACTS)

extern uint32_t mem_refused[];
int is_loaded(size_t who) { return who < mods_n && modules[who].f1.tag != 0; }

const char* text_error;           /* why load_text refused */

/* Loads one more module from its text and the bytes that were made of it. Its slot, or -1: then nothing of it is there, and
 * text_error says why. The text has to stay where it is until unload(). */
long load_text(const uint8_t* text, size_t len, const char* name, size_t name_len, const uint8_t* built, size_t built_len) {
    static const char* const left[] = {
        "", "built::read refuses it", "built::lay refuses it", "it asks for more memory than a module may have", "a piece of its data is outside its memory",
        "two of its calls share bytes", "there are too many modules", "there is no room for its code", "there is no room for its memory",
    };
    static const char* const unlinked[] = {
        "", "it calls a function that has no extern line, and that nobody has", "there are too many functions", "there are too many native functions",
        "there are too many asked functions",
    };
    uint32_t id = (uint32_t)load_name_of(REF(u8, (const uint8_t*)name, name_len), MUT(u8, texts, TEXTS), MUT(load_Name, names, NAMES),
                                         MUT(usize, slots, NAMES * 2), (uint8_t*)&known);
    if (id == 0) { text_error = "there are too many names"; return -1; }
    size_t who = mods_n, offers_before = offers_n;
    load_Joined joined = load_load_new(
        REF(u8, built, built_len), id, most_pages(text, len), REF(bool, is_real, SERVICES), SERVICES, MUT(u8, code, CODE), MUT(u32, ends, CODE), MUT(u32, elses, CODE),
        MUT(built_Extern, externs, EXTERNS), MUT(built_Function, bfuncs, FUNCS), MUT(built_Site, sites, SITES), MUT(built_Piece, pieces, PIECES),
        MUT(machine_Func, funcs, FUNCS), MUT(u32, globals, GLOBALS), MUT(core_option_Option_of_usize, maps, MAPS), MUT(memory_Frame, frames, FRAMES),
        MUT(u8, bytes, sizeof bytes), MUT(whole_Program, progs, MODS), MUT(load_Part, parts, MODS), MUT(usize, pages, MODS),
        MUT(whole_Bridge, bridges, MODS), MUT(registry_Module, modules, MODS), MUT(gate_Place, places, MODS), MUT(clamp_Count, counts, MODS),
        MUT(u32, func_names, FUNCS), MUT(u32, extern_names, EXTERNS), MUT(u32, site_names, SITES), MUT(u8, texts, TEXTS), MUT(load_Name, names, NAMES),
        MUT(usize, slots, NAMES * 2), (uint8_t*)&known, MUT(usize, func_at, NAMES), MUT(usize, extern_at, NAMES), MUT(usize, host_at, NAMES),
        MUT(machine_Host, hosts, HOSTS), MUT(u32, host_names, HOSTS), MUT(gate_Function, functions, OFFERS), MUT(usize, name_first, NAMES + 1),
        MUT(usize, name_next, OFFERS), MUT(route_Shape, shapes, OFFERS), MUT(usize, numbers, OFFERS), MUT(usize, kinds_at, OFFERS),
        MUT(bridge_Kind, kinds, KINDS), MUT(load_Offer, offered, NAMES), MUT(load_Note, notes, 256), (uint8_t*)&notes_n, (uint8_t*)&used,
        MUT(usize, marks, MODS), OPEN);
    if (joined.tag != 0) {
        /* The crate has taken it out again. */
        sync();
        notes_n = 0;
        switch (joined.tag) {
        case 1: text_error = left[joined.u.v1.f0.tag]; break;
        case 2: text_error = "there are too many functions or names"; break;
        case 3:
            text_error = unlinked[joined.u.v3.f0.tag];
            if (joined.u.v3.f0.tag == 1) { say("load: "); say_name(joined.u.v3.f0.u.v1.f0); say(" has no extern line, and nobody has it\n"); }
            break;
        default: text_error = "no memory is free for its data";
        }
        return -1;
    }
    sync();
#ifdef NATIVE
    native_forget(who);
#endif
    struct module* m = &mods[who];
    set_text(m, text, len);
    m->name = name_text(id, &m->name_len);
    m->name_id = id;
    m->built.f5 = progs[who].f3;
    look_at(who);
    serve_from(offers_before);
    say_notes();
    dirty_seq++;
    if (place_lines(who) != 0) {
        unload(who);
        text_error = place_error;
        return -1;
    }
    return (long)who;
}

/* Takes a module out. 0: a call into it or from it is open, or there is no such module. */
int unload(size_t who) {
    if (!load_take_out(
            who, REF(u8, code, CODE), REF(u32, ends, CODE), REF(u32, elses, CODE), REF(built_Extern, externs, EXTERNS), REF(built_Function, bfuncs, FUNCS),
            REF(built_Site, sites, SITES), REF(built_Piece, pieces, PIECES), REF(machine_Func, funcs, FUNCS), REF(u32, globals, GLOBALS),
            REF(whole_Program, progs, MODS), REF(load_Part, parts, MODS), REF(usize, pages, MODS), REF(whole_Bridge, bridges, MODS),
            MUT(registry_Module, modules, MODS), REF(gate_Place, places, MODS), REF(clamp_Count, counts, MODS), MUT(core_option_Option_of_usize, maps, MAPS),
            MUT(memory_Frame, frames, FRAMES), REF(u8, bytes, sizeof bytes), REF(u8, texts, TEXTS), REF(load_Name, names, NAMES),
            REF(usize, slots, NAMES * 2), known, REF(machine_Host, hosts, HOSTS), REF(u32, host_names, HOSTS), MUT(gate_Function, functions, OFFERS),
            MUT(usize, name_first, NAMES + 1), MUT(usize, name_next, OFFERS), REF(route_Shape, shapes, OFFERS), MUT(usize, numbers, OFFERS),
            REF(usize, kinds_at, OFFERS), REF(bridge_Kind, kinds, KINDS), MUT(load_Offer, offered, NAMES), (uint8_t*)&used, REF(usize, marks, MODS), OPEN))
        return 0;
    sync();
    files_forget(&mods[who]);
    mem_refused[who] = 0;
    source_forget(mods[who].text);
    usb_forget(who);
    memset(&mods[who], 0, sizeof mods[who]);
    dirty_seq++;
    return 1;
}

/* How much of the pools is taken, on the serial line. */
void say_pools(void) {
    size_t free_frames = 0, there = 0;
    for (size_t f = 0; f < FRAMES; f++) free_frames += frames[f].tag == 0;
    for (size_t m = 1; m < mods_n; m++) there += (size_t)is_loaded(m);
    say("pools: "); say_number(there); say(" modules, "); say_number(mods_n); say(" slots, "); say_number(code_n); say(" bytes of code, ");
    say_number(funcs_n); say(" functions, "); say_number(offers_n); say(" offers, "); say_number(services_n); say(" native, "); say_number(kinds_n);
    say(" kinds, "); say_number(maps_n); say(" granules, "); say_number(globals_n); say(" globals, "); say_number(known.f0); say(" names, ");
    say_number(free_frames); say(" frames free\n");
}
