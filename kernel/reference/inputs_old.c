/* How the image kept keys and the pointer before the crate input did it: pi/screen/input.c as it was, with `old_` before the names
 * that both have. inputs.c compares the two. */

/* ── The serial old_line ────────────────────────────────────────────────── */
static uint8_t old_keys[1024];
static unsigned old_keys_head, old_keys_n;
static char old_line[96];
static int old_line_n = -1;                /* -1: not in a old_line for the glue */
int old_input_stats[20] = {-99, 0, 0, 0, 0, 0, -99, 0};
int old_input_sync = -1, old_input_quit;
uint64_t old_input_keys_taken, old_input_events_taken;

static int old_pointer_buttons;

static const char* old_word(const char* at, char* to, size_t max) {
    size_t n = 0;
    while (*at == ' ') at++;
    while (*at && *at != ' ' && n + 1 < max) to[n++] = *at++;
    to[n] = 0;
    return at;
}

static const char* old_number(const char* at, int* value) {
    int negative = 0, v = 0;
    while (*at == ' ') at++;
    if (*at == '-') { negative = 1; at++; }
    while (*at >= '0' && *at <= '9') v = v * 10 + (*at++ - '0');
    *value = negative ? -v : v;
    return at;
}

static void old_glue_line(void) {
    char a[64], b[64];
    const char* at = old_line + 1;
    switch (old_line[0]) {
    case 'M': {
        int x, y, buttons, wheel;
        at = old_number(old_number(old_number(old_number(at, &x), &y), &buttons), &wheel);
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        if (x >= canvas_width()) x = canvas_width() - 1;
        if (y >= canvas_height()) y = canvas_height() - 1;
        old_input_pointer_set(x, y, buttons, buttons & ~old_pointer_buttons, old_pointer_buttons & ~buttons, wheel);
        old_pointer_buttons = buttons;
        old_input_stats[7]++;
        break;
    }
    case 'S': old_number(at, &old_input_sync); break;
    case 'Q': old_input_quit = 1; break;
    case 'G': case 'B': {
        at = old_word(old_word(at, a, sizeof a), b, sizeof b);
        long m = module_named(a, strlen(a));
        if (old_line[0] == 'G') {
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
            /* The cursor mark (byte 1) is shown as `|`, and every old_line gets `| ` in front, so that a test can find it. */
            say("| ");
            for (long i = 0; i < n; i++) {
                if (text[i] == '\n') say("\n| ");
                else put(text[i] == 1 ? '|' : text[i] < 32 || text[i] > 126 ? '?' : (char)text[i]);
            }
            say("\nblock end\n");
        }
        break;
    }
    default: say("serial: a old_line for the glue that is not understood\n");
    }
}

/* Takes what has come in on the serial old_line: old_keys into their queue, and lines for the glue done at once. */
void old_input_poll(void) {
    for (;;) {
        if (old_keys_n >= sizeof old_keys) return;
        int c = old_uart_take();
        if (c < 0) return;
        if (old_line_n >= 0) {
            if (c == ';') { old_line[old_line_n] = 0; old_line_n = -1; old_glue_line(); }
            else if (old_line_n + 1 < (int)sizeof old_line) old_line[old_line_n++] = (char)c;
        } else if (c == 0x1c) old_line_n = 0;
        else { old_keys[(old_keys_head + old_keys_n++) % sizeof old_keys] = (uint8_t)c; old_input_stats[4]++; }
    }
}

/* The next key: from the serial old_line, else from the USB keyboard, as NEos's console_getc. */
static int old_key_byte(void) {
    old_input_poll();
    if (!old_keys_n) return old_usb_getc();
    int c = old_keys[old_keys_head];
    old_keys_head = (old_keys_head + 1) % sizeof old_keys;
    old_keys_n--;
    return c;
}

/* ── Keys: NEos's host/host_sys.c ───────────────────────────────────── */
static int old_g_esc;        /* 0 none, 1 saw ESC, 2 saw ESC [ */
static int old_g_esc_p[2];   /* the numbers of ESC [ n ; m, and how many */
static int old_g_esc_np;
static int32_t old_g_esc_ms; /* when the ESC arrived */
static int old_g_peek = -1;  /* decoded key waiting to be read */
#define OLD_ESC_TIMEOUT_MS 250

static int32_t old_now_ms(void) { return (int32_t)(milliseconds() & 0x7fffffff); }

/* Pull bytes from the console and old_decode at most one key. */
static int old_decode(void) {
    for (;;) {
        int c = old_key_byte();
        if (c < 0) {
            /* A lone ESC is reported once no follow-up byte arrives. */
            if (old_g_esc && old_now_ms() - old_g_esc_ms > OLD_ESC_TIMEOUT_MS) {
                int lone = old_g_esc == 1;
                old_g_esc = 0;
                if (lone) return 27;    /* an unfinished sequence is dropped */
            }
            return -1;
        }
        if (old_g_esc == 1) {
            if (c == '[' || c == 'O') { old_g_esc = 2; old_g_esc_np = 0; old_g_esc_p[0] = old_g_esc_p[1] = 0; continue; }
            old_g_esc = 0;
            if (c == 27) { old_g_esc = 1; old_g_esc_ms = old_now_ms(); }
            return 27;
        }
        if (old_g_esc == 2) {
            old_g_esc_ms = old_now_ms();
            if (c >= '0' && c <= '9') {
                if (old_g_esc_np == 0) old_g_esc_np = 1;
                if (old_g_esc_p[old_g_esc_np - 1] < 1000) old_g_esc_p[old_g_esc_np - 1] = old_g_esc_p[old_g_esc_np - 1] * 10 + (c - '0');
                continue;
            }
            if (c == ';') { old_g_esc_np = 2; continue; }
            old_g_esc = 0;
            int shift = old_g_esc_np == 2 && old_g_esc_p[1] == 2;
            switch (c) {
                case 'A': return 1;
                case 'B': return 2;
                case 'C': return shift ? 261 : 3;
                case 'D': return shift ? 260 : 4;
                case 'H': return 256;
                case 'F': return 257;
                case '~':
                    switch (old_g_esc_p[0]) {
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
        if (c == 27) { old_g_esc = 1; old_g_esc_ms = old_now_ms(); continue; }
        return c < 256 ? c & 0xff : c;   /* the USB keyboard gives 256 and up */
    }
}

int old_input_key_pending(void) {
    if (old_g_peek < 0) old_g_peek = old_decode();
    return old_g_peek >= 0 || old_g_esc != 0;
}

/* The person acting: set when the module that has desktop_pump takes a real key or a press or release, cleared when it says its
 * input is handled and before each desktop_pump. NEos's host_mod_trust and host_fn_share look at it; this image has neither. */
static int old_g_person;
void old_input_person_clear(void) { old_g_person = 0; }

static void old_person_note(const struct call* c) {
    long pump = function_named(name_id((const uint8_t*)"desktop_pump", 12, 0));
    if (pump >= 0 && functions[pump].f0 == c->caller) old_g_person = 1;
}

static int32_t old_key_poll(const struct call* c, int op) {
    (void)op;
    int k = old_g_peek;
    old_g_peek = -1;
    old_usb_level = c->level + 1;          /* the USB module, if it is asked now, runs above the desktop that asks for the key */
    if (k < 0) k = old_decode();
    old_usb_level = 0;
    if (k >= 0) { old_person_note(c); old_input_keys_taken++; }
    return k;
}

static int32_t old_person_done(const struct call* c, int op) {
    (void)c; (void)op;
    old_g_person = 0;
    return 0;
}

/* ── The pointer: NEos's host/host_time.c and init/kernel_main.c ────── */
int old_pointer_state[5];
int old_pointer_moved, old_pointer_dragged;
static int old_g_pev[32], old_g_pev_head, old_g_pev_n;

static void old_pointer_push(int type, int x, int y) {
    if (old_g_pev_n >= 32) return;
    old_g_pev[(old_g_pev_head + old_g_pev_n++) % 32] = (type << 24) | ((y & 0xFFF) << 12) | (x & 0xFFF);
}

int old_input_pointer_pending(void) { return old_g_pev_n; }

void old_input_pointer_set(int x, int y, int buttons, int pressed, int released, int wheel) {
    if (x != old_pointer_state[0] || y != old_pointer_state[1]) {
        old_pointer_moved = 1;
        if (buttons & 1) old_pointer_dragged = 1;      /* dragging: the desktop follows */
    }
    old_pointer_state[0] = x; old_pointer_state[1] = y;
    old_pointer_state[2] = buttons; old_pointer_state[3] = 1;
    old_pointer_state[4] = 1;                  /* a mouse (a touch driver sets 2) */
    if (pressed & 1)  old_pointer_push(1, x, y);
    if (released & 1) old_pointer_push(2, x, y);
    if (pressed & 2)  old_pointer_push(3, x, y);
    for (; wheel > 0; wheel--) old_pointer_push(4, x, y);
    for (; wheel < 0; wheel++) old_pointer_push(5, x, y);
}

/* host_pointer(which): 0 x, 1 y, 2 buttons held, 3 present, 4 where the last pointer input came from (0 none yet, 1 a mouse,
 * 2 touch), 5 x and 6 y from the window being drawn. */
static int32_t old_pointer(const struct call* c, int op) {
    (void)op;
    int i = (int32_t)c->args[0], org[2];
    canvas_origin(&org[0], &org[1]);
    if (i >= 0 && i < 5) return old_pointer_state[i];
    if (i == 5 || i == 6) return old_pointer_state[i - 5] - org[i - 5];
    return 0;
}

/* host_pointer_event(): the next queued event, 0 if none: (type << 24) | (y << 12) | x, type 1 left press, 2 left release,
 * 3 right press, 4 wheel up, 5 wheel down. */
static int32_t old_pointer_event(const struct call* c, int op) {
    (void)op;
    int v = 0;
    if (old_g_pev_n > 0) { v = old_g_pev[old_g_pev_head]; old_g_pev_head = (old_g_pev_head + 1) % 32; old_g_pev_n--; old_input_events_taken++; }
    int t = (int)((unsigned)v >> 24);
    if (t >= 1 && t <= 3) old_person_note(c);
    return v;
}

/* host_input_stat(which): NEos's list is in host/host_time.c. What this image fills: 4, the bytes read from the serial old_line as
 * old_keys, and 7, the pointer reports of the stand-in. The others are filled from the USB module as NEos fills them (usb.c). */
static int32_t old_input_stat(const struct call* c, int op) {
    (void)op;
    int i = (int32_t)c->args[0];
    return i >= 0 && i < 20 ? old_input_stats[i] : 0;
}
