/* The native functions that this image really has. Every other name that a module asks for, and that no carried module offers, is
 * a stub (load.c): it changes nothing, is counted, and answers what NEos answers when it can't do what was asked. services_report
 * prints the count of each.
 *
 * What is real here follows NEos's own services: the drawing calls go to its module draw.nb (canvas.c), and the others are
 * written after host/host_time.c, host/host_dispatch.c and the hs_* functions of shell/shell_host.c. Nothing here is proven. */
#include "glue.h"
#include "meter.h"
#include "canvas.h"
#include "input.h"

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

/* host_drawq_ops(i, to, max), host_drawq_blob(at, to, max), host_draw_records(from, bytes): the module that draws, and canvas.c. */
static int32_t drawq(const struct call* c, int op) {
    if (op == 2) {
        static int32_t records[65536 / 4];
        int32_t bytes = (int32_t)c->args[1];
        uint64_t size = mem_size(c->caller);
        if (bytes <= 0 || bytes > (int32_t)sizeof records || c->args[0] >= size) return 0;
        if ((uint64_t)bytes > size - c->args[0]) bytes = (int32_t)(size - c->args[0]);
        if (mem_get(c->caller, c->args[0], (uint8_t*)records, (size_t)bytes) == 0) canvas_records(records, bytes / (DS_REC * 4));
        return 0;
    }
    int32_t max = (int32_t)c->args[2];
    if (max <= 0) return 0;
    size_t n = max > 65536 ? 65536 : (size_t)max;
    const void* from;
    if (op == 0) {
        int k = max / 32;
        from = canvas_ops((int32_t)c->args[0], &k);
        n = (size_t)k * 32;
    } else from = canvas_blob(c->args[0], &n);
    return n && mem_put(c->caller, c->args[1], from, n) == 0 ? (int32_t)n : 0;
}

int canvas_module(int w, int h, int n) {
    static const char name[] = "draw_run";
    static int fails;
    long f = function_named(name_id((const uint8_t*)name, sizeof name - 1, 0));
    if (f < 0 || functions[f].f0 == 0) return -1;
    uint32_t args[3] = {(uint32_t)w, (uint32_t)h, (uint32_t)n};
    struct ran ran = run_function(AS_KERNEL, f, args, 3, NULL);
    if (ran.how != RAN_DONE && fails++ < 20) {
        say("draw: the draw module failed ("); say(ran_text(&ran)); say("): "); say_number((uint64_t)n); say(" calls not drawn\n");
    }
    return 0;
}

static int32_t time_ms(const struct call* c, int op) {
    (void)c; (void)op;
    return (int32_t)(milliseconds() & 0x7fffffff);
}

static int32_t time_us(const struct call* c, int op) {
    (void)c; (void)op;
    return (int32_t)microseconds();
}

/* host_mod_lines(name) and host_mod_line(name, n, to, max), as in NEos's shell/footsvc_core.h: a module's text line by line, which the
 * terminal's `read MOD` prints. The text is the one that was loaded. With -DMETER, `read meter` gives what meter.c measured. */
static const char* text_named(const struct call* c, size_t* len, int* measured) {
    char name[64];
    size_t n = mem_text(c->caller, c->args[0], name, sizeof name);
    *measured = 0;
#ifdef METER
    if (n == 5 && !memcmp(name, "meter", 5)) { *measured = 1; *len = 0; return ""; }
#endif
    long who = module_named(name, n);
    if (who < 0) return NULL;
    *len = mods[who].text_len;
    return (const char*)mods[who].text;
}

static int32_t mod_lines(const struct call* c, int op) {
    size_t len;
    int measured;
    const char* text = text_named(c, &len, &measured);
    if (!text) return -1;
#ifdef METER
    if (measured) return METER_ROWS;
#endif
    int32_t lines = 0;
    for (size_t i = 0; i < len; i++) if (text[i] == '\n') lines++;
    if (len && text[len - 1] != '\n') lines++;
    return lines;
}

static int32_t mod_line(const struct call* c, int op) {
    size_t len;
    int measured;
    const char* text = text_named(c, &len, &measured);
    int32_t n = (int32_t)c->args[1], max = (int32_t)c->args[3];
    if (!text || n < 0 || max < 1) return -1;
    const char* line = NULL;
    size_t line_len = 0;
#ifdef METER
    if (measured) {
        if (n >= METER_ROWS) return -1;
        line = meter_text(n);
        line_len = strlen(line);
    }
#endif
    if (!measured) {
        size_t at = 0;
        while (n > 0 && at < len) { if (text[at++] == '\n') n--; }
        if (n > 0 || at >= len) return -1;
        line = text + at;
        while (at + line_len < len && line[line_len] != '\n') line_len++;
    }
    char out[256];
    if (line_len > sizeof out - 1) line_len = sizeof out - 1;
    if (line_len > (size_t)max - 1) line_len = (size_t)max - 1;
    memcpy(out, line, line_len);
    out[line_len] = 0;
    if (mem_put(c->caller, c->args[2], (const uint8_t*)out, line_len + 1) != 0) return -1;
    return (int32_t)line_len;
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

/* host_cas10_set(module, key, number) and host_cas10_put(module, key, text): kept in memory, and saved in the module's file (save.c). */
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

/* host_data_write(module, block, from, len): the block's new content, kept in memory, and saved in the module's file (save.c). */
static int32_t data_write(const struct call* c, int op) {
    (void)op;
    char name[24];
    static uint8_t buffer[262144];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], name, sizeof name);
    int32_t len = (int32_t)c->args[3];
    if (!m || len < 0 || (size_t)len > sizeof buffer || mem_get(c->caller, c->args[2], buffer, (size_t)len) != 0) return -1;
    /* The same again is no change, and no write to the card. */
    if (block_size(m, name) == len) {
        long at = 0, got;
        while (at < len && (got = block_read(m, name, (size_t)at, piece, sizeof piece)) > 0 && memcmp(piece, buffer + at, (size_t)got) == 0) at += got;
        if (at >= len) return len;
    }
    /* One word, as NEos has it: with a blank in it, it would not be read back from the file. */
    for (const char* n = name; *n; n++) if ((uint8_t)*n <= ' ') return -1;
    return block_write(m, name, buffer, (size_t)len) == 0 ? len : -1;
}

static int32_t dirty(const struct call* c, int op) {
    (void)c; (void)op;
    return (int32_t)dirty_seq;
}

/* host_random(): 32 bits from the chip's generator (bcm2835-rng), mixed with the clock, as NEos's arch.c does it. */
#define RNG(at) (*(volatile uint32_t*)(uintptr_t)(0x3F104000u + (at)))
static int32_t random_bits(const struct call* c, int op) {
    (void)c; (void)op;
    static int is_on;
    if (!is_on) { RNG(0x10) |= 1; RNG(4) = 0x40000; RNG(0) |= 1; is_on = 1; }
    uint32_t v = microseconds();
    for (uint32_t start = v; microseconds() - start < 50000; ) if (RNG(4) >> 24) { v ^= RNG(8); break; }
    return (int32_t)(v ^ microseconds() << 7);
}

/* host_mod_trust(module): every module here is the system's already, which NEos says with 1. -2: no such module. */
static int32_t mod_trust(const struct call* c, int op) {
    (void)op;
    return module_at(c, c->args[0]) ? 1 : -2;
}

/* host_mem_copy(to, from, n): within the caller's memory; the areas may overlap. n, or -1 if either is outside. */
static int32_t mem_copy(const struct call* c, int op) {
    (void)op;
    uint32_t to = c->args[0], from = c->args[1], n = c->args[2];
    uint64_t size = mem_size(c->caller);
    if ((int32_t)n < 0 || (uint64_t)to + n > size || (uint64_t)from + n > size) return -1;
    for (uint32_t done = 0; done < n; ) {
        uint8_t part[1024];
        uint32_t k = n - done < sizeof part ? n - done : (uint32_t)sizeof part, at = to > from ? n - done - k : done;
        if (mem_get(c->caller, from + at, part, k) != 0 || mem_put(c->caller, to + at, part, k) != 0) return -1;
        done += k;
    }
    return (int32_t)n;
}

/* host_mod_domain_of(module): -1 if there is no such module. Every module here is the system's, and NEos says that with -2 (since
 * 2026-12: the system's own number is never handed out). Its desktop asks the person about any module that answers otherwise. */
static int32_t domain_of(const struct call* c, int op) {
    (void)op;
    return module_at(c, c->args[0]) ? -2 : -1;
}

/* host_mem_of(name, what), as in NEos since 2027-01-01: a module's memory. 0: KB held now. 1: the most KB it held, which is the same
 * here, because a module gives nothing back before it goes. 2: KB its addresses reach. 3: how often it asked for more and got none.
 * -1: no such module. Name "": the memory of all modules together, in KB: 0 held, 1 the most that was, 2 how much there is.
 * NOT AS IN NEos: a mem_grow that is refused in an interpreted function is not counted in 3. */
uint32_t mem_refused[MODS];
extern uint64_t pages[];
extern core_option_Option_of_usize maps[];
extern memory_Frame frames[];
static int32_t mem_of(const struct call* c, int op) {
    (void)op;
    static size_t most;
    char name[64];
    uint32_t what = c->args[1];
    if (mem_text(c->caller, c->args[0], name, sizeof name) == 0) {
        size_t held = 0;
        for (size_t f = 0; f < FRAMES; f++) held += frames[f].tag != 0;
        if (held > most) most = held;
        return what == 0 ? (int32_t)(held * 4) : what == 1 ? (int32_t)(most * 4) : what == 2 ? FRAMES * 4 : -1;
    }
    const struct module* m = module_at(c, c->args[0]);
    if (!m) return -1;
    size_t who = (size_t)(m - mods), held = 0;
    if (what == 2) return (int32_t)(pages[who] * 64);
    if (what != 0 && what != 1) return (int32_t)mem_refused[who];
    for (size_t g = 0; g < pages[who] * 16; g++) held += maps[progs[who].f8 + g].tag != 0;
    return (int32_t)(held * 4);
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
    char texts[16][256];
    struct give gives[16] = {{0}};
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
    for (int32_t i = 0; i < n; i++)
        if (c->args[3] >> i & 1) {
            gives[i].len = mem_text(c->caller, args[i], texts[i], 256) + 1;
            gives[i].from = texts[i];
        }
    struct ran ran = run_function(AS_CALLER, f, args, (size_t)n, gives);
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

/* host_post(name, args, n): a call whose answer isn't needed. NEos leaves it to the core that has the module, and on the caller's own
 * core, the only one here, it makes the call at once. 0, or -1 if it failed. */
static int32_t post(const struct call* c, int op) {
    uint32_t args[4] = {c->args[0], c->args[1], c->args[2], 0};
    struct call inner = {c->level, c->caller, args, 4};
    call_by_name(&inner, op);
    return call_ok ? 0 : -1;
}

/* host_cas10_default(module, key, value): NEos's register module hands each module the shared defaults with this. */
static int32_t cas10_default(const struct call* c, int op) {
    (void)op;
    char key[24], value[128];
    const struct module* m = module_at(c, c->args[0]);
    mem_text(c->caller, c->args[1], key, sizeof key);
    mem_text(c->caller, c->args[2], value, 105);
    if (strcmp(key, "changed") == 0) return 0;
    shared_default(key, value);
    if (m && key[0]) footer_default(m, key, value);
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

/* host_kmod_count(), host_kmod_name(index, to, max), host_kmod_index(name): the modules that are loaded, without the slots of those
 * that were taken out. Module 0, the native one, is listed too, as NEos lists its host modules. */
static int32_t kmod(const struct call* c, int op) {
    int32_t count = 0, want = op == 1 ? (int32_t)c->args[0] : -1;
    const struct module* named = op == 2 ? module_at(c, c->args[0]) : NULL;
    if (op == 1 && want < 0) return -1;
    if (op == 2 && !named) return -1;
    for (size_t m = 0; m < mods_n; m++) {
        if (m > 0 && !is_loaded(m)) continue;
        if (op == 2 && named == &mods[m]) return count;
        if (op == 1 && count == want) return give_bytes(c, c->args[1], (int32_t)c->args[2], mods[m].name, mods[m].name_len);
        count++;
    }
    return op == 0 ? count : -1;
}

/* host_kfn_count(module), host_kfn_name(module, index, to, max), host_kfn_params(module, index): a module's functions that can be
 * called by name. The last gives how many numbers one takes, and 256 more if it returns one. */
static int32_t kfn(const struct call* c, int op) {
    extern uint64_t offers_n;
    const struct module* m = module_at(c, c->args[0]);
    if (!m) return -1;
    size_t who = (size_t)(m - mods);
    int32_t count = 0, want = op == 0 ? -1 : (int32_t)c->args[1];
    for (size_t f = 0; f < offers_n; f++) {
        if (functions[f].f0 != who || functions[f].f1 == 0) continue;
        if (count++ == want) {
            if (op == 2) return (int32_t)(shapes[f].f0 + (shapes[f].f1 ? 256 : 0));
            size_t len;
            const char* name = name_text(functions[f].f1, &len);
            return give_bytes(c, c->args[2], (int32_t)c->args[3], name, len);
        }
    }
    return op == 0 ? count : -1;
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

/* The card, to look at (card.c; NEos's shell/cardsvc_core.h). Its functions that write, eject or mount are still stubs. */
static size_t say_in(char* to, size_t at, size_t max, const char* s, size_t n) {
    while (n-- && at + 1 < max) to[at++] = *s++;
    to[at] = 0;
    return at;
}

/* host_card_list(dir, i, to, max): "d NAME" or "f NAME SIZE". Its length, or -1 past the end. */
static int32_t card_list(const struct call* c, int op) {
    (void)op;
    char dir[CARD_PATH], line[48], digits[11];
    const char* name;
    uint32_t size;
    int is_dir;
    mem_text(c->caller, c->args[0], dir, sizeof dir);
    if ((int32_t)c->args[1] < 0 || !card_entry(dir, c->args[1], &name, &size, &is_dir)) return -1;
    size_t n = say_in(line, 0, sizeof line, is_dir ? "d " : "f ", 2);
    n = say_in(line, n, sizeof line, name, strlen(name));
    if (!is_dir) {
        size_t k = sizeof digits;
        do { digits[--k] = (char)('0' + size % 10); size /= 10; } while (size);
        n = say_in(line, n, sizeof line, " ", 1);
        n = say_in(line, n, sizeof line, digits + k, sizeof digits - k);
    }
    return give_text(c, c->args[2], (int32_t)c->args[3], line, n);
}

static uint8_t from_card[4096] __attribute__((aligned(16)));

/* host_card_read(dir, name, offset, to, max): how many bytes, at most 4096, or -1. */
static int32_t card_read_at(const struct call* c, int op) {
    (void)op;
    char dir[CARD_PATH], name[16];
    mem_text(c->caller, c->args[0], dir, sizeof dir);
    mem_text(c->caller, c->args[1], name, sizeof name);
    if ((int32_t)c->args[2] < 0 || (int32_t)c->args[4] <= 0) return -1;
    long got = card_read(dir, name, c->args[2], from_card, c->args[4] > sizeof from_card ? sizeof from_card : c->args[4]);
    if (got > 0 && mem_put(c->caller, c->args[3], from_card, (size_t)got) != 0) return -1;
    return (int32_t)got;
}

/* host_block_read(volume, sector, count, to, max): 0, or -1. What storage.nb reads the card with. */
static int32_t block_read_at(const struct call* c, int op) {
    (void)op;
    uint32_t n = c->args[2];
    if (c->args[0] != 0 || n < 1 || n > 8 || (int32_t)c->args[4] < (int32_t)(n * 512) || !card_sectors(c->args[1], n, from_card)) return -1;
    return mem_put(c->caller, c->args[3], from_card, n * 512) == 0 ? 0 : -1;
}

/* host_block_write(volume, sector, count, from, len): 0, or -1. What storage.nb writes the card with. */
static int32_t block_write_at(const struct call* c, int op) {
    (void)op;
    uint32_t n = c->args[2];
    if (c->args[0] != 0 || n < 1 || n > 8 || (int32_t)c->args[4] < (int32_t)(n * 512) || mem_get(c->caller, c->args[3], from_card, n * 512) != 0) return -1;
    return card_put_sectors(c->args[1], n, from_card) ? 0 : -1;
}

/* host_card_append(dir, name, from, n): n, or -1. host_card_delete(dir, name): 0, or -1. NEos's rules (its card_name_ok): a folder of
 * the top, never UPDATE, and never the file that a loaded module came from. */
static int32_t card_write(const struct call* c, int op) {
    char dir[16], name[16];
    mem_text(c->caller, c->args[0], dir, sizeof dir);
    mem_text(c->caller, c->args[1], name, sizeof name);
    if (!card_stat(0) || !name[0] || strcmp(dir, "UPDATE") == 0) return -1;
    for (const char* p = name; *p; p++) if (*p == '/') return -1;
    for (const char* p = dir; *p; p++) if (*p == '/' || *p == ':') return -1;
    for (size_t i = 1; i < mods_n && strcmp(dir, CARD_DIR) == 0; i++) {
        const char *a = mods[i].file, *b = name;
        while (*a && *b && (*b >= 'a' && *b <= 'z' ? *b - 32 : *b) == *a) { a++; b++; }
        if (mods[i].name && mods[i].file[0] && !*a && !*b) return -1;
    }
    if (op == 1) return card_delete(dir, name) ? 0 : -1;
    int32_t n = (int32_t)c->args[3];
    if (n < 0 || (size_t)n > sizeof piece || mem_get(c->caller, c->args[2], piece, (size_t)n) != 0) return -1;
    return card_append(dir, name, piece, (size_t)n) ? n : -1;
}

/* host_unsaved(i, to, max): the i-th module whose changes the card did not take, and why. i = -1: how many wait for it.
 * host_save_again(): tries them again. How many still wait. */
static int32_t unsaved(const struct call* c, int op) {
    if (op == 1) { save_changed(MODS); saves_retry(); return saves_waiting(); }
    int32_t at = (int32_t)c->args[0];
    if (at == -1) return saves_waiting();
    for (size_t i = 1; i < mods_n && at >= 0; i++) {
        if (!mods[i].name || !mods[i].unsaved || at--) continue;
        char line[192];
        size_t n = say_in(line, 0, sizeof line, mods[i].name, mods[i].name_len);
        n = say_in(line, n, sizeof line, ": ", 2);
        n = say_in(line, n, sizeof line, mods[i].unsaved, strlen(mods[i].unsaved));
        return give_text(c, c->args[1], (int32_t)c->args[2], line, n);
    }
    return -1;
}

/* host_card_volume(i, to, max): the name of volume i. host_card_stat(what). */
static int32_t card_volume(const struct call* c, int op) {
    if (op == 1) return card_stat(c->args[0]);
    return c->args[0] == 0 && card_stat(0) ? give_text(c, c->args[1], (int32_t)c->args[2], "card", 4) : -1;
}

/* host_load_failed(i, to, max): the i-th file that did not become a module, and why. i = -1: how many. */
static int32_t load_failed(const struct call* c, int op) {
    (void)op;
    uint32_t i = c->args[0];
    if (i == 0xFFFFFFFFu) return (int32_t)refused_n;
    if (i >= refused_n) return -1;
    const struct refused* r = &refused[i];
    char line[200];
    size_t n = 0;
    if (r->name && r->name_len) {
        n = say_in(line, n, sizeof line, r->name, r->name_len);
        n = say_in(line, n, sizeof line, " (", 2);
    }
    n = say_in(line, n, sizeof line, r->path, strlen(r->path));
    n = say_in(line, n, sizeof line, r->name && r->name_len ? "): " : ": ", r->name && r->name_len ? 3 : 2);
    n = say_in(line, n, sizeof line, r->why, strlen(r->why));
    return give_text(c, c->args[1], (int32_t)c->args[2], line, n);
}

static const struct { const char* name; service_fn fn; int op; } real[] = {
    {"host_time_ms", time_ms, 0}, {"host_time_us", time_us, 0},
    {"host_mod_lines", mod_lines, 0}, {"host_mod_line", mod_line, 0},
    {"host_print", print, 0}, {"host_printnum", print, 0}, {"host_print_str", print_str, 0},
    {"host_cas10_str", cas10_str, 0}, {"host_cas10_num", cas10_num, 0}, {"host_cas10_get", cas10_get, 0},
    {"host_cas10_set", cas10_set, 0}, {"host_cas10_put", cas10_set, 1}, {"host_cas9_get", cas9_get, 0},
    {"host_data_read", data_read, 0}, {"host_data_size", data_read, 1}, {"host_data_read_at", data_read, 2},
    {"host_data_write", data_write, 0}, {"host_dirty_seq", dirty, 0},
    {"host_cas10_default", cas10_default, 0}, {"host_cas10_has", cas10_list, 0}, {"host_cas10_count", cas10_list, 1},
    {"host_cas10_key", cas10_list, 2}, {"host_cas10_val", cas10_list, 3},
    {"host_kmod_count", kmod, 0}, {"host_kmod_name", kmod, 1}, {"host_kfn_count", kfn, 0}, {"host_kfn_name", kfn, 1},
    {"host_kmod_index", kmod, 2}, {"host_kfn_params", kfn, 2}, {"host_mod_trust", mod_trust, 0}, {"host_mem_copy", mem_copy, 0},
    {"host_random", random_bits, 0},
    {"host_drawq_ops", drawq, 0}, {"host_drawq_blob", drawq, 1}, {"host_draw_records", drawq, 2},
    {"host_card_list", card_list, 0}, {"host_card_read", card_read_at, 0}, {"host_block_read", block_read_at, 0},
    {"host_block_write", block_write_at, 0}, {"host_card_append", card_write, 0}, {"host_card_delete", card_write, 1},
    {"host_unsaved", unsaved, 0}, {"host_save_again", unsaved, 1},
    {"host_card_volume", card_volume, 0}, {"host_card_stat", card_volume, 1}, {"host_load_failed", load_failed, 0},
    {"host_screen_stat", screen_stat, 0},
    {"host_mod_domain_of", domain_of, 0}, {"host_mem_of", mem_of, 0}, {"host_providers", providers, 0}, {"host_call_ok", was_ok, 0},
    {"host_call", call_by_name, 0}, {"host_post", post, 0},
};

/* What a stub answers, where 0 would say that something was done or found: the number that NEos gives when it can't do it or has
 * nothing to give. The host functions that are not here answer 0, and with NEos that means nothing came, nothing is there, or
 * nothing is said: host_card_status, host_serial_read, host_serial_raw, host_hw_watchdog (the
 * seconds that are set). In NEos a function that no module offers stops its
 * caller. Here it answers. */
static const struct { const char* name; int32_t answer; } absent[] = {
    {"host_kstat", -1},              /* 0 would be "core 0" and "no calls" for every index: sysinfo counts cores until -1 */
    {"host_kstat_row", -1}, {"host_kstat_fn", -1}, {"host_edge", -1}, {"host_caller", -1},
    {"host_card_eject", -1}, {"host_card_mount", -1}, {"host_card_mounted", -1}, {"host_card_test", -1},
    {"host_load_genesis", -1},
    {"host_mod_text", -1}, {"host_mod_domain", -11}, {"host_fn_share", -11},
    {"host_on_change", -1}, {"host_clamp_set", -2}, {"host_clamp_allow", -2}, {"host_power", -1},
    {"host_log_text", -1}, {"host_restart_note", -1}, {"host_mem_stat", -1}, {"host_battery", -1}, {"host_usb_device", -1},
    {"host_serial_write", -1}, {"host_pbkdf2", -1},
    /* functions of modules that are not carried */
    {"net_listen", -1}, {"net_accept", -1}, {"net_write", -1}, {"exprcalc_calc_error", 1},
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
    service_fn source = source_service(name, len, op);
    if (source) return source;
    *op = 0;
    return input_service(name, len);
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
        "STUBS for functions of modules that this image does not carry (each call answered 0, or the number shown):",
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
