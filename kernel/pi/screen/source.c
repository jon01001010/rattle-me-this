/* A program's text is compiled, loaded, replaced and taken out while the system runs: NEos's host_load_source, host_run_source,
 * host_replace_source, host_load_last and host_mod_unload, after shell/shell_host.c. The IDE's RUN, SAVE and STOP are these.
 *
 * NB text goes on as it is. Anything else is Opcode, which the module that has oc_compile turns into NB text. The module that NEos
 * calls the loader (checker.nb) then parses and checks the text, and its words say what is wrong with it. The bytes that are loaded
 * are made by the proven crate `parse`, and load::load_new puts them into the running tables.
 *
 * What is loaded is the system's, as in NEos: only the person reaches the forge. Nothing is written to a card: a module that was
 * saved is there until the image stops. This file is not proven. */
#include "glue.h"

/* ── Texts ──────────────────────────────────────────────────────────── */

static const char* find_in(const char* text, const char* what) {
    size_t n = strlen(what);
    for (; *text; text++) if (*text == *what && memcmp(text, what, n) == 0) return text;
    return NULL;
}
static int starts(const char* text, const char* what) {
    while (*what) if (*text++ != *what++) return 0;
    return 1;
}
static size_t line_length(const char* p) { size_t n = 0; while (p[n] && p[n] != '\n') n++; return n; }

/* A text that is put together piece by piece. `full`: something did not fit, and was left out whole. */
struct made { char* to; size_t n, max; int full; };
static void add_bytes(struct made* m, const char* text, size_t len) {
    if (len + 1 > m->max - m->n) { m->full = 1; return; }
    memcpy(m->to + m->n, text, len);
    m->n += len;
    m->to[m->n] = 0;
}
static void add(struct made* m, const char* text) { add_bytes(m, text, strlen(text)); }
static void add_number(struct made* m, int64_t v) {
    char d[24];
    size_t n = sizeof d;
    uint64_t u = v < 0 ? (uint64_t)-v : (uint64_t)v;
    do d[--n] = (char)('0' + u % 10); while (u /= 10);
    if (v < 0) d[--n] = '-';
    add_bytes(m, d + n, sizeof d - n);
}
/* Puts a text in front of what is at `at`. 0: no room, and nothing changed. */
static int insert(struct made* m, size_t at, const char* text) {
    size_t len = strlen(text);
    if (len + 1 > m->max - m->n) return 0;
    for (size_t i = m->n + 1; i-- > at; ) m->to[i + len] = m->to[i];
    memcpy(m->to + at, text, len);
    m->n += len;
    return 1;
}

/* ── About the last load, for host_load_last ────────────────────────── */

static char last_name[64], last_msg[256];
static const char* last_nb = "";

static struct made msg(void) { last_msg[0] = 0; return (struct made){last_msg, 0, sizeof last_msg, 0}; }
/* NEos's load_err, for a message that is put together. */
static void say_error(void) {
    size_t l = strlen(last_msg);
    while (l && last_msg[l - 1] == '\n') last_msg[--l] = 0;
    say("shell: compile error: "); say(last_msg); say("\n");
}
static void error(const char* a, const char* b, const char* c) {
    struct made m = msg();
    if (a) add(&m, a);
    if (b) add(&m, b);
    if (c) add(&m, c);
    say_error();
}

/* ── The memory for the texts of modules that were loaded this way ──── */

#define PAGE 65536u
#define TEXT_PAGES 256u           /* 16 MB */
static uint8_t text_pool[TEXT_PAGES * PAGE];
static uint16_t text_run[TEXT_PAGES];       /* at its first page: how many pages the text has; 0: nobody's; 65535: inside a text */

static uint8_t* text_room(size_t bytes) {
    size_t need = (bytes + PAGE - 1) / PAGE, run = 0;
    for (size_t p = 0; p < TEXT_PAGES; p++) {
        run = text_run[p] ? 0 : run + 1;
        if (run < need) continue;
        size_t first = p + 1 - need;
        for (size_t i = first; i <= p; i++) text_run[i] = 65535;
        text_run[first] = (uint16_t)need;
        return text_pool + first * PAGE;
    }
    return NULL;
}

void source_forget(const uint8_t* text) {
    if (text < text_pool || text >= text_pool + sizeof text_pool) return;
    size_t first = (size_t)(text - text_pool) / PAGE, n = text_run[first];
    for (size_t i = 0; i < n; i++) text_run[first + i] = 0;
}

/* ── Calls into modules ─────────────────────────────────────────────── */

static long function_of(const char* fn, uint32_t params) {
    long f = function_named(name_id((const uint8_t*)fn, strlen(fn), 0));
    return f >= 0 && functions[f].f0 != 0 && shapes[f].f0 == params ? f : -1;
}

/* 0, or -1 if nobody has it or it did not finish. */
static int ask(const char* fn, const uint32_t* args, size_t n, int32_t* answer, struct ran* ran) {
    long f = function_of(fn, (uint32_t)n);
    *ran = (struct ran){RAN_STOPPED, 0, 0, 0};
    if (f < 0) return -1;
    *ran = run_unlimited(f, args, n, NULL);
    if (answer) *answer = (int32_t)ran->value;
    return ran->how == RAN_DONE ? 0 : -1;
}

/* Tells the module that has module_changed(module, bytes, was), as NEos does: rollback.nb. Never one that is running. */
static void module_tell(const char* name, size_t len, int was) {
    static int busy;
    long f = function_of("module_changed", 3);
    if (busy || f < 0) return;
    busy = 1;
    struct give gives[3] = {{name, NULL, strlen(name) + 1}, {0}, {0}};
    uint32_t args[3] = {0, (uint32_t)len, (uint32_t)was};
    struct ran ran = run_function(AS_KERNEL, f, args, 3, gives);
    if (ran.how != RAN_DONE) { say("source: module_changed did not finish: "); say(ran_text(&ran)); say("\n"); }
    busy = 0;
}

/* ── Opcode ─────────────────────────────────────────────────────────── */

static char nb_text[131072], raw[65536];

static int32_t opcode_call(const char* fn, const uint32_t* args, size_t n, int* failed) {
    int32_t answer = 0;
    struct ran ran;
    if (ask(fn, args, n, &answer, &ran) != 0) {
        error(fn, " failed: ", ran_text(&ran));
        *failed = 1;
    }
    return answer;
}

static long provider_of(const char* fn, uint32_t params) {
    long f = function_of(fn, params);
    return f < 0 ? -1 : (long)functions[f].f0;
}

/* Copies the source into the compiler's memory, calls it, and copies the NB text back. Its length, or a negative number. */
static int opcode_module_compile(const char* src, size_t len) {
    if (provider_of("oc_compile", 2) < 0) { error("this is not NB text, and no module provides oc_compile to compile Opcode", NULL, NULL); return -1; }
    int failed = 0;
    uint32_t in_addr = (uint32_t)opcode_call("oc_input", NULL, 0, &failed);
    int32_t in_max = opcode_call("oc_inmax", NULL, 0, &failed);
    if (failed) return -1;
    if (in_max < 0 || len > (size_t)in_max) {
        struct made m = msg();
        add(&m, "source too long ("); add_number(&m, (int64_t)len); add(&m, " bytes, the compiler takes "); add_number(&m, in_max); add(&m, ")");
        say_error();
        return -1;
    }
    long oc = provider_of("oc_input", 0);
    if (oc < 0 || mem_put((size_t)oc, in_addr, (const uint8_t*)src, len) != 0) { error("cannot hand the source to the compiler", NULL, NULL); return -1; }
    uint32_t args[2] = {in_addr, (uint32_t)len};
    int32_t n = opcode_call("oc_compile", args, 2, &failed);
    if (failed) return -1;
    if (n < 0) {
        char err[160] = "?";
        uint32_t at = (uint32_t)opcode_call("oc_errmsg", NULL, 0, &failed);
        oc = provider_of("oc_errmsg", 0);
        if (!failed && oc >= 0) mem_text((size_t)oc, at, err, sizeof err);
        error(err[0] ? err : "?", NULL, NULL);
        return -2;
    }
    uint32_t out = (uint32_t)opcode_call("oc_output", NULL, 0, &failed);
    oc = provider_of("oc_output", 0);
    if (failed || oc < 0 || (size_t)n >= sizeof raw || mem_get((size_t)oc, out, (uint8_t*)raw, (size_t)n) != 0) {
        error("cannot read the NB text back from the compiler", NULL, NULL);
        return -1;
    }
    raw[n] = 0;
    return n;
}

static size_t word_length(const char* p) { size_t l = 0; while (p[l] && p[l] != ' ' && p[l] != '\n' && p[l] != '\r') l++; return l; }

/* Puts the module's name in front of the program's own functions (tick -> sketch_tick), where they are defined and where they are
 * called, so two programs never offer the same name. -1: it does not fit. */
static int prefix_functions(const char* in, const char* name, struct made* out) {
    static struct { const char* at; size_t len; } fns[64];
    int nf = 0;
    for (const char* p = in; (p = find_in(p, "export func ")) != NULL; ) {
        p += 12;
        size_t l = word_length(p);
        if (nf < 64 && l < 64) { fns[nf].at = p; fns[nf++].len = l; }
    }
    for (const char* p = in; *p; ) {
        size_t ll = line_length(p);
        if (p[ll]) ll++;
        const char* at = NULL;
        if (starts(p, "// name:")) { p += ll; continue; }          /* the compiler's own: the module's name is the first line */
        if (starts(p, "export func ")) at = p + 12;
        else {
            const char* q = p;
            while (*q == ' ' || *q == '\t') q++;
            if (starts(q, "call ")) {
                size_t l = word_length(q + 5);
                for (int i = 0; i < nf; i++) if (fns[i].len == l && memcmp(fns[i].at, q + 5, l) == 0) { at = q + 5; break; }
            }
        }
        if (at) { add_bytes(out, p, (size_t)(at - p)); add(out, name); add(out, "_"); add_bytes(out, at, ll - (size_t)(at - p)); }
        else add_bytes(out, p, ll);
        if (out->full) return -1;
        p += ll;
    }
    return 0;
}

/* NB text has a Cas9 header, an export, or a line that is only `end`. Opcode has none of these. */
static int source_is_nb(const char* src) {
    if (find_in(src, "// cas9:") || find_in(src, "export func")) return 1;
    for (const char* p = src; (p = find_in(p, "end")) != NULL; p += 3) {
        const char *b = p, *e = p + 3;
        while (b > src && (b[-1] == ' ' || b[-1] == '\t')) b--;
        while (*e == ' ' || *e == '\t' || *e == '\r') e++;
        if ((b == src || b[-1] == '\n') && (*e == '\n' || *e == 0)) return 1;
    }
    return 0;
}

/* The defaults that the register module hands to every module (host_cas10_default), in the order they were first given. */
static struct { char key[24], value[106]; } shared[96];
static size_t shared_n;
void shared_default(const char* key, const char* value) {
    size_t s = 0;
    if (!key[0] || strlen(key) >= sizeof shared[0].key || strlen(value) >= sizeof shared[0].value) return;
    while (s < shared_n && strcmp(shared[s].key, key) != 0) s++;
    if (s == sizeof shared / sizeof shared[0]) return;
    if (s == shared_n) { memcpy(shared[s].key, key, strlen(key) + 1); shared_n++; }
    memcpy(shared[s].value, value, strlen(value) + 1);
}

/* The settings that a program gives in `// key: value` lines at its top. */
static struct { char key[24], value[106]; int is_used; } lines[32];
static size_t lines_n;
static const char* line_of(const char* key) {
    for (size_t i = 0; i < lines_n; i++) if (strcmp(lines[i].key, key) == 0) { lines[i].is_used = 1; return lines[i].value; }
    return NULL;
}
static int one_of(const char* word, const char* const* list) {
    for (; *list; list++) if (strcmp(word, *list) == 0) return 1;
    return 0;
}

static void footer_line(struct made* nb, const char* key, const char* value) { add(nb, "// "); add(nb, key); add(nb, ": "); add(nb, value); add(nb, "\n"); }

/* Opcode becomes a module's whole NB text in nb_text: a header with its name, the compiler's text, and a footer. */
static int opcode_text(const char* src, size_t len, const char* name, int is_temp) {
    static const char* const skip[] = {"name", "init", "memory", "public", "host", "tick", "key", "click", "button", "decoder", "format", "cas9", "cas10",
                                       "unload", "data", NULL};
    static const char* const for_head[] = {"category", "description", "version", NULL};
    struct made nb = {nb_text, 0, sizeof nb_text, 0};
    char head_text[512] = "";
    struct made head = {head_text, 0, sizeof head_text, 0};
    lines_n = 0;
    int has_category = 0, has_description = 0;
    for (const char* p = src; p[0] == '/' && p[1] == '/'; ) {
        size_t ll = line_length(p), kl = 0;
        const char* k = p + 2;
        while (*k == ' ') k++;
        while ((k[kl] >= 'a' && k[kl] <= 'z') || k[kl] == '_' || (k[kl] >= '0' && k[kl] <= '9')) kl++;
        if (kl && kl < sizeof lines[0].key && k[kl] == ':' && k + kl < p + ll) {
            char key[24];
            memcpy(key, k, kl); key[kl] = 0;
            if (strcmp(key, "category") == 0) has_category = 1;
            if (strcmp(key, "description") == 0) has_description = 1;
            if (one_of(key, for_head)) {
                if (head.n + ll + 2 < sizeof head_text) { add_bytes(&head, p, ll < 199 ? ll : 199); add(&head, "\n"); }
            } else if (!one_of(key, skip)) {
                const char* v = k + kl + 1;
                while (*v == ' ') v++;
                size_t vl = p + ll > v ? (size_t)(p + ll - v) : 0, j = 0;
                while (vl > 0 && (v[vl - 1] == ' ' || v[vl - 1] == '\r')) vl--;
                while (j < lines_n && strcmp(lines[j].key, key) != 0) j++;
                if (vl < sizeof lines[0].value && j < 32) {
                    if (j == lines_n) lines_n++;
                    memcpy(lines[j].key, key, kl + 1);
                    memcpy(lines[j].value, v, vl); lines[j].value[vl] = 0;
                    lines[j].is_used = 0;
                }
            }
        }
        if (!p[ll]) break;
        p += ll + 1;
    }
    add(&nb, "// name: "); add(&nb, name); add(&nb, "\n// init: "); add(&nb, name); add(&nb, "__globals_init\n");
    add(&nb, head_text);
    if (!has_category) add(&nb, "// category: app\n");
    if (!has_description) add(&nb, "// description: made in the forge (Opcode)\n");
    if (opcode_module_compile(src, len) < 0) return -2;
    if (prefix_functions(raw, name, &nb) < 0) { error(name, ": the NB text is too long", NULL); return -2; }

    /* The program's own init runs once: at the start of the first tick if it has one (the desktop has said the window's size by
     * then), else after the globals. */
    char line[200];
    struct made l = {line, 0, sizeof line, 0};
    add(&l, "export func "); add(&l, name); add(&l, "_init\n");
    if (find_in(nb_text, line)) {
        char* g;
        l.n = 0; add(&l, "export func "); add(&l, name); add(&l, "_tick\n");
        if ((g = (char*)find_in(nb_text, line)) != NULL) {
            char* e = g + strlen(line);
            while (starts(e, "  param ") || starts(e, "  local ") || starts(e, "param ") || starts(e, "local ")) {
                size_t ll = line_length(e);
                if (!e[ll]) break;
                e += ll + 1;
            }
            char call[400], global[100];
            struct made c = {call, 0, sizeof call, 0}, gl = {global, 0, sizeof global, 0};
            add(&c, "  global_get "); add(&c, name); add(&c, "__ran\n  eqz\n  if\n  push 1\n  global_set "); add(&c, name);
            add(&c, "__ran\n  call "); add(&c, name); add(&c, "_init\n  end\n");
            add(&gl, "global "); add(&gl, name); add(&gl, "__ran 0\n");
            if (c.n + gl.n + 1 < nb.max - nb.n && insert(&nb, (size_t)(e - nb_text), call))
                insert(&nb, (size_t)(find_in(nb_text, "export func ") - nb_text), global);      /* in front of the first function */
        } else {
            l.n = 0; add(&l, "export func "); add(&l, name); add(&l, "__globals_init");
            const char* f = find_in(nb_text, line);
            const char* e = f ? find_in(f, "\nend") : NULL;
            l.n = 0; add(&l, "\n  call "); add(&l, name); add(&l, "_init");
            if (e) insert(&nb, (size_t)(e - nb_text), line);
        }
    }

    /* The footer: all shared parameters in their order, each the program's value, else the forge's, else the default. Then the
     * program's own. The forge's: painted about 30 times a second, and as large as Opcode's canvas. */
    static const char* const forge[][2] = {{"interval", "33"}, {"w", "480"}, {"h", "360"}};
    add(&nb, "\n// cas10: 1\n");
    if (shared_n == 0) for (int f = 0; f < 3; f++) if (!line_of(forge[f][0])) footer_line(&nb, forge[f][0], forge[f][1]);
    for (size_t i = 0; i < lines_n; i++) lines[i].is_used = 0;
    for (size_t s = 0; s < shared_n; s++) {
        const char* v = line_of(shared[s].key);
        for (int f = 0; !v && f < 3; f++) if (strcmp(forge[f][0], shared[s].key) == 0) v = forge[f][1];
        footer_line(&nb, shared[s].key, v ? v : shared[s].value);
    }
    for (size_t i = 0; i < lines_n; i++) if (!lines[i].is_used) footer_line(&nb, lines[i].key, lines[i].value);
    if (is_temp) add(&nb, "// temp: 1\n");          /* the desktop unloads it when its window closes */
    if (nb.full) { error(name, ": the NB text is too long", NULL); return -2; }
    return 0;
}

/* ── NB text to NBW1 bytes ──────────────────────────────────────────── */

#define SOURCE_MOST (1u << 20)
#define OUT_MOST (SOURCE_MOST * 8 + 1024)
static uint8_t out_bytes[OUT_MOST];
#define TOKS 16384              /* the most words of a line: one with more is refused */
static parse_Span toks[TOKS];
static parse_Const consts[SOURCE_MOST / 4 + 2];
static parse_Global p_globals[SOURCE_MOST / 8 + 1];
static parse_Extern p_externs[SOURCE_MOST / 10 + 1];
static parse_Func p_funcs[SOURCE_MOST / 7 + 1];
static parse_Var p_vars[SOURCE_MOST / 8 + 1];
static parse_Data p_strings[SOURCE_MOST / 10 + 1];
static parse_Site p_sites[SOURCE_MOST / 7 + 1];

/* The words are those of NEos's parser and bytecode maker, as far as the crate's answer says as much. */
static const char* const parse_words[] = {
    "param or local outside function", "param or local without name", "missing operand", "pushf missing or bad operand", "function declaration missing name",
    "string needs a name and a quoted value", "unterminated string", "a constant is defined twice", "string area full", "const needs name and value",
    "global needs name", "struct needs name", "field outside struct", "field needs name", "unexpected token at top level or outside function",
    "unknown opcode", "unknown global", "unknown name", "unknown constant", "too many constants", "too many globals", "too many extern lines",
    "too many functions", "too many params and locals", "too many strings", "too many calls in a function", "no room for the built module",
    "it can't be built", "",
    "more words on one line than there is room for",
};
enum { FUNC_TWICE = sizeof parse_words / sizeof parse_words[0] - 2 };

/* What the loader module says of a text: NEos's loader_build. 0: it is good. 1: it is refused, and the serial line says why.
 * -1: it can't be asked, or could not answer. */
static uint8_t loader_text[2048];
static int loader_check(const char* name, const char* text, size_t len, int32_t* made, uint32_t* made_at, size_t* loader) {
    static char known[SERVICES * 40];
    static int busy;
    struct made k = {known, 0, sizeof known, 0};
    struct ran ran;
    int32_t r = 0, st = 0;
    size_t nl = strlen(name);
    long module = provider_of("checker_load", 4);
    if (busy || module < 0) return -1;
    busy = 1;
    int answer = -1;
    if (ask("checker_knows", NULL, 0, &r, &ran) != 0) goto done;
    if (r <= 0)                           /* the native functions that a module can call without an extern line */
        for (size_t i = 0; i < services_n; i++) {
            const struct service* s = &services[i];
            if (s->kind != REAL || !s->name) continue;
            add_bytes(&k, s->name, s->name_len); add(&k, " "); add_number(&k, s->params); add(&k, " "); add_number(&k, s->returns); add(&k, "\n");
        }
    uint32_t room = (uint32_t)(len + nl + k.n + 2);
    if (ask("checker_room", &room, 1, &r, &ran) != 0 || r == 0) goto done;
    uint32_t at = (uint32_t)r;
    if (mem_put((size_t)module, at, (const uint8_t*)text, len + 1) != 0 || mem_put((size_t)module, at + (uint32_t)len + 1, (const uint8_t*)name, nl + 1) != 0
        || mem_put((size_t)module, at + (uint32_t)(len + nl) + 2, (const uint8_t*)known, k.n) != 0) goto done;
    uint32_t args[4] = {(uint32_t)len, (uint32_t)nl, (uint32_t)k.n, 1};
    if (ask("checker_load", args, 4, &st, &ran) != 0) { say("[loader] checker_load: "); say(ran_text(&ran)); say("\n"); goto done; }
    if (st < 0 && st != -3) goto done;
    int32_t from = 0, size = 0;
    if (ask("checker_out", NULL, 0, &from, &ran) != 0 || ask("checker_out_len", NULL, 0, &size, &ran) != 0 || size < 0) goto done;
    if (st == 0) { *made = size; *made_at = (uint32_t)from; *loader = (size_t)module; answer = 0; goto done; }
    answer = 1;
    size_t n = (size_t)size < sizeof loader_text - 1 ? (size_t)size : sizeof loader_text - 1;
    if (mem_get((size_t)module, (uint32_t)from, loader_text, n) != 0) n = 0;
    loader_text[n] = 0;
    /* "LINE <tab> FUNCTION <tab> MESSAGE", a line for each */
    int32_t count = 0;
    ask("checker_errors", NULL, 0, &count, &ran);
    if (st == 3) { say("shell: "); say(name); say(" is format '"); say((const char*)loader_text); say("' and names no decoder module\n"); }
    else if (st == 1 || st == 2) {
        if (st == 1) { say("shell: parse errors in "); say(name); say(":\n"); }
        else { say("[nb] "); say(name); say(" refused by the checker ("); say_signed(count); say(count == 1 ? " error)" : " errors)"); }
        for (const char* q = (const char*)loader_text; *q; ) {
            size_t ll = line_length(q), a = 0, b;
            while (a < ll && q[a] != '\t') a++;
            b = a < ll ? a + 1 : ll;
            while (b < ll && q[b] != '\t') b++;
            if (b < ll) {
                if (st == 1) { say("  line "); say_bytes((const uint8_t*)q, a); say(": "); }
                else {
                    say(", first: ");
                    if (b - a - 1 != 1 || q[a + 1] != '-') say_bytes((const uint8_t*)q + a + 1, b - a - 1);
                    say(":"); say_bytes((const uint8_t*)q, a); say(": ");
                }
                say_bytes((const uint8_t*)q + b + 1, ll - b - 1);
                if (st == 1) say("\n");
            }
            if (st == 2) break;
            q += ll + (q[ll] ? 1 : 0);
        }
        if (st == 2) say("\n");
    } else { say("shell: "); say(name); say(": no memory to build it\n"); }
done:;
    struct ran cleared;
    int32_t none;
    if (answer != 0) ask("checker_clear", NULL, 0, &none, &cleared);          /* else the caller looks at what it made first */
    busy = 0;
    return answer;
}

/* Two functions of one name: NEos's checker calls it an error, since a call says only a name, and which of the two would run? The proven
 * crate `parse` finds them. What it is, in NEos's words, and what to do about it. Empty: it is not that. */
char same_name[96];
static void say_twice(const char* text, size_t len, uint32_t line) {
    size_t at = 0;
    for (; line > 1 && at < len; at++) if (text[at] == '\n') line--;
    const char* name = find_in(text + at, "func ");
    size_t n = 0;
    if (!name) return;
    for (name += 5; *name == ' ' || *name == '\t'; name++) {}
    while (name + n < text + len && (uint8_t)name[n] > ' ' && n < 40) n++;
    struct made m = {same_name, 0, sizeof same_name, 0};
    add(&m, "two functions named \""); add_bytes(&m, name, n); add(&m, "\": rename one of them");
}

/* The person is told, with NEos's own pop-up (notices.nb). */
static void tell(const char* name, size_t name_len, const char* what, const char* why) {
    long f = function_of("notices_say", 2);
    char words[160];
    struct made m = {words, 0, sizeof words, 0};
    add_bytes(&m, name, name_len < 48 ? name_len : 48); add(&m, what); add(&m, why);
    say("source: "); say(words); say("\n");
    if (f < 0) return;
    struct give gives[2] = {{"modules", NULL, 8}, {words, NULL, strlen(words) + 1}};
    uint32_t args[2] = {0, 0};
    struct ran ran = run_function(AS_KERNEL, f, args, 2, gives);
    if (ran.how != RAN_DONE) { say("source: notices_say did not finish: "); say(ran_text(&ran)); say("\n"); }
}

/* The module, and the function that has to get another name. */
static void tell_twice(const char* name, size_t name_len, const char* why) { tell(name, name_len, " is not loaded. It has ", why); }

/* Those that the card's modules had, once the desktop is there. */
void tell_left_out(void) {
    for (size_t i = 0; i < refused_n; i++)
        if (memcmp(refused[i].why, "two functions named", 19) == 0) {
            const struct refused* r = &refused[i];
            if (r->name && r->name_len) tell_twice(r->name, r->name_len, r->why);
            else tell_twice(r->path, strlen(r->path), r->why);
        }
}

/* The bytes that the proven crate `parse` makes of a text, or -1 after saying why not. A text of more than SOURCE_MOST bytes, which only
 * the card has, gets as much room as one of that size: the largest are mostly comments and data. If it is not enough, parse says so. */
long parse_text(const char* name, const char* text, size_t len, const uint8_t** built) {
    size_t for_len = len < SOURCE_MOST ? len : SOURCE_MOST;
    core_result_Result_of_usize_parse_Refused r = parse_build(
        REF(u8, text, len), MUT(u8, out_bytes, for_len * 8 + 1024), MUT(parse_Span, toks, TOKS), MUT(parse_Const, consts, for_len / 4 + 2),
        MUT(parse_Global, p_globals, for_len / 8 + 1), MUT(parse_Extern, p_externs, for_len / 10 + 1), MUT(parse_Func, p_funcs, for_len / 7 + 1),
        MUT(parse_Var, p_vars, for_len / 8 + 1), MUT(parse_Data, p_strings, for_len / 10 + 1), MUT(parse_Site, p_sites, for_len / 7 + 1));
    *built = out_bytes;
    same_name[0] = 0;
    if (r.tag == 0) return (long)r.u.v0.f0;
    size_t why = (size_t)r.u.v1.f0.f1.tag;
    say("shell: parse errors in "); say(name); say(":\n  line "); say_number(r.u.v1.f0.f0); say(": ");
    say(why < sizeof parse_words / sizeof parse_words[0] ? parse_words[why] : "?");
    if (why == FUNC_TWICE) { say_twice(text, len, r.u.v1.f0.f0); say(same_name); }
    say("\n");
    return -1;
}

/* NB text of module `name` to bytes in out_bytes: how many, or -1 after saying why not. */
static long build(const char* name, const char* text, size_t len) {
    int32_t made = 0;
    uint32_t made_at = 0;
    size_t loader = 0;
    uint64_t start = milliseconds(), steps = steps_taken;
    int checked = loader_check(name, text, len, &made, &made_at, &loader);
    uint64_t took = milliseconds() - start;
    if (checked > 0) {
        const uint8_t* none;
        parse_text(name, text, len, &none);       /* whether it is a function that is there twice */
        return -1;
    }
    if (checked < 0) { say("[nb] "); say(name); say(" runs unchecked: no loader module could check it\n"); }
    const uint8_t* built;
    long n = parse_text(name, text, len, &built);
    if (checked == 0) {
        /* The loader module made bytes too. They should be the same. */
        int same = n == made;
        for (long i = 0; same && i < n; i += 4096) {
            uint8_t part[4096];
            size_t want = n - i < 4096 ? (size_t)(n - i) : 4096;
            same = mem_get(loader, made_at + (uint32_t)i, part, want) == 0 && memcmp(part, out_bytes + i, want) == 0;
        }
        int32_t none;
        struct ran ran;
        ask("checker_clear", NULL, 0, &none, &ran);
        say("[loader] "); say(name); say(": checked in "); say_number(took); say(" ms, "); say_number(steps_taken - steps); say(" steps; ");
        say_signed(n); say(same ? " bytes, the same from the loader module and from parse\n" : " bytes from parse, AND THE LOADER MODULE MADE OTHERS\n");
    }
    return n;
}

/* ── Loading ────────────────────────────────────────────────────────── */

/* The value of the text's `// name:` line, from its first word on, without blanks at its end. 0: there is one. */
static int source_module_name(const char* src, char* out, size_t max) {
    const char* p = find_in(src, "// name:");
    if (!p) return -1;
    p += 8;
    while (*p == ' ' || *p == '\t') p++;
    size_t n = 0;
    while ((unsigned char)p[n] > ' ' && n < max - 1) n++;
    for (size_t i = 0; i < n; i++) if (p[i] == '*') return -1;       /* `*` stands for every module */
    if (n == 0) return -1;
    memcpy(out, p, n); out[n] = 0;
    return 0;
}

/* As NEos's shell_init_modules does for one module: the module that has register_module is told its name, then its own init runs. */
static void start_module(size_t who, const char* name) {
    long reg = function_of("register_module", 1);
    if (reg >= 0) {
        struct give gives[1] = {{name, NULL, strlen(name) + 1}};
        uint32_t args[1] = {0};
        struct ran ran = run_function(AS_KERNEL, reg, args, 1, gives);
        if (ran.how != RAN_DONE) { say("source: register_module did not finish: "); say(ran_text(&ran)); say("\n"); }
    }
    long f = is_loaded(who) ? init_function(who) : -1;
    if (f < 0) return;
    struct ran ran = run_function(AS_KERNEL, f, NULL, 0, NULL);
    if (ran.how != RAN_DONE) { say("shell: "); say(name); say("'s init failed: "); say(ran_text(&ran)); say("\n"); }
}

static int is_kept(const struct module* m) {
    char v[16];
    return header_get(m, "unload", v, sizeof v) == 2 && strcmp(v, "no") == 0;
}

static int32_t load_source(const char* src, size_t len, int is_temp) {
    static int user_gen;
    char name[64];
    const char* nb = src;
    last_msg[0] = 0;
    last_nb = "";
    int is_named = source_module_name(src, name, sizeof name) == 0, is_opcode = !source_is_nb(src);
    if (is_opcode) {
        if (!is_named) { struct made m = {name, 0, sizeof name, 0}; add(&m, "user"); add_number(&m, ++user_gen); }
        memcpy(last_name, name, sizeof name);
        if (opcode_text(src, len, name, is_temp) < 0) return -2;
        nb = nb_text;
        len = strlen(nb);
    } else if (!is_named) { error("NB text needs a `// name:` line", NULL, NULL); return -1; }
    memcpy(last_name, name, sizeof name);
    last_nb = nb;
    int was_there = 0;
    char file[13] = "";
    long old = module_named(name, strlen(name));
    same_name[0] = 0;
    if (old >= 0) {
        if (is_kept(&mods[old])) { error(name, " is a module the system keeps (unload: no); choose another name", NULL); return -3; }
        if (!is_temp) { module_tell(name, len, 1); old = module_named(name, strlen(name)); }
        was_there = 1;
    }
    /* NEos takes the old one out first, and builds the new text then. If a call into the old one is open it stays, and NEos's kernel
     * refuses the new one, since it knows the name. */
    if (old >= 0) memcpy(file, mods[old].file, sizeof file);
    if (old >= 0 && !unload((size_t)old)) say("source: a call into the module, or from it, is open: it can't go now\n");
    uint8_t* kept = NULL;
    long who = -1, n = module_named(name, strlen(name)) >= 0 ? -1 : build(name, nb, len);
    if (n >= 0 && (kept = text_room(len + 1)) == NULL) say("source: no memory is free for the text\n");
    if (kept) {
        memcpy(kept, nb, len);
        kept[len] = 0;
        who = load_text(kept, len, name, strlen(name), out_bytes, (size_t)n);
        if (who < 0) { say("source: "); say(name); say(": "); say(text_error); say("\n"); source_forget(kept); }
    }
    if (who < 0 && same_name[0]) {
        error(name, ": ", same_name);
        tell_twice(name, strlen(name), same_name);
        return -1;
    }
    if (who < 0) { error(name, ": the NB text did not load (serial says why)", NULL); return -1; }
    /* A new text gets a file, so that it is there at the next start. A module that is replaced keeps the one it had. What was only to
     * be run is never written. */
    memcpy(mods[who].file, file, sizeof file);
    mods[who].is_temp = is_temp != 0;
    mods[who].text_dirty = !is_temp;
    start_module((size_t)who, name);
    if (!is_opcode) {
        long f = function_of("_globals_init", 0);
        if (f >= 0 && functions[f].f0 == (uint64_t)who) run_function(AS_KERNEL, f, NULL, 0, NULL);
    }
    if (!was_there && !is_temp) module_tell(name, len, 0);
    struct made m = msg();
    add(&m, "loaded "); add(&m, name); add(&m, ": "); add_number(&m, (int64_t)len); add(&m, " bytes of NB");
    say("source: "); say(last_msg); say(is_temp ? ", until its window closes\n" : card_stat(0) ? ", to be saved on the card\n" : ", in memory: there is no card\n");
    say_pools();
    return 0;
}

/* ── The services ───────────────────────────────────────────────────── */

static char source[SOURCE_MOST + 1];
static char kept_nb[SOURCE_MOST + 1];      /* the NB text of the last load, for host_load_last */

/* host_load_source(text, len), host_run_source and host_replace_source. 0, or a negative number. */
static int32_t load_service(const struct call* c, int op) {
    static int busy;
    int32_t len = (int32_t)c->args[1], answer = -1;
    if (busy) { say("source: a load is under way already\n"); return -1; }
    busy = 1;
    last_name[0] = 0;
    last_nb = "";
    if (len <= 0) error("nothing to load: the text is empty", NULL, NULL);
    else if ((uint32_t)len > SOURCE_MOST) error("no memory for the text", NULL, NULL);
    else if (mem_get(c->caller, c->args[0], (uint8_t*)source, (size_t)len) == 0) {
        source[len] = 0;
        answer = load_source(source, strlen(source), op == 1);
    }
    size_t n = strlen(last_nb);
    memcpy(kept_nb, last_nb, n + 1);
    last_nb = kept_nb;
    busy = 0;
    return answer;
}

/* host_load_last(what, to, max): 0 the name, 1 the message, 2 the NB text. Its length, or -1. */
static int32_t load_last(const struct call* c, int op) {
    (void)op;
    const char* text = c->args[0] == 0 ? last_name : c->args[0] == 1 ? last_msg : c->args[0] == 2 ? last_nb : NULL;
    int32_t max = (int32_t)c->args[2];
    if (!text || max <= 0) return -1;
    size_t n = strlen(text);
    uint8_t zero = 0;
    if (n > (size_t)max - 1) n = (size_t)max - 1;
    return mem_put(c->caller, c->args[1], (const uint8_t*)text, n) == 0 && mem_put(c->caller, c->args[1] + (uint32_t)n, &zero, 1) == 0 ? (int32_t)n : -1;
}

/* host_mod_unload(name): 0 done, -1 refused (its header says `unload: no`, or it is the caller), -2 no such module, or it is running,
 * -3 its changes could not be saved: it stays, since they are nowhere else. Its file stays on the card. */
static int32_t mod_unload(const struct call* c, int op) {
    (void)op;
    char name[64];
    long m = module_named(name, mem_text(c->caller, c->args[0], name, sizeof name));
    if (m < 0) return -2;
    if ((size_t)m == c->caller || is_kept(&mods[m])) return -1;
    if (card_stat(0)) {
        save_changed(MODS);
        if (mods[m].unsaved) saves_retry();
        if (mods[m].unsaved) return -3;
    }
    if (!unload((size_t)m)) return -2;
    say("source: "); say(name); say(" is unloaded\n");
    say_pools();
    return 0;
}

/* host_mod_delete(name): the module and its file, for good. As in NEos, only one whose category the caller's footer lists in
 * `may_delete`, never the caller, nor one that the system keeps. 0 done, -1 refused, -2 no such module. */
static int32_t mod_delete(const struct call* c, int op) {
    (void)op;
    char name[64], category[24], allowed[128], file[13];
    long m = module_named(name, mem_text(c->caller, c->args[0], name, sizeof name));
    if (m < 0) return -2;
    if ((size_t)m == c->caller || is_kept(&mods[m]) || header_get(&mods[m], "category", category, sizeof category) <= 0
        || footer_get(&mods[c->caller], "may_delete", allowed, sizeof allowed) <= 0) return -1;
    int ok = 0;
    for (const char* at = allowed; *at; ) {
        size_t n = 0;
        while (at[n] && at[n] != ' ') n++;
        if (n == strlen(category) && memcmp(at, category, n) == 0) ok = 1;
        at += n;
        while (*at == ' ') at++;
    }
    if (!ok) { say("source: "); say_bytes((const uint8_t*)mods[c->caller].name, mods[c->caller].name_len); say(" may not delete "); say(name); say("\n"); return -1; }
    memcpy(file, mods[m].file, sizeof file);
    save_changed(MODS);
    if (!unload((size_t)m)) return -1;
    int gone = !file[0] || !card_stat(0) || card_delete(CARD_DIR, file);
    say("source: "); say(name); say(gone ? " is deleted\n" : " is unloaded, but the card kept its file\n");
    return 0;
}

/* host_card_rescan(): loads the files of the folder MODULES that are no module yet. How many. What is in FOREIGN is a module from
 * elsewhere. NEos loads it into a domain of its own until the person trusts it. This kernel can't fence one yet, so it leaves it there. */
static int32_t card_rescan(const struct call* c, int op) {
    (void)c; (void)op;
    static char files[64][13];
    static uint32_t sizes[64];
    static int busy;
    const char* name;
    uint32_t size;
    int is_dir;
    size_t n = 0;
    int32_t loaded = 0;
    if (busy || !card_stat(0)) return 0;
    busy = 1;
    for (uint32_t i = 0; card_entry(CARD_DIR, i, &name, &size, &is_dir); i++) {
        size_t l = strlen(name);
        if (is_dir || size == 0 || l < 4 || l > 12 || memcmp(name + l - 3, ".NB", 4) != 0) continue;
        int known = 0;
        for (size_t k = 1; k < mods_n && !known; k++) known = strcmp(mods[k].file, name) == 0;
        for (size_t k = 0; k < refused_n && !known; k++) known = strcmp(refused[k].path, name) == 0;
        if (known || n == 64) continue;
        memcpy(files[n], name, l + 1);
        sizes[n++] = size;
    }
    for (size_t i = 0; i < n; i++) {
        uint8_t* text = text_room(sizes[i] + 1);
        const uint8_t* built;
        char called[64];
        long who = -1, bytes;
        if (!text) { say("source: no memory is free for "); say(files[i]); say("\n"); continue; }
        text[sizes[i]] = 0;
        if (card_read(CARD_DIR, files[i], 0, text, sizes[i]) == (long)sizes[i] && source_module_name((const char*)text, called, sizeof called) == 0
            && module_named(called, strlen(called)) < 0) {
            bytes = parse_text(files[i], (const char*)text, sizes[i], &built);
            if (bytes >= 0) who = load_text(text, sizes[i], called, strlen(called), built, (size_t)bytes);
            else if (same_name[0]) tell_twice(called, strlen(called), same_name);
        }
        if (who < 0) { say("source: "); say(files[i]); say(" is not loaded\n"); source_forget(text); continue; }
        came_from((size_t)who, files[i]);
        start_module((size_t)who, called);
        say("source: "); say(files[i]); say(" is loaded: "); say(called); say("\n");
        loaded++;
    }
    static uint32_t told;
    uint32_t foreign = 0, last = 0;
    for (; card_entry("FOREIGN", foreign, &name, &size, &is_dir); foreign++) last = foreign;
    if (foreign > told && card_entry("FOREIGN", last, &name, &size, &is_dir))
        tell(name, strlen(name), " is on the card, in FOREIGN, and is not loaded: ", "this kernel can't fence a new module yet");
    told = foreign;
    busy = 0;
    return loaded;
}

service_fn source_service(const uint8_t* name, size_t len, int* op) {
    static const struct { const char* name; service_fn fn; int op; } all[] = {
        {"host_load_source", load_service, 0}, {"host_run_source", load_service, 1}, {"host_replace_source", load_service, 2},
        {"host_load_last", load_last, 0}, {"host_mod_unload", mod_unload, 0}, {"host_mod_delete", mod_delete, 0},
        {"host_card_rescan", card_rescan, 0},
    };
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++)
        if (strlen(all[i].name) == len && memcmp(all[i].name, name, len) == 0) { *op = all[i].op; return all[i].fn; }
    return NULL;
}
