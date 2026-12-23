/* Keys and the pointer through the crate input, behind pi/screen/input.c, and through the C that did it before (inputs_old.c): the same
 * bytes, reports, questions and clock, and every answer compared, and all that both keep.
 *
 *     inputs.sh [STREAMS] [MOVES IN EACH]
 *
 * A stream mixes what comes on the serial line (letters, ESC sequences, whole, cut off and wrong, any byte at all, lines of the glue for
 * the mouse), keys of the USB keyboard, reports of a mouse with any numbers, a clock that jumps, and the calls that take keys and events.
 * Some streams send much and take little, so that the queues fill. Now and then the whole of both queues is taken. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "glue.h"
#include "canvas.h"
#include "input.h"

/* The world around the two: one clock, and for each its own copy of the lines that the bytes come on. */
static uint64_t clock_ms;
uint64_t milliseconds(void) { return clock_ms; }
#define WIRE (1 << 16)
static uint8_t wire[WIRE];
static unsigned wire_in, wire_out, old_wire_out;
int uart_take(void) { return wire_out == wire_in ? -1 : wire[wire_out++ % WIRE]; }
static int old_uart_take(void) { return old_wire_out == wire_in ? -1 : wire[old_wire_out++ % WIRE]; }
static int usb[WIRE];
static unsigned usb_in, usb_out, old_usb_out;
static int old_usb_level;   /* the old C still sets it; nothing reads it */
int usb_getc(void) { return usb_out == usb_in ? -1 : usb[usb_out++ % WIRE]; }
static int old_usb_getc(void) { return old_usb_out == usb_in ? -1 : usb[old_usb_out++ % WIRE]; }
service_fn usb_service(const uint8_t* name, size_t len) { (void)name; (void)len; return NULL; }
void usb_start(void) {}

struct module mods[MODS];
void say(const char* text) { (void)text; }
void say_number(uint64_t n) { (void)n; }
void put(char c) { (void)c; }
int canvas_width(void) { return 1024; }
int canvas_height(void) { return 768; }
void canvas_origin(int* x, int* y) { *x = 7; *y = 9; }
long module_named(const char* name, size_t len) { (void)name; (void)len; return -1; }
int footer_get(const struct module* m, const char* key, char* to, size_t max) { (void)m; (void)key; (void)to; (void)max; return -1; }
long block_read(const struct module* m, const char* name, size_t offset, uint8_t* to, size_t n) { (void)m; (void)name; (void)offset; (void)to; (void)n; return -1; }
uint32_t name_id(const uint8_t* text, size_t len, int make) { (void)text; (void)len; (void)make; return 1; }
long function_named(uint32_t id) { (void)id; return -1; }
gate_Function functions[OFFERS];
_Noreturn void rt_fault(void) { printf("FAULT in the translated crate\n"); exit(3); }
_Noreturn void rt_abort(int kind) { (void)kind; rt_fault(); }
#include "inputs_old.c"

enum { KEYS_TAKEN, EVENTS_TAKEN, KEY_WAITS, EVENTS_WAIT, STATE, BYTES_LEFT, KINDS_N };
static const char* const kinds[] = {"keys taken", "events taken", "does a key wait", "how many events wait", "the pointer's state", "bytes left on the lines"};
static uint64_t asked[KINDS_N], found[KINDS_N], differ[KINDS_N];
static uint64_t key_kinds[4], full_keys, full_events;
static uint64_t stream;
static uint64_t seed;
static uint32_t rnd(uint32_t n) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return n ? (uint32_t)((seed >> 33) % n) : (uint32_t)(seed >> 32); }
static void told(int kind, int same, int any) {
    asked[kind]++;
    if (any) found[kind]++;
    if (!same && differ[kind]++ < 3) printf("DIFFERENT: stream %llu, %s\n", (unsigned long long)stream, kinds[kind]);
}

static void on_wire(const char* bytes, size_t n) { for (size_t i = 0; i < n; i++) if (wire_in - wire_out < WIRE - 1 && wire_in - old_wire_out < WIRE - 1) wire[wire_in++ % WIRE] = (uint8_t)bytes[i]; }

static void send_some(void) {
    char b[64];
    static const char* const sequences[] = {"\033[A", "\033[B", "\033[C", "\033[D", "\033[H", "\033[F", "\033OA", "\033OH", "\033[1;2C", "\033[1;2D", "\033[1;5C", "\033[1~", "\033[3~",
        "\033[4~", "\033[5~", "\033[6~", "\033[7~", "\033[8~", "\033[9~", "\033[~", "\033[;2D", "\033[1;2", "\033[", "\033", "\033\033", "\033[12345678~", "\033[1;2;2C", "\033x", "\033[\033[A"};
    switch (rnd(8)) {
    case 0: case 1: for (size_t i = 0; i < 8; i++) b[i] = (char)(32 + rnd(95)); on_wire(b, 1 + rnd(8)); break;
    case 2: case 3: { const char* s = sequences[rnd(sizeof sequences / sizeof sequences[0])]; on_wire(s, strlen(s)); break; }
    case 4: for (size_t i = 0; i < 8; i++) b[i] = "\033[O;~0123456789ABCDHF"[rnd(20)]; on_wire(b, 1 + rnd(8)); break;
    case 5: for (size_t i = 0; i < 16; i++) { b[i] = (char)rnd(256); if (b[i] == 0x1c) b[i] = 0; } on_wire(b, 1 + rnd(16)); break;
    case 6: { int n = snprintf(b, sizeof b, "\034M %d %d %d %d;", (int)rnd(1300) - 100, (int)rnd(900) - 50, (int)rnd(4), (int)rnd(9) - 4); on_wire(b, (size_t)n); break; }
    case 7: { int k = 1 + (int)rnd(3); while (k--) if (usb_in - usb_out < WIRE - 1 && usb_in - old_usb_out < WIRE - 1) usb[usb_in++ % WIRE] = (int)(rnd(3) ? rnd(128) : 256 + rnd(8)); break; }
    }
}

static const struct call from = {0, 0, NULL, 0};
static int ask_key(void) {
    int32_t a = old_key_poll(&from, 0), b = key_poll_of(&from);
    told(KEYS_TAKEN, a == b, a >= 0);
    if (a >= 0) key_kinds[a == 27 ? 0 : a < 5 ? 1 : a >= 256 ? 2 : 3]++;
    return a >= 0;
}
static int ask_event(void) {
    int32_t a = old_pointer_event(&from, 0), b = pointer_event_of(&from);
    told(EVENTS_TAKEN, a == b, a != 0);
    return a != 0;
}
static void ask_rest(void) {
    told(EVENTS_WAIT, old_input_pointer_pending() == input_pointer_pending(), input_pointer_pending());
    if (input_pointer_pending() == 32) full_events++;
    if (old_keys_n == 1024) full_keys++;
    told(STATE, memcmp(old_pointer_state, pointer_state, sizeof pointer_state) == 0 && old_pointer_moved == pointer_moved && old_pointer_dragged == pointer_dragged
        && memcmp(old_input_stats, input_stats, sizeof input_stats) == 0 && old_input_keys_taken == input_keys_taken
        && old_input_events_taken == input_events_taken, pointer_moved);
    told(BYTES_LEFT, wire_out == old_wire_out && usb_out == old_usb_out, wire_in != wire_out);
}

int main(int argc, char** argv) {
    uint64_t streams = argc > 1 ? strtoull(argv[1], NULL, 10) : 2000, moves = argc > 2 ? strtoull(argv[2], NULL, 10) : 5000;
    for (stream = 0; stream < streams; stream++) {
        seed = stream * 104729 + 11;
        unsigned sends = 1 + rnd(12), takes = 1 + rnd(12), mice = rnd(8);
        for (uint64_t i = 0; i < moves; i++) {
            unsigned what = rnd(sends + takes + mice + 6);
            if (what < sends) { int k = 1 + (int)rnd(6); while (k--) send_some(); }
            else if (what < sends + takes) { if (rnd(3)) ask_key(); else ask_event(); }
            else if (what < sends + takes + mice) {
                int wild = rnd(4) == 0;
                int x = wild ? (int)rnd(0) : (int)rnd(1024), y = wild ? (int)rnd(0) : (int)rnd(768), buttons = wild ? (int)rnd(0) : (int)rnd(4);
                int pressed = wild ? (int)rnd(0) : (int)rnd(4), released = wild ? (int)rnd(0) : (int)rnd(4), wheel = rnd(3) ? 0 : wild ? (int)rnd(400) - 200 : (int)rnd(5) - 2;
                if (rnd(4) == 0) { x = pointer_state[0]; if (rnd(2)) y = pointer_state[1]; }
                old_input_pointer_set(x, y, buttons, pressed, released, wheel);
                input_pointer_set(x, y, buttons, pressed, released, wheel);
            } else switch (what - sends - takes - mice) {
                case 0: old_input_poll(); input_poll(); break;
                case 1: { int a = old_input_key_pending(), b = input_key_pending(); told(KEY_WAITS, a == b, a); break; }
                case 2: clock_ms += rnd(3) ? rnd(100) : 200 + rnd(150); break;
                case 3: if (rnd(50) == 0) clock_ms += rnd(3) ? 0x7fffff00ull - (clock_ms & 0x7fffffff) : rnd(0); break;
                case 4: if (rnd(40) == 0) { while (ask_event()) {} for (int j = 0; j < 3; j++) while (ask_key()) {} } break;
                case 5: old_pointer_moved = pointer_moved = 0; old_pointer_dragged = pointer_dragged = 0; break;
            }
            ask_rest();
        }
    }
    printf("%llu streams of %llu moves\n", (unsigned long long)streams, (unsigned long long)moves);
    uint64_t sum = 0, bad = 0;
    for (int i = 0; i < KINDS_N; i++) {
        printf("%-24s %10llu asked, %10llu with something there, %llu different\n", kinds[i], (unsigned long long)asked[i], (unsigned long long)found[i], (unsigned long long)differ[i]);
        sum += asked[i]; bad += differ[i];
    }
    printf("keys: %llu ESC, %llu arrows, %llu of 256 and more, %llu others; the keys' queue was full %llu times, the events' %llu\n", (unsigned long long)key_kinds[0],
        (unsigned long long)key_kinds[1], (unsigned long long)key_kinds[2], (unsigned long long)key_kinds[3], (unsigned long long)full_keys, (unsigned long long)full_events);
    printf("%llu answers compared, %llu different\n", (unsigned long long)sum, (unsigned long long)bad);
    return bad != 0;
}
