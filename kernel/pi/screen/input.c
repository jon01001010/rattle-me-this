/* Keys and the pointer.
 *
 * What the modules see is NEos's, exactly: host_key_poll, host_person_done (host/host_sys.c), host_pointer, host_pointer_event,
 * host_input_stat (host/host_time.c) and the pointer's bookkeeping (pointer_set, init/kernel_main.c) are copied from there, with
 * the kernel's own types taken out.
 *
 * WHERE THE KEYS AND THE POINTER COME FROM IS A STAND-IN. NEos reads a USB keyboard and a USB mouse, and takes keys from the serial
 * line as well. This image has no USB: everything comes in on the serial line (the mini UART).
 *   - A byte is a key, as on NEos's serial line, with the same ESC sequences for the arrows and the rest.
 *   - The byte 0x1C starts a line for the glue, which ends at `;`. NEos has no such thing. The lines:
 *       M X Y BUTTONS WHEEL   what a mouse driver would say: where the pointer is, which buttons are held (1 left, 2 right),
 *                             and how far the wheel turned. It goes into NEos's pointer_set as the USB mouse's report does.
 *       S N                   pump twice, then say `sync N` with what that took: a test waits for it
 *       G MODULE KEY          say a footer value
 *       B MODULE BLOCK        say a data block's text
 *       Q                     say the tables of calls and stop
 * Nothing here is proven. */
#include "glue.h"
#include "canvas.h"
#include "input.h"

/* ── The serial line ────────────────────────────────────────────────── */
static uint8_t keys[1024];
static unsigned keys_head, keys_n;
static char line[96];
static int line_n = -1;                /* -1: not in a line for the glue */
int input_stats[20] = {-99, 0, 0, 0, 0, 0, -99, 0};
int input_sync = -1, input_quit;
uint64_t input_keys_taken, input_events_taken;

#define pointer_set input_pointer_set
static int pointer_buttons;

static const char* word(const char* at, char* to, size_t max) {
    size_t n = 0;
    while (*at == ' ') at++;
    while (*at && *at != ' ' && n + 1 < max) to[n++] = *at++;
    to[n] = 0;
    return at;
}

static const char* number(const char* at, int* value) {
    int negative = 0, v = 0;
    while (*at == ' ') at++;
    if (*at == '-') { negative = 1; at++; }
    while (*at >= '0' && *at <= '9') v = v * 10 + (*at++ - '0');
    *value = negative ? -v : v;
    return at;
}

static void glue_line(void) {
    char a[64], b[64];
    const char* at = line + 1;
    switch (line[0]) {
    case 'M': {
        int x, y, buttons, wheel;
        at = number(number(number(number(at, &x), &y), &buttons), &wheel);
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x >= canvas_width()) x = canvas_width() - 1;
        if (y >= canvas_height()) y = canvas_height() - 1;
        pointer_set(x, y, buttons, buttons & ~pointer_buttons, pointer_buttons & ~buttons, wheel);
        pointer_buttons = buttons;
        input_stats[7]++;
        break;
    }
    case 'S': number(at, &input_sync); break;
    case 'Q': input_quit = 1; break;
    case 'G': case 'B': {
        at = word(word(at, a, sizeof a), b, sizeof b);
        long m = module_named(a, strlen(a));
        if (line[0] == 'G') {
            char value[128];
            say("footer "); say(a); say(" "); say(b);
            if (m < 0 || footer_get(&mods[m], b, value, sizeof value) < 0) say(": none\n");
            else { say(" = "); say(value); say("\n"); }
        } else {
            static uint8_t text[4096];
            long n = m < 0 ? -1 : block_read(&mods[m], b, 0, text, sizeof text);
            say("block "); say(a); say(" "); say(b);
            if (n < 0) { say(": none\n"); break; }
            say(" ("); say_number((uint64_t)n); say(" bytes):\n");
            /* The cursor mark (byte 1) is shown as `|`, and every line gets `| ` in front, so that a test can find it. */
            say("| ");
            for (long i = 0; i < n; i++) {
                if (text[i] == '\n') say("\n| ");
                else put(text[i] == 1 ? '|' : text[i] < 32 || text[i] > 126 ? '?' : (char)text[i]);
            }
            say("\nblock end\n");
        }
        break;
    }
    default: say("serial: a line for the glue that is not understood\n");
    }
}

/* Takes what has come in on the serial line: keys into their queue, and lines for the glue done at once. */
void input_poll(void) {
    for (;;) {
        if (keys_n >= sizeof keys) return;
        int c = uart_take();
        if (c < 0) return;
        if (line_n >= 0) {
            if (c == ';') { line[line_n] = 0; line_n = -1; glue_line(); }
            else if (line_n + 1 < (int)sizeof line) line[line_n++] = (char)c;
        } else if (c == 0x1c) line_n = 0;
        else { keys[(keys_head + keys_n++) % sizeof keys] = (uint8_t)c; input_stats[4]++; }
    }
}

/* The next key: from the serial line, else from the USB keyboard, as NEos's console_getc. */
static int key_byte(void) {
    input_poll();
    if (!keys_n) return usb_getc();
    int c = keys[keys_head];
    keys_head = (keys_head + 1) % sizeof keys;
    keys_n--;
    return c;
}

/* ── Keys: NEos's host/host_sys.c ───────────────────────────────────── */
static int g_esc;        /* 0 none, 1 saw ESC, 2 saw ESC [ */
static int g_esc_p[2];   /* the numbers of ESC [ n ; m, and how many */
static int g_esc_np;
static int32_t g_esc_ms; /* when the ESC arrived */
static int g_peek = -1;  /* decoded key waiting to be read */
#define ESC_TIMEOUT_MS 250

static int32_t now_ms(void) { return (int32_t)(milliseconds() & 0x7fffffff); }

/* Pull bytes from the console and decode at most one key. */
static int decode(void) {
    for (;;) {
        int c = key_byte();
        if (c < 0) {
            /* A lone ESC is reported once no follow-up byte arrives. */
            if (g_esc && now_ms() - g_esc_ms > ESC_TIMEOUT_MS) {
                int lone = g_esc == 1;
                g_esc = 0;
                if (lone) return 27;    /* an unfinished sequence is dropped */
            }
            return -1;
        }
        if (g_esc == 1) {
            if (c == '[' || c == 'O') { g_esc = 2; g_esc_np = 0; g_esc_p[0] = g_esc_p[1] = 0; continue; }
            g_esc = 0;
            if (c == 27) { g_esc = 1; g_esc_ms = now_ms(); }
            return 27;
        }
        if (g_esc == 2) {
            g_esc_ms = now_ms();
            if (c >= '0' && c <= '9') {
                if (g_esc_np == 0) g_esc_np = 1;
                if (g_esc_p[g_esc_np - 1] < 1000) g_esc_p[g_esc_np - 1] = g_esc_p[g_esc_np - 1] * 10 + (c - '0');
                continue;
            }
            if (c == ';') { g_esc_np = 2; continue; }
            g_esc = 0;
            int shift = g_esc_np == 2 && g_esc_p[1] == 2;
            switch (c) {
                case 'A': return 1;
                case 'B': return 2;
                case 'C': return shift ? 261 : 3;
                case 'D': return shift ? 260 : 4;
                case 'H': return 256;
                case 'F': return 257;
                case '~':
                    switch (g_esc_p[0]) {
                        case 1: case 7: return 256;
                        case 4: case 8: return 257;
                        case 5: return 258;
                        case 6: return 259;
                        case 3: return 262;          /* Delete */
                    }
                    continue;
                default: continue;   /* unknown sequence: drop it */
            }
        }
        if (c == 27) { g_esc = 1; g_esc_ms = now_ms(); continue; }
        return c < 256 ? c & 0xff : c;   /* the USB keyboard gives 256 and up */
    }
}

int input_key_pending(void) {
    if (g_peek < 0) g_peek = decode();
    return g_peek >= 0 || g_esc != 0;
}

/* The person acting: set when the module that has desktop_pump takes a real key or a press or release, cleared when it says its
 * input is handled and before each desktop_pump. NEos's host_mod_trust and host_fn_share look at it; this image has neither. */
static int g_person;
void input_person_clear(void) { g_person = 0; }

static void person_note(const struct call* c) {
    long pump = function_named(name_id((const uint8_t*)"desktop_pump", 12, 0));
    if (pump >= 0 && functions[pump].f0 == c->caller) g_person = 1;
}

static int32_t key_poll(const struct call* c, int op) {
    (void)op;
    int k = g_peek;
    g_peek = -1;
    usb_level = c->level + 1;          /* the USB module, if it is asked now, runs above the desktop that asks for the key */
    if (k < 0) k = decode();
    usb_level = 0;
    if (k >= 0) { person_note(c); input_keys_taken++; }
    return k;
}

static int32_t person_done(const struct call* c, int op) {
    (void)c; (void)op;
    g_person = 0;
    return 0;
}

/* ── The pointer: NEos's host/host_time.c and init/kernel_main.c ────── */
int pointer_state[5];
int pointer_moved, pointer_dragged;
static int g_pev[32], g_pev_head, g_pev_n;

static void pointer_push(int type, int x, int y) {
    if (g_pev_n >= 32) return;
    g_pev[(g_pev_head + g_pev_n++) % 32] = (type << 24) | ((y & 0xFFF) << 12) | (x & 0xFFF);
}

int input_pointer_pending(void) { return g_pev_n; }

void input_pointer_set(int x, int y, int buttons, int pressed, int released, int wheel) {
    if (x != pointer_state[0] || y != pointer_state[1]) {
        pointer_moved = 1;
        if (buttons & 1) pointer_dragged = 1;      /* dragging: the desktop follows */
    }
    pointer_state[0] = x; pointer_state[1] = y;
    pointer_state[2] = buttons; pointer_state[3] = 1;
    pointer_state[4] = 1;                  /* a mouse (a touch driver sets 2) */
    if (pressed & 1)  pointer_push(1, x, y);
    if (released & 1) pointer_push(2, x, y);
    if (pressed & 2)  pointer_push(3, x, y);
    for (; wheel > 0; wheel--) pointer_push(4, x, y);
    for (; wheel < 0; wheel++) pointer_push(5, x, y);
}

/* host_pointer(which): 0 x, 1 y, 2 buttons held, 3 present, 4 where the last pointer input came from (0 none yet, 1 a mouse,
 * 2 touch), 5 x and 6 y from the window being drawn. */
static int32_t pointer(const struct call* c, int op) {
    (void)op;
    int i = (int32_t)c->args[0], org[2];
    canvas_origin(&org[0], &org[1]);
    if (i >= 0 && i < 5) return pointer_state[i];
    if (i == 5 || i == 6) return pointer_state[i - 5] - org[i - 5];
    return 0;
}

/* host_pointer_event(): the next queued event, 0 if none: (type << 24) | (y << 12) | x, type 1 left press, 2 left release,
 * 3 right press, 4 wheel up, 5 wheel down. */
static int32_t pointer_event(const struct call* c, int op) {
    (void)op;
    int v = 0;
    if (g_pev_n > 0) { v = g_pev[g_pev_head]; g_pev_head = (g_pev_head + 1) % 32; g_pev_n--; input_events_taken++; }
    int t = (int)((unsigned)v >> 24);
    if (t >= 1 && t <= 3) person_note(c);
    return v;
}

/* host_input_stat(which): NEos's list is in host/host_time.c. What this image fills: 4, the bytes read from the serial line as
 * keys, and 7, the pointer reports of the stand-in. The others are filled from the USB module as NEos fills them (usb.c). */
static int32_t input_stat(const struct call* c, int op) {
    (void)op;
    int i = (int32_t)c->args[0];
    return i >= 0 && i < 20 ? input_stats[i] : 0;
}

service_fn input_service(const uint8_t* name, size_t len) {
    static const struct { const char* name; service_fn fn; } list[] = {
        {"host_key_poll", key_poll}, {"host_person_done", person_done}, {"host_pointer", pointer},
        {"host_pointer_event", pointer_event}, {"host_input_stat", input_stat},
    };
    service_fn usb = usb_service(name, len);
    if (usb) return usb;
    for (size_t i = 0; i < sizeof list / sizeof list[0]; i++)
        if (strlen(list[i].name) == len && memcmp(list[i].name, name, len) == 0) return list[i].fn;
    return NULL;
}

void input_start(void) {
    /* NEos puts the pointer in the middle of the screen at the start. It is not shown until a mouse says something. */
    pointer_state[0] = canvas_width() / 2;
    pointer_state[1] = canvas_height() / 2;
    usb_start();
}
