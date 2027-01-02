/* The loop that keeps the desktop alive, and the pointer's picture. Both follow NEos's init/kernel_main.c:
 *
 *     wait_ms = desktop_pump()     (whichever module provides it decides)
 *     copy the canvas to the screen
 *     sleep until a key or a pointer event arrives, or wait_ms passes
 *
 * The pointer is not drawn by a module in NEos, and is not here: the kernel asks the module that has pointer_shape for the shape
 * (rows of text: `#` white, `.` black, anything else clear) and puts it over the finished screen, never into the canvas. cursor_show
 * is NEos's pointer_show. Nothing here is proven. */
#include "glue.h"
#include "canvas.h"
#include "input.h"

#define MAX_WAIT_MS 60000
#define KEY_SLICE_MS 10

extern struct fb screen_fb;

#define PTR_MAX_W 24
#define PTR_MAX_H 32
static char shape[PTR_MAX_H][PTR_MAX_W + 1];
static int shape_w, shape_h;
static int drawn, drawn_x, drawn_y, drawn_w, drawn_h;

void cursor_load(void) {
    static char text[2048];
    shape_w = shape_h = 0;
    long f = function_named(name_id((const uint8_t*)"pointer_shape", 13, 0));
    if (f < 0 || functions[f].f0 == 0 || shapes[f].f0 != 2) { say("pointer: no carried module has pointer_shape: no pointer is shown\n"); return; }
    /* The room for the answer is in the module's bridge while it runs. */
    memset(text, ' ', sizeof text - 1);
    struct give gives[2] = {{text, text, sizeof text}, {0}};
    uint32_t args[2] = {0, sizeof text - 1};
    struct ran r = run_function(AS_KERNEL, f, args, 2, gives);
    int n = r.how == RAN_DONE && r.has_value ? (int32_t)r.value : 0;
    if (n <= 0 || n > (int)sizeof text - 1) {
        say("pointer: pointer_shape gave nothing: no pointer is shown\n");
        return;
    }
    int col = 0;
    for (int i = 0; i <= n && shape_h < PTR_MAX_H; i++) {
        char c = i < n ? text[i] : '\n';
        if (c == '\n') {
            if (col > 0 || i < n) { shape[shape_h][col] = 0; if (col > shape_w) shape_w = col; shape_h++; }
            col = 0;
        } else if (col < PTR_MAX_W) shape[shape_h][col++] = c;
    }
}

void cursor_show(void) {
    const uint8_t* src = canvas_pixels();
    const struct fb* fb = &screen_fb;
    int W = canvas_width(), H = canvas_height();
    pointer_moved = 0;
    if (drawn) {
        for (int r = 0; r < drawn_h; r++) {
            int y = drawn_y + r;
            if (y < 0 || y >= H) continue;
            int x0 = drawn_x, n = drawn_w;
            if (x0 + n > W) n = W - x0;
            if (n > 0) memcpy(fb->pixels + (size_t)y * (size_t)fb->pitch + (size_t)x0 * 4, src + ((size_t)y * (size_t)W + (size_t)x0) * 4, (size_t)n * 4);
        }
        drawn = 0;
    }
    if (!pointer_state[3]) return;
    int px = pointer_state[0], py = pointer_state[1];
    for (int r = 0; r < shape_h; r++) {
        int y = py + r;
        if (y < 0 || y >= H) continue;
        for (int c = 0; shape[r][c]; c++) {
            int x = px + c;
            char ch = shape[r][c];
            if (x < 0 || x >= W || (ch != '#' && ch != '.')) continue;
            uint8_t* d = fb->pixels + (size_t)y * (size_t)fb->pitch + (size_t)x * 4;
            uint8_t v = ch == '#' ? 0xFF : 0x00;
            d[0] = v; d[1] = v; d[2] = v; d[3] = 0xFF;
        }
    }
    drawn_x = px; drawn_y = py; drawn = 1;
    drawn_w = shape_w; drawn_h = shape_h;
}

/* The pointer came from something else than before, or a module asks for it: its shape is fetched again, as in NEos's main loop. */
extern int pointer_ask;
static void cursor_again(void) {
    static int was;
    if (pointer_state[4] == was && !pointer_ask) return;
    pointer_ask = 0;
    was = pointer_state[4];
    cursor_load();
    cursor_show();
}

static struct { uint64_t pumps, steps, ms, natives, worst_ms, worst_steps; } all, with_input;

static long pump_function(void) {
    long f = function_named(name_id((const uint8_t*)"desktop_pump", 12, 0));
    return f < 0 || functions[f].f0 == 0 || shapes[f].f0 != 0 ? -1 : f;
}

/* One desktop_pump. The milliseconds it asks to wait, or -1 if it did not finish. The function is looked up each time: the module
 * may have been replaced. */
static int32_t pump(void) {
    long f = pump_function();
    if (f < 0) { say("loop: no module has desktop_pump now\n"); return -1; }
    uint64_t steps = steps_taken, calls = service_calls, start = milliseconds();
    uint64_t keys = input_keys_taken, events = input_events_taken;
    input_person_clear();
    struct ran ran = run_function(AS_KERNEL, f, NULL, 0, NULL);
    /* What a pump that was cut off has drawn is half a picture, or none: the last whole one stays. */
    if (ran.how == RAN_DONE) { canvas_show(); cursor_show(); cursor_again(); }
    boot_log_show();
    uint64_t took = milliseconds() - start, did = steps_taken - steps;
    all.pumps++; all.steps += did; all.ms += took; all.natives += service_calls - calls;
    if (took > all.worst_ms) all.worst_ms = took;
    if (did > all.worst_steps) all.worst_steps = did;
    keys = input_keys_taken - keys; events = input_events_taken - events;
    if (keys || events) {
        with_input.pumps++; with_input.steps += did; with_input.ms += took;
#ifdef PUMP_SAYS
        /* A line for each pump that had a key or a pointer event. On a Pi the serial line takes about 8 ms for it, and nothing
         * else happens meanwhile: USB's answers are lost just when somebody types. So it is only said when asked for. */
        say("pump "); say_number(all.pumps); say(": "); say_number(keys); say(" keys, "); say_number(events); say(" pointer events, ");
        say_number(did); say(" steps, "); say_number(service_calls - calls); say(" native calls, "); say_number(took); say(" ms\n");
#endif
    }
    if (ran.how != RAN_DONE) { say("pump "); say_number(all.pumps); say(": DID NOT FINISH: "); say(ran_text(&ran)); say("\n"); boot_log_keep(); return -1; }
    if (all.pumps == 1) {
        say("first picture "); say_number(milliseconds() / 1000); say(" s after the start, "); say_number(did); say(" steps in "); say_number(took); say(" ms\n");
    }
    return ran.has_value ? (int32_t)ran.value : 1000;
}

#define SAVE_QUIET_MS 1500
void loop_run(uint64_t ms) {
    if (pump_function() < 0) { say("loop: no carried module has desktop_pump\n"); return; }
    int sleeps = idle_start();
    say("loop: begins, "); say(sleeps ? "the processor sleeps between events" : "no timer to wake the processor: it waits by the clock");
    if (ms) { say(", for "); say_number(ms); say(" ms"); }
    say("\n");
    cursor_load();
    boot_log_start();
    uint64_t begin = milliseconds(), slept = 0, last_key = begin, keys = input_keys_taken;
    int is_told = 0;
    int source = pointer_state[4];
    while (!input_quit && (!ms || milliseconds() - begin < ms)) {
        int32_t wait = pump();
        if (wait < 0) wait = 1000;
        if (wait > MAX_WAIT_MS) wait = MAX_WAIT_MS;
        if (input_sync >= 0) {
            /* A test asked: one pump has run since its line came. One more, for what the first left to be drawn, then the answer. */
            int n = input_sync;
            uint64_t steps = steps_taken, start = milliseconds();
            input_sync = -1;
            wait = pump();
            if (wait < 0) wait = 1000;
            say("sync "); say_number((uint64_t)n); say(": the pump after it took "); say_number(steps_taken - steps); say(" steps, ");
            say_number(milliseconds() - start); say(" ms; pointer "); say_number((uint64_t)pointer_state[0]); say(" ");
            say_number((uint64_t)pointer_state[1]); say(" buttons "); say_number((uint64_t)pointer_state[2]); say("\n");
        }
        if (!is_told) { is_told = 1; tell_left_out(); wait = 0; }
        /* As NEos: a changed module is saved into its file once the keyboard has been quiet for a moment, so that typing a note is one
         * write and not one for each key. */
        if (keys != input_keys_taken) { keys = input_keys_taken; last_key = milliseconds(); }
        if (save_pending()) {
            uint64_t quiet = milliseconds() - last_key;
            if (quiet >= SAVE_QUIET_MS) { save_changed(1); if (save_pending()) wait = 0; }
            else if ((uint64_t)wait > SAVE_QUIET_MS - quiet) wait = (int32_t)(SAVE_QUIET_MS - quiet);
        }
        /* The pointer's source changed (a mouse, a touch): the pointer module says the shape again. */
        if (pointer_state[4] != source) { source = pointer_state[4]; cursor_load(); cursor_show(); }
        uint64_t deadline = milliseconds() + (uint64_t)wait;
        if (ms && deadline > begin + ms) deadline = begin + ms;
        pointer_dragged = 0;
        input_poll();
        while (!input_key_pending() && !input_pointer_pending() && !pointer_dragged && input_sync < 0 && !input_quit) {
            if (pointer_moved) cursor_show();
            uint64_t now = milliseconds();
            if (now >= deadline) break;
            boot_log_show();
            uint64_t left = deadline - now;
#ifdef USB_NO_SLEEP
            /* The module starts its next read as one ends, and the hub's answer to that is lost if nobody comes for it at once. So
             * with a keyboard or a mouse there is no sleep: the next poll waits for the controller itself. */
            if (usb_is_up()) { input_poll(); continue; }
#endif
            sleep_ms(left < KEY_SLICE_MS ? left : KEY_SLICE_MS);
            slept += milliseconds() - now;
            input_poll();
        }
    }
    uint64_t ran = milliseconds() - begin;
    say("loop: ends after "); say_number(ran); say(" ms: "); say_number(all.pumps); say(" pumps, "); say_number(all.steps); say(" steps, ");
    say_number(all.ms); say(" ms in them (the longest "); say_number(all.worst_ms); say(" ms, the most steps "); say_number(all.worst_steps);
    say("), "); say_number(slept); say(" ms asleep or waiting\n");
    if (canvas_did.pictures) {
        say("drawing: "); say_number(canvas_did.pictures); say(" pictures of "); say_number(canvas_did.calls); say(" calls, ");
        say_number(canvas_did.steps); say(" steps, on average "); say_number(canvas_did.us / canvas_did.pictures);
        say(" us, the longest "); say_number(canvas_did.most_us); say(" us\n");
    }
    if (with_input.pumps) {
        say("loop: "); say_number(with_input.pumps); say(" pumps took keys or pointer events: "); say_number(with_input.steps / with_input.pumps);
        say(" steps and "); say_number(with_input.ms / with_input.pumps); say(" ms each on average\n");
    }
}

/* The sum of what is on the screen: the canvas with the pointer over it. shot.py works out the same from the screenshot. */
uint32_t screen_sum(void) {
    uint32_t sum = 2166136261u;
    for (int y = 0; y < canvas_height(); y++) {
        const uint8_t* row = screen_fb.pixels + (size_t)y * (size_t)screen_fb.pitch;
        for (int x = 0; x < canvas_width(); x++)
            for (int c = 0; c < 3; c++) sum = (sum ^ row[x * 4 + c]) * 16777619u;
    }
    return sum;
}
