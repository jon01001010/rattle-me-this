/* Boots, brings the screen up, loads the modules that the image carries, and does what the image's script says: mostly, call a
 * module's function by its name, or pump the desktop in a loop as NEos's kernel does (loop.c). What the modules draw goes to the screen. At the end it prints which native functions were real
 * and which were stubs, with how often each was called. Nothing in this file is proven: see README.md. */
#include "glue.h"
#include "canvas.h"
#include "input.h"

struct fb screen_fb;

static int is_blank(uint8_t c) { return c == ' ' || c == '\t' || c == '\r'; }

/* Calls the function that has the name, as a line of the script asks: `call NAME [NUMBER | "TEXT" | W | H]...`. */
static void call_line(const uint8_t* at, const uint8_t* end) {
    static char texts[8][128];
    struct give gives[8] = {{0}};
    uint32_t args[8];
    size_t n = 0;
    const uint8_t* name = at;
    while (at < end && !is_blank(*at)) at++;
    size_t name_len = (size_t)(at - name);
    while (at < end && n < 8) {
        while (at < end && is_blank(*at)) at++;
        if (at >= end) break;
        if (*at == '"') {
            size_t k = 0;
            at++;
            while (at < end && *at != '"' && k < 127) texts[n][k++] = (char)*at++;
            texts[n][k] = 0;
            if (at < end) at++;
            gives[n] = (struct give){texts[n], NULL, k + 1};
            args[n++] = 0;
        } else if (*at == 'W') { args[n++] = (uint32_t)canvas_width(); at++; }
        else if (*at == 'H') { args[n++] = (uint32_t)canvas_height(); at++; }
        else {
            int negative = *at == '-';
            uint32_t v = 0;
            if (negative) at++;
            while (at < end && *at >= '0' && *at <= '9') v = v * 10 + (uint32_t)(*at++ - '0');
            args[n++] = negative ? (uint32_t)-(int32_t)v : v;
            while (at < end && !is_blank(*at)) at++;
        }
    }
    say("call "); say_bytes(name, name_len); say(": ");
    long f = function_named(name_id(name, name_len, 0));
    if (f < 0 || functions[f].f0 == 0) { say("no carried module has it\n"); return; }
    if (shapes[f].f0 != n) { say("it takes "); say_number(shapes[f].f0); say(" numbers, and the script gives "); say_number(n); say("\n"); return; }
    uint64_t steps = steps_taken, calls = service_calls, start = milliseconds();
    struct ran ran = run_function(AS_KERNEL, f, args, n, gives);
    canvas_show();
    switch (ran.how) {
    case RAN_DONE: say("done"); if (ran.has_value) { say(" "); say_signed((int32_t)ran.value); } break;
    default: say("DID NOT FINISH: "); say(ran_text(&ran)); break;
    }
    say(", "); say_number(steps_taken - steps); say(" steps, "); say_number(service_calls - calls); say(" native calls, ");
    say_number(milliseconds() - start); say(" ms\n");
}

extern registry_Module modules[];

/* Whether a word is in a list of words with blanks between them. */
static int has_word(const char* list, const char* word, size_t len) {
    while (*list) {
        const char* at = list;
        while (*list && *list != ' ') list++;
        if ((size_t)(list - at) == len && memcmp(at, word, len) == 0) return 1;
        while (*list == ' ') list++;
    }
    return 0;
}

/* Whether NEos would let a module wait for its first call (shell/shell_host.c: app_parkable, app_lazy_at_load, and a module that
 * exports nothing). It would not if it was among the first that it loads, if it is open, a service, says `unload: no` or no
 * category, or is one of the system's own parts and has an init. */
static int may_wait(size_t who, const char* first, const char* loader) {
    const struct module* m = &mods[who];
    char v[128], category[24];
    if ((m->name_len == 7 && memcmp(m->name, "storage", 7) == 0) || has_word(first, m->name, m->name_len) || has_word(loader, m->name, m->name_len))
        return 0;
    int exports = 0;
    extern uint64_t offers_n;
    for (size_t i = 0; i < offers_n && !exports; i++) exports = functions[i].f0 == who;
    if (!exports) return 1;
    if (footer_get(m, "open", v, sizeof v) > 0 && v[0] != '0') return 0;
    if (header_get(m, "unload", v, sizeof v) >= 2 && v[0] == 'n' && v[1] == 'o') return 0;
    if (footer_get(m, "park", v, sizeof v) > 0 && v[0] == '1') return 1;
    if (header_get(m, "category", category, sizeof category) <= 0 || strcmp(category, "service") == 0) return 0;
    if (init_function(who) >= 0 && (strcmp(category, "system") == 0 || strcmp(category, "device") == 0 || strcmp(category, "input") == 0)) return 0;
    return 1;
}

/* With `disk: 1` in ramload's footer, NEos starts few modules, and lets the others wait. */
static void park_all(void) {
    char v[8], first[128] = "", loader[128] = "i64 f64 checker";
    long ram = module_named("ramload", 7);
    if (ram < 0 || footer_get(&mods[ram], "disk", v, sizeof v) <= 0 || v[0] != '1') return;
    footer_get(&mods[ram], "first", first, sizeof first);
    footer_get(&mods[ram], "loader", loader, sizeof loader);
    size_t waits = 0;
    for (size_t who = 1; who < mods_n; who++)
        if (may_wait(who, first, loader)) { modules[who].f1.tag = WAITS; waits++; }
    say("init: "); say_number(waits); say(" modules wait for their first call, "); say_number(mods_n - 1 - waits); say(" start\n");
}

/* As NEos's fs/fat_call.c: storage.nb is told to mount the card that is in use, volume 0. It reads it with host_block_read. */
static void mount_card(void) {
    long f = card_stat(0) ? function_named(name_id((const uint8_t*)"storage_mount", 13, 0)) : -1;
    if (f < 0 || shapes[f].f0 != 1) return;
    uint32_t volume[1] = {0};
    struct ran r = run_function(AS_KERNEL, f, volume, 1, NULL);
    if (r.how != RAN_DONE || r.value != 0) { say("card: storage.nb could not mount it: files keep their short names, and nothing is saved\n"); return; }
    /* As NEos's fat_call.c: 10 says what was done about a save that was cut off. */
    uint32_t cut[2] = {0, 10};
    f = function_named(name_id((const uint8_t*)"storage_info", 12, 0));
    if (f < 0 || shapes[f].f0 != 2) return;
    r = run_function(AS_KERNEL, f, cut, 2, NULL);
    card_changed();
    if (r.how == RAN_DONE && r.value == 1) say("card: a save that was cut off is finished now, from its journal\n");
    if (r.how == RAN_DONE && r.value == 2) say("card: a save was cut off and the card changed since: it is left as it is\n");
}

/* Starts the modules as NEos's shell_init_modules does, in the order they were loaded: the module that has register_module is told
 * each module's name (it hands out the shared footer defaults), then the module's own init runs: the one its header names
 * (`// init:`, and an empty one means none), else its `init`, else its only function without numbers whose name ends in `_init`. */
static void init_all(void) {
    park_all();
    mount_card();
    long reg = function_named(name_id((const uint8_t*)"register_module", 15, 0));
    uint64_t start = milliseconds(), steps = steps_taken;
    size_t ran = 0;
    for (size_t who = 1; who < mods_n; who++) {
        const struct module* m = &mods[who];
        char name[64];
        size_t len = m->name_len < 63 ? m->name_len : 63;
        memcpy(name, m->name, len); name[len] = 0;
        boot_step("starting", name, len, who, mods_n - 1);
        if (reg >= 0 && functions[reg].f0 != 0) {
            struct give gives[1] = {{name, NULL, len + 1}};
            uint32_t args[1] = {0};
            struct ran r = run_function(AS_KERNEL, reg, args, 1, gives);
            if (r.how != RAN_DONE) { say("init: register_module did not finish for "); say(name); say("\n"); }
        }
        if (modules[who].f1.tag == WAITS) continue;
        long f = init_function(who);
        if (f < 0) continue;
        size_t l;
        const char* n = name_text(functions[f].f1, &l);
        uint64_t before = milliseconds(), taken = steps_taken, turns = turns_taken;
        struct ran r = run_function(AS_KERNEL, f, NULL, 0, NULL);
        ran++;
        if (milliseconds() - before >= 500) {
            say("init: "); say_bytes((const uint8_t*)n, l); say(" took "); say_number(milliseconds() - before); say(" ms, ");
            say_number(steps_taken - taken); say(" steps, "); say_number(turns_taken - turns); say(" turns\n");
        }
        if (r.how != RAN_DONE) {
            say("init: "); say_bytes((const uint8_t*)n, l); say(" did not finish: ");
            say(ran_text(&r)); say("\n");
        }
    }
    say("init: "); say_number(ran); say(" modules' inits ran, "); say_number(steps_taken - steps); say(" steps, ");
    say_number(milliseconds() - start); say(" ms, ");
    say_number(woken_n); say(" waiting modules woke on the way\n");
    boot_step("the desktop", "", 0, 1, 1);
    canvas_all();
    boot_light(0);
}

static void hex8(uint32_t value) {
    for (int shift = 28; shift >= 0; shift -= 4) put("0123456789abcdef"[value >> shift & 15]);
}

static void wait_ms(uint64_t ms) {
    for (uint64_t start = milliseconds(); milliseconds() - start < ms;) {}
}

void kernel_main(void) {
#if MMU_ON
    mmu_start();
#endif
    boot_light_start();
    uart_start();
    uint32_t clock = arm_full_speed();
    say("\nscreen: boots, the MMU and the caches are "); say(mmu_is_on() ? "on\n" : "off\n");
    say("processor: "); if (clock) { say_number(clock / 1000000); say(" MHz\n"); } else say("the firmware did not say its clock\n");
    int answer = fb_start(&screen_fb, SCREEN_W, SCREEN_H);
    if (answer != 0) { say("no framebuffer: "); say_signed(answer); say("\n"); stop(); }
    say("framebuffer "); say_number((uint64_t)screen_fb.width); say("x"); say_number((uint64_t)screen_fb.height); say("\n");
    services_start();
    input_start();
    uint64_t start = milliseconds();
    load_all();
    canvas_all();                       /* what boot_step drew goes when the first picture comes */
    say("loading took "); say_number(milliseconds() - start); say(" ms\n");

    for (const uint8_t* at = script; at < script_end; ) {
        const uint8_t* end = at;
        while (end < script_end && *end != '\n') end++;
        const uint8_t* line = at;
        at = end < script_end ? end + 1 : end;
        while (line < end && is_blank(*line)) line++;
        while (end > line && is_blank(end[-1])) end--;
        size_t len = (size_t)(end - line);
        if (len == 0 || *line == '#') continue;
        if (len > 5 && memcmp(line, "call ", 5) == 0) call_line(line + 5, end);
        else if (len == 4 && memcmp(line, "init", 4) == 0) init_all();
        else if (len > 4 && memcmp(line, "say ", 4) == 0) { say_bytes(line + 4, len - 4); say("\n"); }
        else if (len > 5 && memcmp(line, "wait ", 5) == 0) {
            uint64_t ms = 0;
            for (const uint8_t* d = line + 5; d < end && *d >= '0' && *d <= '9'; d++) ms = ms * 10 + (uint64_t)(*d - '0');
            wait_ms(ms);
        }
        else if (len >= 4 && memcmp(line, "loop", 4) == 0 && (len == 4 || line[4] == ' ')) {
            /* `loop MS`: pump the desktop as NEos's kernel does for that long, then go on with the script. `loop`: for ever,
             * or until a `Q` line comes in on the serial line. */
            uint64_t ms = 0;
            for (const uint8_t* d = line + 4; d < end; d++) if (*d >= '0' && *d <= '9') ms = ms * 10 + (uint64_t)(*d - '0');
            loop_run(ms);
        }
        else if (len > 7 && memcmp(line, "module ", 7) == 0) {}      /* build.sh reads these: the modules are loaded already */
        else { say("script: not understood: "); say_bytes(line, len); say("\n"); }
    }
    canvas_show();
    say("waiting modules that a call woke: "); say_number(woken_n); say("\n");
    services_report();
    usb_report();
    say("in all: "); say_number(steps_taken); say(" steps of modules, "); say_number(turns_taken); say(" turns of the loop, ");
    say_number(service_calls); say(" native calls, "); say_number(milliseconds()); say(" ms since the start\n");
    say("picture: "); say_number(canvas_varied()); say(" pixels differ from the first, sum "); hex8(canvas_sum()); say("\n");
    extern uint32_t screen_sum(void);
    say("screen: sum "); hex8(screen_sum()); say(pointer_state[3] ? ", with the pointer over the picture\n" : ", no pointer shown\n");
    say("SCRIPT DONE\n");
    stop();
}
