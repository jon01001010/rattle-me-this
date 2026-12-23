/* The native functions that this image really has. Every other name that a module asks for, and that no carried module offers, is
 * a stub (load.c): it answers 0, changes nothing, and is counted. services_report prints the count of each.
 *
 * What is real here follows NEos's own services: the drawing calls are NEos's code (neos/draw_shapes.c), and the others are
 * written after host/host_time.c, host/host_dispatch.c and the hs_* functions of shell/shell_host.c. Nothing here is proven. */
#include "glue.h"
#include "canvas.h"

size_t drawing_for;
static int call_ok = 1;

static const struct module* module_at(const struct call* c, uint32_t addr) {
    char name[64];
    size_t n = mem_text(c->caller, addr, name, sizeof name);
    long m = module_named(name, n);
    return m < 0 ? NULL : &mods[m];
}

/* host_draw_*: `op` is the call's place in neos/draw_shapes.h. */
static int32_t draw(const struct call* c, int op) {
    int32_t a[6] = {0}, result = 0;
    if (c->n > 6) return 0;
    for (size_t i = 0; i < c->n; i++) a[i] = (int32_t)c->args[i];
    drawing_for = c->caller;
    canvas_call(op, a, (int)c->n, &result);
    return result;
}

static int32_t time_ms(const struct call* c, int op) {
    (void)c; (void)op;
    return (int32_t)(milliseconds() & 0x7fffffff);
}

static int32_t time_us(const struct call* c, int op) {
    (void)c; (void)op;
    return (int32_t)microseconds();
}

static int32_t print(const struct call* c, int op) {
    (void)op;
    say("[module "); say_bytes((const uint8_t*)mods[c->caller].name, mods[c->caller].name_len); say("] ");
    say_signed((int32_t)c->args[0]); say("\n");
    return 0;
}

static int32_t print_str(const struct call* c, int op) {
    (void)op;
    char text[256];
    mem_text(c->caller, c->args[0], text, sizeof text);
    say("[module "); say_bytes((const uint8_t*)mods[c->caller].name, mods[c->caller].name_len); say("] "); say(text); say("\n");
    return 0;
}

/* Writes a text into the caller's memory, cut to `max` with its 0. Its length, or -1. */
static int32_t give_text(const struct call* c, uint32_t addr, int32_t max, const char* text, size_t len) {
    if (max <= 0) return -1;
    if (len > (size_t)max - 1) len = (size_t)max - 1;
    uint8_t zero = 0;
    if (mem_put(c->caller, addr, (const uint8_t*)text, len) != 0 || mem_put(c->caller, addr + (uint32_t)len, &zero, 1) != 0) return -1;
    return (int32_t)len;
}

/* host_cas10_str(module, key, to, max): a footer value as text. Its length, or -1. */
static int32_t cas10_str(const struct call* c, int op) {
    (void)op;
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], key, sizeof key);
    int n = m ? footer_get(m, key, value, sizeof value) : -1;
    return n < 0 ? -1 : give_text(c, c->args[2], (int32_t)c->args[3], value, (size_t)n);
}

/* host_cas10_num(module, key, index, default): the index-th whole number of a footer value. */
static int32_t cas10_num(const struct call* c, int op) {
    (void)op;
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], key, sizeof key);
    if (!m || footer_get(m, key, value, sizeof value) < 0) return (int32_t)c->args[3];
    const char* v = value;
    for (int32_t i = 0; *v; i++) {
        while (*v == ' ') v++;
        if (!*v) break;
        const char* start = v;
        int negative = 0;
        if (*v == '-' || *v == '+') { negative = *v == '-'; v++; }
        if (*v < '0' || *v > '9') break;
        int64_t number = 0;
        while (*v >= '0' && *v <= '9') { if (number < 4000000000ll) number = number * 10 + (*v - '0'); v++; }
        (void)start;
        if (i == (int32_t)c->args[2]) return (int32_t)(negative ? -number : number);
    }
    return (int32_t)c->args[3];
}

/* host_cas10_get(module, key, default): a footer value as one number. */
static int32_t cas10_get(const struct call* c, int op) {
    (void)op;
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], key, sizeof key);
    if (!m || footer_get(m, key, value, sizeof value) < 1) return (int32_t)c->args[2];
    const char* v = value;
    while (*v == ' ') v++;
    int negative = *v == '-';
    if (*v == '-' || *v == '+') v++;
    int64_t number = 0;
    while (*v >= '0' && *v <= '9') { if (number < 4000000000ll) number = number * 10 + (*v - '0'); v++; }
    return (int32_t)(negative ? -number : number);
}

static void number_text(int64_t value, char* to) {
    char digits[24];
    int n = 0, k = 0;
    uint64_t v = value < 0 ? (uint64_t)-value : (uint64_t)value;
    do { digits[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    if (value < 0) to[k++] = '-';
    while (n) to[k++] = digits[--n];
    to[k] = 0;
}

/* host_cas10_set(module, key, number) and host_cas10_put(module, key, text): kept in memory only. */
static int32_t cas10_set(const struct call* c, int op) {
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], key, sizeof key);
    if (op == 0) number_text((int32_t)c->args[2], value);
    else mem_text(c->caller, c->args[2], value, 105);
    if (m && key[0] && strcmp(key, "changed") != 0) footer_set(m, key, value);
    return 0;
}

/* host_cas9_get(module, key, to, max): a field of the header. */
static int32_t cas9_get(const struct call* c, int op) {
    (void)op;
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    if (!m) return -1;
    mem_text(c->caller, c->args[1], key, sizeof key);
    int n;
    if (strcmp(key, "name") == 0) { n = (int)m->name_len; memcpy(value, m->name, m->name_len); value[n] = 0; }
    else n = header_get(m, key, value, sizeof value);
    if (n < 0 && strcmp(key, "format") == 0) { memcpy(value, "nb", 3); n = 2; }
    if (n < 0 && strcmp(key, "memory") == 0) { memcpy(value, "1", 2); n = 1; }
    if (n < 0 && strcmp(key, "init") == 0) { value[0] = 0; n = 0; }
    return n < 0 ? -1 : give_text(c, c->args[2], (int32_t)c->args[3], value, (size_t)n);
}

static uint8_t piece[65536];

/* host_data_read(module, block, to, max), host_data_size(module, block), host_data_read_at(module, block, offset, to, n). */
static int32_t data_read(const struct call* c, int op) {
    char name[24];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], name, sizeof name);
    if (!m) return -1;
    if (op == 1) return (int32_t)block_size(m, name);
    uint32_t offset = op == 2 ? c->args[2] : 0, to = op == 2 ? c->args[3] : c->args[2];
    int32_t max = (int32_t)(op == 2 ? c->args[4] : c->args[3]);
    if ((int32_t)offset < 0 || (op == 2 && max < 0)) return -1;
    long size = block_size(m, name);
    if (size < 0) return -1;
    int32_t done = 0;
    while (done < max) {
        size_t want = (size_t)(max - done) > sizeof piece ? sizeof piece : (size_t)(max - done);
        long got = block_read(m, name, offset + (uint32_t)done, piece, want);
        if (got <= 0) break;
        if (mem_put(c->caller, to + (uint32_t)done, piece, (size_t)got) != 0) return op == 2 ? 0 : -1;
        done += (int32_t)got;
    }
    return done;
}

/* host_data_write(module, block, from, len): the block's new content, kept in memory only. */
static int32_t data_write(const struct call* c, int op) {
    (void)op;
    char name[24];
    static uint8_t buffer[262144];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], name, sizeof name);
    int32_t len = (int32_t)c->args[3];
    if (!m || len < 0 || (size_t)len > sizeof buffer || mem_get(c->caller, c->args[2], buffer, (size_t)len) != 0) return -1;
    return block_write(m, name, buffer, (size_t)len) == 0 ? len : -1;
}

static int32_t dirty(const struct call* c, int op) {
    (void)c; (void)op;
    return (int32_t)dirty_seq;
}

/* host_mod_domain_of(module): -1 if there is no such module. Every carried module is on domain 1. */
static int32_t domain_of(const struct call* c, int op) {
    (void)op;
    return module_at(c, c->args[0]) ? 1 : -1;
}

/* The function that has the name, if it is one that really answers: a carried module's, or a real native one. */
static long provider(const struct call* c, uint32_t addr) {
    char name[64];
    size_t n = mem_text(c->caller, addr, name, sizeof name);
    long f = function_named(name_id((const uint8_t*)name, n, 0));
    if (f < 0) return -1;
    if (functions[f].f0 == 0 && services[numbers[f]].kind != REAL) return -1;
    return f;
}

/* host_providers(name): how many modules have the function. A stub counts as none. */
static int32_t providers(const struct call* c, int op) {
    (void)op;
    return provider(c, c->args[0]) >= 0 ? 1 : 0;
}

static int32_t was_ok(const struct call* c, int op) {
    (void)c; (void)op;
    return call_ok;
}

/* host_call(name, args, n, texts): calls the function that has the name. The numbers are read from the caller's memory. Bit i of
 * `texts` says that number i is the address of a text, which goes into the callee's memory. -1 if it could not be called. */
static int32_t call_by_name(const struct call* c, int op) {
    (void)op;
    uint32_t args[16];
    static char texts[LEVELS][16][256];
    const char* text_at[16] = {0};
    int32_t n = (int32_t)c->args[2];
    long f = provider(c, c->args[0]);
    call_ok = 0;
    if (f < 0) return -1;
    if (n < 0 || n > 16) n = 0;
    for (int32_t i = 0; i < n; i++) {
        uint8_t b[4];
        if (mem_get(c->caller, c->args[1] + (uint32_t)i * 4, b, 4) != 0) return -1;
        args[i] = (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
    }
    if (shapes[f].f0 != (uint32_t)n) return -1;
    if (functions[f].f0 == 0) {
        /* A native function: it reads the caller's memory itself. */
        struct service* s = &services[numbers[f]];
        struct call inner = {c->level, c->caller, args, (size_t)n};
        s->calls++;
        call_ok = 1;
        return s->fn(&inner, s->op);
    }
    if (c->level + 1 >= LEVELS) { say("host_call: too many levels\n"); return -1; }
    for (int32_t i = 0; i < n; i++)
        if (c->args[3] >> i & 1) {
            mem_text(c->caller, args[i], texts[c->level][i], 256);
            text_at[i] = texts[c->level][i];
        }
    struct ran ran = run_function(c->level + 1, functions[f].f0, numbers[f], args, (size_t)n, text_at);
    if (ran.how != RAN_DONE) {
        char name[64];
        say("host_call: ");
        mem_text(c->caller, c->args[0], name, sizeof name);
        say(name); say(" did not finish: ");
        say(ran_text(&ran)); say("\n");
        call_ok = 0;
        return -1;
    }
    call_ok = 1;
    return (int32_t)ran.value;
}

/* host_cas10_default(module, key, value): NEos's register module hands each module the shared defaults with this. */
static int32_t cas10_default(const struct call* c, int op) {
    (void)op;
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], key, sizeof key);
    mem_text(c->caller, c->args[2], value, 105);
    if (m && key[0] && strcmp(key, "changed") != 0) footer_default(m, key, value);
    return 0;
}

/* host_cas10_has(module, key), host_cas10_count(module), host_cas10_key / _val(module, index, to, max). */
static int32_t cas10_list(const struct call* c, int op) {
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    if (op == 0) {
        mem_text(c->caller, c->args[1], key, sizeof key);
        return m && footer_get(m, key, value, sizeof value) > 0;
    }
    if (!m) return -1;
    if (op == 1) return footer_count(m);
    if ((int32_t)c->args[1] < 0 || !footer_item(m, (int32_t)c->args[1], key, value, sizeof value)) return -1;
    const char* text = op == 2 ? key : value;
    return give_text(c, c->args[2], (int32_t)c->args[3], text, strlen(text));
}

/* Writes bytes with no 0 after them, as NEos's host_kreg.c does. */
static int32_t give_bytes(const struct call* c, uint32_t addr, int32_t max, const char* text, size_t len) {
    if (max <= 0) return -1;
    if (len > (size_t)max) len = (size_t)max;
    return mem_put(c->caller, addr, (const uint8_t*)text, len) == 0 ? (int32_t)len : -1;
}

/* host_kmod_count(), host_kmod_name(index, to, max): the modules that are loaded. Module 0, the native one, is listed too,
 * as NEos lists its host modules. */
static int32_t kmod(const struct call* c, int op) {
    if (op == 0) return (int32_t)mods_n;
    int32_t i = (int32_t)c->args[0];
    if (i < 0 || (size_t)i >= mods_n) return -1;
    return give_bytes(c, c->args[1], (int32_t)c->args[2], mods[i].name, mods[i].name_len);
}

/* host_kfn_count(module), host_kfn_name(module, index, to, max): a module's functions that can be called by name. */
static int32_t kfn(const struct call* c, int op) {
    extern uint64_t offers_n;
    const struct module* m = module_at(c, c->args[0]);
    if (!m) return -1;
    size_t who = (size_t)(m - mods);
    int32_t count = 0, want = op == 0 ? -1 : (int32_t)c->args[1];
    for (size_t f = 0; f < offers_n; f++) {
        if (functions[f].f0 != who) continue;
        if (count++ == want) {
            size_t len;
            const char* name = name_text(functions[f].f1, &len);
            return give_bytes(c, c->args[2], (int32_t)c->args[3], name, len);
        }
    }
    return op == 0 ? count : -1;
}

/* host_key_poll(): the next key, or -1. This image reads no keyboard: always -1. */
static int32_t no_key(const struct call* c, int op) {
    (void)c; (void)op;
    return -1;
}

/* host_screen_stat(which): what the screen was set to, as NEos's kernel_main.c fills it. */
static int32_t screen_stat(const struct call* c, int op) {
    extern struct fb screen_fb;
    (void)op;
    switch (c->args[0]) {
    case 0: case 2: case 4: return screen_fb.width;
    case 1: case 3: case 5: return screen_fb.height;
    case 6: return screen_fb.pitch;
    case 7: return screen_fb.pitch ? (int32_t)(screen_fb.size / (uint32_t)screen_fb.pitch) : 0;
    default: return 0;
    }
}

static const struct { const char* name; service_fn fn; int op; } real[] = {
    {"host_time_ms", time_ms, 0}, {"host_time_us", time_us, 0},
    {"host_print", print, 0}, {"host_printnum", print, 0}, {"host_print_str", print_str, 0},
    {"host_cas10_str", cas10_str, 0}, {"host_cas10_num", cas10_num, 0}, {"host_cas10_get", cas10_get, 0},
    {"host_cas10_set", cas10_set, 0}, {"host_cas10_put", cas10_set, 1}, {"host_cas9_get", cas9_get, 0},
    {"host_data_read", data_read, 0}, {"host_data_size", data_read, 1}, {"host_data_read_at", data_read, 2},
    {"host_data_write", data_write, 0}, {"host_dirty_seq", dirty, 0},
    {"host_cas10_default", cas10_default, 0}, {"host_cas10_has", cas10_list, 0}, {"host_cas10_count", cas10_list, 1},
    {"host_cas10_key", cas10_list, 2}, {"host_cas10_val", cas10_list, 3},
    {"host_kmod_count", kmod, 0}, {"host_kmod_name", kmod, 1}, {"host_kfn_count", kfn, 0}, {"host_kfn_name", kfn, 1},
    {"host_key_poll", no_key, 0}, {"host_screen_stat", screen_stat, 0},
    {"host_mod_domain_of", domain_of, 0}, {"host_providers", providers, 0}, {"host_call_ok", was_ok, 0}, {"host_call", call_by_name, 0},
};

/* The stubs that do not answer 0, because 0 means something to the module that asks: each answers what NEos answers when it
 * has nothing to give. They are stubs all the same, and are counted as stubs. */
static const struct { const char* name; int32_t answer; } absent[] = {
    {"host_kstat", -1},              /* 0 would be "core 0" and "no calls" for every index: sysinfo counts cores until -1 */
    {"host_kstat_row", -1}, {"host_kstat_fn", -1}, {"host_edge", -1}, {"host_kmod_index", -1}, {"host_caller", -1},
    {"host_card_list", -1}, {"host_card_read", -1}, {"host_load_failed", -1}, {"host_battery", -1},
};

int32_t stub_answer(const uint8_t* name, size_t len) {
    for (size_t i = 0; i < sizeof absent / sizeof absent[0]; i++)
        if (strlen(absent[i].name) == len && memcmp(absent[i].name, name, len) == 0) return absent[i].answer;
    return 0;
}

service_fn service_find(const uint8_t* name, size_t len, int* op) {
    for (int i = 0; i < DS_OPS; i++) {
        const char* n = ds_op_name(i);
        if (strlen(n) == len && memcmp(n, name, len) == 0) { *op = i; return draw; }
    }
    for (size_t i = 0; i < sizeof real / sizeof real[0]; i++)
        if (strlen(real[i].name) == len && memcmp(real[i].name, name, len) == 0) { *op = real[i].op; return real[i].fn; }
    *op = 0;
    return NULL;
}

/* The drawing calls that take an address read the memory of the module that made the call. */
static int draw_read(void* user, uint32_t addr, uint8_t* buf, size_t max, size_t* got) {
    (void)user;
    /* NEos's reader gives what there is up to the end of the module's memory. */
    uint64_t size = mem_size(drawing_for);
    if (addr >= size) { if (got) *got = 0; return -1; }
    size_t n = max > size - addr ? (size_t)(size - addr) : max;
    if (mem_get(drawing_for, addr, buf, n) != 0) return -1;
    if (got) *got = n;
    return 0;
}

void services_start(void) {
    extern struct fb screen_fb;
    canvas_start(&screen_fb, draw_read);
}

static void row(const struct service* s) {
    say("  "); say_bytes((const uint8_t*)s->name, s->name_len);
    for (size_t pad = s->name_len; pad < 28; pad++) put(' ');
    say(" "); say_number(s->calls);
    if (s->kind != REAL && s->answer != 0) { say("   (answers "); say_signed(s->answer); say(")"); }
    say("\n");
}

void services_report(void) {
    static const char* const title[] = {
        "REAL native functions, and how often each was called:",
        "STUBS for host functions (each call did nothing and answered 0, or the number shown):",
        "STUBS for functions of modules that this image does not carry (each call answered 0):",
    };
    for (int kind = 0; kind < 3; kind++) {
        size_t called = 0, silent = 0;
        say(title[kind]); say("\n");
        for (size_t i = 0; i < services_n; i++)
            if (services[i].kind == kind) { if (services[i].calls) { row(&services[i]); called++; } else silent++; }
        say("  ("); say_number(called); say(" called, "); say_number(silent); say(" asked for by a module's code and never called)\n");
        if (kind > 0 && silent) {
            say("  never called:");
            for (size_t i = 0; i < services_n; i++)
                if (services[i].kind == kind && !services[i].calls) { say(" "); say_bytes((const uint8_t*)services[i].name, services[i].name_len); }
            say("\n");
        }
    }
}
