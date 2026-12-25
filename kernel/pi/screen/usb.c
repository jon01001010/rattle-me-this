/* USB as NEos does it on its exo kernel: the driver is a module, usb.nb (CherryUSB and NEos's keyboard and mouse glue, written as NB),
 * and the kernel gives it the controller's registers, a transfer area and one firmware request, each only as far as the module's own
 * footer says (`mmio`, `dma`, `dma_regs`, `fw_tags`).
 *
 *   - What the module may do is decided by the proven crate `hardware` (is_given, write, wait, firmware, area_for, may_move, take,
 *     first), translated to C like the others. The crate `footer` reads the footer's numbers (grants). This file hands them to
 *     `hardware`, and does the read or write that it allows. NEos's own check is in shell/shell_host.c (hs_mmio_read and the functions after it); the crate is stricter in three
 *     places, which kernel/README.md lists.
 *   - How the kernel uses the module is NEos's: drivers/usb/usb_call.c (one call of the module by name for each poll) and
 *     init/kernel_main.c (usb_getc, mouse_poll: keys and the pointer out of the reports), copied with the kernel's own types taken
 *     out. The key map is NEos's drivers/usb/hid_keymap.c.
 * Nothing in this file is proven. */
#include "glue.h"
#include "canvas.h"
#include "input.h"
#include "fb.h"
#include "meter.h"

#define REGISTER(address) (*(volatile uint32_t*)(uintptr_t)(address))
#define DMB() __asm__ volatile("dmb sy" ::: "memory")
/* Memory as the controller sees it: the alias of RAM on the VideoCore's bus. */
#define BUS(p) ((uint32_t)(uintptr_t)(p) | 0xC0000000u)

/* ── What a module's footer gives it ────────────────────────────────── */
#define DMA_MOST (1u << 20)
static uint8_t area[DMA_MOST] __attribute__((aligned(64)));
static long area_owner = -1;
static uint32_t area_len;

/* The kernel's own list of the registers that hold a transfer: the DWC2 controller's sixteen host channels, each with the register
 * for the transfer's address (HCDMA) and the one for its size (HCTSIZ, the low 19 bits). */
#define PAIRS 16
static hardware_Pair pairs[PAIRS];
static hardware_Span spans[PAIRS];

/* What the footer gives (footer::grants), as hardware's checks take it. */
#define MMIO(g) REF(hardware_Range, (g)->f0.a, (g)->f1)
#define REGS(g) REF(hardware_Regs, (g)->f2.a, (g)->f3)
#define TAGS(g) REF(u32, (g)->f4.a, (g)->f5)
#define DMA(g) (g)->f6

/* What the footer gives, kept until any footer changes (dirty_seq counts every change): NEos keeps the numbers too, and looks on
 * every call whether the footer's text is still the same. */
static const footer_Grant* grant_of(size_t who) {
    static footer_Grant kept;
    static size_t kept_who;
    static uint32_t kept_seq;
    static int kept_any;
    if (kept_any && kept_who == who && kept_seq == dirty_seq) return &kept;
    kept = footer_grant(&mods[who]); kept_who = who; kept_seq = dirty_seq; kept_any = 1;
    return &kept;
}

/* The module is taken out: its area is nobody's, as in NEos. */
void usb_forget(size_t who) { if (area_owner == (long)who) area_owner = -1; }

static uint64_t hw_refused;
static void refuse(size_t who, const char* what, uint32_t v) {
    if (hw_refused++ >= 8) return;
    say("[hw] "); say_bytes((const uint8_t*)mods[who].name, mods[who].name_len); say(": "); say(what); say(" 0x");
    for (int shift = 28; shift >= 0; shift -= 4) put("0123456789abcdef"[v >> shift & 15]);
    say(" refused\n");
}

static uint64_t count_us(void) {
    uint64_t c, f;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(c));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return f ? c * 1000000ull / f : 0;
}

uint64_t hw_reads, hw_writes, hw_waits, hw_waited_us, hw_moves;

/* host_mmio_read(addr): a 32-bit register, if the footer gives it. */
static int32_t mmio_read(const struct call* c, int op) {
    (void)op;
    const footer_Grant* g = grant_of(c->caller);
    uint32_t addr = c->args[0];
    if (!hardware_is_given(MMIO(g), addr)) { refuse(c->caller, "read", addr); return 0; }
    hw_reads++;
    DMB();
    uint32_t v = REGISTER(addr);
    DMB();
#ifdef USB_DEAF_TEST
    /* For a test: no transfer ever ends, as when a real Pi's hub is not answered in time. QEMU has no such timing. */
    if (addr == 0x3F980014u) v &= ~(1u << 25);
#endif
    meter_read(addr, v);
    return (int32_t)v;
}

/* host_mmio_write(addr, value): a 32-bit register, if the footer gives it. A register that holds a transfer's address takes a place
 * in the module's transfer area, and the kernel writes where that is. */
static int32_t mmio_write(const struct call* c, int op) {
    (void)op;
    const footer_Grant* g = grant_of(c->caller);
    uint32_t addr = c->args[0], value = c->args[1];
    int mine = area_owner == (long)c->caller;
    hardware_Area a = {mine ? BUS(area) : 0, mine ? area_len : 0};
    hardware_Wrote w = hardware_write(MMIO(g), REGS(g), REF(hardware_Pair, pairs, PAIRS),
                                      MUT(hardware_Span, spans, PAIRS), a, c->caller, addr, value);
    if (w.tag != 0) {
        refuse(c->caller, w.u.v1.f0.tag == 0 ? "write" : w.u.v1.f0.tag == 1 ? "transfer address, at write" : "transfer outside its area, at write", addr);
        return 0;
    }
    hw_writes++;
    meter_write(w.u.v0.f0.f0, w.u.v0.f0.f1);
    DMB();
    REGISTER(w.u.v0.f0.f0) = w.u.v0.f0.f1;
    DMB();
    return 0;
}

/* host_mmio_wait(addr, mask, us): waits until the register has a bit of mask set, or us microseconds have passed (at most 10000),
 * and gives register & mask. */
static int32_t mmio_wait(const struct call* c, int op) {
    (void)op;
    const footer_Grant* g = grant_of(c->caller);
    uint32_t addr = c->args[0], mask = c->args[1], v;
    core_option_Option_of_u32 us = hardware_wait(MMIO(g), addr, c->args[2]);
    if (us.tag != 1) { refuse(c->caller, "wait", addr); return 0; }
    uint64_t start = count_us(), end = start + us.u.v1.f0;
    for (;;) {
        DMB();
        v = REGISTER(addr) & mask;
        if (v || count_us() >= end) break;
    }
    hw_waits++;
    hw_waited_us += count_us() - start;
    meter_wait_ends(v != 0);
    return (int32_t)v;
}

/* host_dma_open(bytes): 0, -1 no memory, -2 refused. The area is the kernel's memory, and byte N of the module's memory stands for
 * byte N of it. This image has one area, so one driver. */
static int32_t dma_open(const struct call* c, int op) {
    (void)op;
    const footer_Grant* g = grant_of(c->caller);
    uint32_t want = c->args[0];
    if (want > DMA_MOST || !hardware_area_for(DMA(g), want)) { refuse(c->caller, "transfer area of", want); return -2; }
    if (area_owner >= 0 && area_owner != (long)c->caller) return -1;
    if (area_owner == (long)c->caller && area_len >= want) return 0;
    area_owner = (long)c->caller;
    area_len = want;
    /* The module becomes the owner of the pairs of registers that its footer reaches, and each is set to an empty transfer at the
     * start of its area before the module goes on. */
    if (!hardware_take(MMIO(g), REF(hardware_Pair, pairs, PAIRS), MUT(hardware_Span, spans, PAIRS), c->caller)) {
        say("[hw] the transfer registers are another module's\n");
        area_owner = -1; area_len = 0;
        return -1;
    }
    hardware_Area a = {BUS(area), area_len};
    for (size_t i = 0; i < PAIRS; i++) {
        core_option_Option_of_hardware_Reset r = hardware_first(REF(hardware_Pair, pairs, PAIRS), REF(hardware_Span, spans, PAIRS), a, c->caller, i);
        if (r.tag != 1) continue;
        DMB();
        REGISTER(r.u.v1.f0.f0.f0) = r.u.v1.f0.f0.f1;
        REGISTER(r.u.v1.f0.f1.f0) = r.u.v1.f0.f1.f1;
        DMB();
    }
    return 0;
}

/* host_dma_put(addr, n): the module's bytes at addr go into the area. host_dma_get(addr, n): the area's bytes come into the
 * module's memory at addr. 0, or -1. */
static int32_t dma_move(const struct call* c, int put) {
    uint32_t addr = c->args[0], n = c->args[1];
    if (area_owner != (long)c->caller || !hardware_may_move(area_len, addr, n)) return -1;
    hw_moves++;
    if (put) {
        int answer = mem_get(c->caller, addr, area + addr, n) == 0 ? 0 : -1;
        cache_flush(area + addr, n);
        return answer;
    }
    cache_flush(area + addr, n);
    return mem_put(c->caller, addr, area + addr, n) == 0 ? 0 : -1;
}

/* host_fw_prop(tag, buf_addr, words): one firmware property tag through the mailbox. The reply's length in bytes, -1 if the firmware
 * did not answer, -2 if refused. */
static int32_t fw_prop(const struct call* c, int op) {
    (void)op;
    const footer_Grant* g = grant_of(c->caller);
    uint32_t tag = c->args[0], words = c->args[2];
    if (!hardware_firmware(TAGS(g), tag, words) || words < 1 || words > 32) { refuse(c->caller, "firmware tag", tag); return -2; }
    static volatile uint32_t __attribute__((aligned(64))) m[48];
    uint8_t req[32 * 4];
    if (mem_get(c->caller, c->args[1], req, words * 4) != 0) return -1;
    m[0] = (6 + words) * 4;
    m[1] = 0;
    m[2] = tag;
    m[3] = words * 4;
    m[4] = 0;
    for (uint32_t i = 0; i < words; i++) m[5 + i] = (uint32_t)req[i * 4] | (uint32_t)req[i * 4 + 1] << 8 | (uint32_t)req[i * 4 + 2] << 16 | (uint32_t)req[i * 4 + 3] << 24;
    m[5 + words] = 0;
    if (mbox_call(m) != 0 || !(m[4] & 0x80000000u)) return -1;
    for (uint32_t i = 0; i < words; i++) { uint32_t v = m[5 + i]; req[i * 4] = (uint8_t)v; req[i * 4 + 1] = (uint8_t)(v >> 8); req[i * 4 + 2] = (uint8_t)(v >> 16); req[i * 4 + 3] = (uint8_t)(v >> 24); }
    mem_put(c->caller, c->args[1], req, words * 4);
    return (int32_t)(m[4] & 0x7FFFFFFFu);
}

static int32_t dma_put(const struct call* c, int op) { (void)op; return dma_move(c, 1); }
static int32_t dma_get(const struct call* c, int op) { (void)op; return dma_move(c, 0); }

service_fn usb_service(const uint8_t* name, size_t len) {
    static const struct { const char* name; service_fn fn; } list[] = {
        {"host_mmio_read", mmio_read}, {"host_mmio_write", mmio_write}, {"host_mmio_wait", mmio_wait},
        {"host_dma_open", dma_open}, {"host_dma_put", dma_put}, {"host_dma_get", dma_get}, {"host_fw_prop", fw_prop},
    };
    for (size_t i = 0; i < sizeof list / sizeof list[0]; i++)
        if (strlen(list[i].name) == len && memcmp(list[i].name, name, len) == 0) return list[i].fn;
    return NULL;
}

void usb_start(void) {
    meter_start();
    for (uint32_t i = 0; i < PAIRS; i++) {
        pairs[i] = (hardware_Pair){0x3F980514u + 0x20u * i, 0x3F980510u + 0x20u * i, 0x7FFFFu};
        spans[i] = (hardware_Span){~0ull, 0, 0};
    }
}

/* ── The calls of the module: NEos's drivers/usb/usb_wire.h and usb_call.c ── */
typedef struct {
    uint32_t count[8];      /* timeouts naks hard reclaims xact stall babble toggle */
    int32_t last_err;
    int32_t given_up;       /* split reads given up (host_input_stats 13) */
    int32_t failed;         /* a check inside CherryUSB failed: USB is off */
    int32_t status_seq;
    char status[120];
} usb_wire_tail;

typedef struct {
    int32_t rc;             /* pi_kbd_poll's count, or pi_kbd_init's answer */
    int32_t code[8], down[8];
    uint8_t held[8];        /* the last report: modifiers, 0, six keys */
    int32_t state, dev, polls, ok, err;
    usb_wire_tail tail;
} usb_wire_kbd;

typedef struct {
    int32_t rc;             /* pi_mouse_poll's or pi_mouse_init's answer */
    int32_t x, y, buttons, wheel, pressed, released;
    int32_t state, dev, polls, ok, err;
    int32_t proto, report_bytes, wheel_bit, wheel_width;
    usb_wire_tail tail;
} usb_wire_mouse;

static usb_wire_kbd g_k;
static usb_wire_mouse g_m;
static int g_seq;
static int g_view_sent;
struct usb_times usb_times[4];
static const char* const kinds[4] = {"usb_kbd_init", "usb_kbd_poll", "usb_mouse_init", "usb_mouse_poll"};

static void tail(const usb_wire_tail* t) {
    input_stats[9] = (int)t->count[0]; input_stats[11] = (int)t->count[1];
    input_stats[10] = (int)t->count[2]; input_stats[12] = (int)t->count[3];
    input_stats[16] = (int)t->count[4]; input_stats[17] = (int)t->count[5];
    input_stats[18] = (int)t->count[6]; input_stats[19] = (int)t->count[7];
    input_stats[14] = t->last_err;
    input_stats[13] = t->given_up;
    if (t->status_seq != g_seq) {
        char s[sizeof t->status];
        memcpy(s, t->status, sizeof s);
        s[sizeof s - 1] = 0;
        g_seq = t->status_seq;
        /* NEos writes this line on the screen's bottom left. Here it goes to the serial line. */
        say("[usb status] "); say(s); say("\n");
    }
}

static long module_function(const char* fn, uint32_t params) {
    long f = function_named(name_id((const uint8_t*)fn, strlen(fn), 0));
    return f >= 0 && functions[f].f0 != 0 && shapes[f].f0 == params ? f : -1;
}

/* One call that fills a usb_wire_*: 1 and the module's answer, 0 while the module is not there. The room for the answer is in the
 * module's bridge, where NEos's shell puts it. */
static int ask(int kind, void* w, uint32_t size, int* rc) {
    long f = module_function(kinds[kind], 2);
    memset(w, 0, size);
    if (f < 0) return 0;
    uint32_t args[2] = {0, size};
    struct give gives[2] = {{w, w, size}, {0}};
    uint64_t steps = steps_taken, start = count_us();
    struct ran r = run_function(AS_KERNEL, f, args, 2, gives);
    uint64_t took = count_us() - start, did = steps_taken - steps;
    struct usb_times* t = &usb_times[kind];
    t->calls++; t->steps += did; t->us += took;
    if (took > t->worst_us) t->worst_us = took;
    if (did > t->worst_steps) t->worst_steps = did;
    if (r.how != RAN_DONE) {
        if (t->failed++ < 4) { say("[usb] "); say(kinds[kind]); say(" did not finish: "); say(ran_text(&r)); say("\n"); }
        return 0;
    }
    *rc = (int32_t)r.value;
    return 1;
}

static int pi_kbd_init(void) {
    usb_wire_kbd w;
    int rc;
    if (!ask(0, &w, sizeof w, &rc)) return -2;     /* no module yet */
    g_k = w;
    tail(&w.tail);
    return rc;
}

static int pi_kbd_poll(int* code, int* down, int max) {
    usb_wire_kbd w;
    int n;
    if (!ask(1, &w, sizeof w, &n) || n < 0) return 0;
    g_k = w;
    tail(&w.tail);
    if (n > max) n = max;
    if (n > 8) n = 8;
    for (int i = 0; i < n; i++) { code[i] = w.code[i]; down[i] = w.down[i]; }
    return n;
}

static void pi_kbd_set_leds(int leds) {
    long f = module_function("usb_kbd_leds", 1);
    uint32_t args[1] = {(uint32_t)leds};
    if (f >= 0) run_function(AS_KERNEL, f, args, 1, NULL);
}

/* The screen's size reaches the module once it is there. */
static void view_send(void) {
    if (g_view_sent) return;
    long f = module_function("usb_mouse_view", 2);
    uint32_t args[2] = {(uint32_t)canvas_width(), (uint32_t)canvas_height()};
    if (f >= 0 && run_function(AS_KERNEL, f, args, 2, NULL).how == RAN_DONE) g_view_sent = 1;
}

static int mouse_ask(int kind) {
    usb_wire_mouse w;
    int rc;
    view_send();
    if (!ask(kind, &w, sizeof w, &rc)) return -2;
    /* presses and a wheel turn not yet taken stay until they are */
    w.pressed |= g_m.pressed; w.released |= g_m.released; w.wheel += g_m.wheel;
    g_m = w;
    tail(&w.tail);
    return rc;
}

/* ── Keys and the pointer out of the reports: NEos's init/kernel_main.c and drivers/usb/hid_keymap.c ── */
static const char k_unshift[128] = {
    [0x04]='a',[0x05]='b',[0x06]='c',[0x07]='d',[0x08]='e',[0x09]='f',
    [0x0A]='g',[0x0B]='h',[0x0C]='i',[0x0D]='j',[0x0E]='k',[0x0F]='l',
    [0x10]='m',[0x11]='n',[0x12]='o',[0x13]='p',[0x14]='q',[0x15]='r',
    [0x16]='s',[0x17]='t',[0x18]='u',[0x19]='v',[0x1A]='w',[0x1B]='x',
    [0x1C]='y',[0x1D]='z',
    [0x1E]='1',[0x1F]='2',[0x20]='3',[0x21]='4',[0x22]='5',
    [0x23]='6',[0x24]='7',[0x25]='8',[0x26]='9',[0x27]='0',
    [0x28]='\n',  /* Enter */
    [0x29]=0x1B,  /* Esc  */
    [0x2A]='\b',  /* Backspace */
    [0x2B]='\t',  /* Tab  */
    [0x2C]=' ',   /* Space */
    [0x2D]='-', [0x2E]='=',
    [0x2F]='[', [0x30]=']',
    [0x31]='\\',
    [0x33]=';', [0x34]='\'',
    [0x35]='`',
    [0x36]=',', [0x37]='.', [0x38]='/',
};

static const char k_shifted[128] = {
    [0x04]='A',[0x05]='B',[0x06]='C',[0x07]='D',[0x08]='E',[0x09]='F',
    [0x0A]='G',[0x0B]='H',[0x0C]='I',[0x0D]='J',[0x0E]='K',[0x0F]='L',
    [0x10]='M',[0x11]='N',[0x12]='O',[0x13]='P',[0x14]='Q',[0x15]='R',
    [0x16]='S',[0x17]='T',[0x18]='U',[0x19]='V',[0x1A]='W',[0x1B]='X',
    [0x1C]='Y',[0x1D]='Z',
    [0x1E]='!',[0x1F]='@',[0x20]='#',[0x21]='$',[0x22]='%',
    [0x23]='^',[0x24]='&',[0x25]='*',[0x26]='(',[0x27]=')',
    [0x28]='\n',[0x29]=0x1B,[0x2A]='\b',[0x2B]='\t',[0x2C]=' ',
    [0x2D]='_', [0x2E]='+',
    [0x2F]='{', [0x30]='}',
    [0x31]='|',
    [0x33]=':', [0x34]='"',
    [0x35]='~',
    [0x36]='<', [0x37]='>', [0x38]='?',
};

static int hid_to_ascii(int hid_code, int modifier) {
    if (hid_code < 0 || hid_code >= 128) return 0;
    int shift = (modifier & 0x22) != 0;   /* L/R Shift */
    int ctrl  = (modifier & 0x11) != 0;   /* L/R Ctrl */
    char c = shift ? k_shifted[hid_code] : k_unshift[hid_code];
    if (c == 0) return 0;
    if (ctrl && c >= 'a' && c <= 'z') return c - 'a' + 1;   /* Ctrl-letter */
    if (ctrl && c >= 'A' && c <= 'Z') return c - 'A' + 1;
    return (unsigned char)c;
}

/* USB is started a few seconds after power-on: the hub and anything plugged into it need that long before they answer. */
#ifndef USB_START_MS
#define USB_START_MS 4000
#endif
static int g_caps;
static int g_usb_rc = -99;          /* 0 keyboard found, -1 no USB, -2 none yet */
static int g_mouse_rc = -99;

static int32_t now_ms(void) { return (int32_t)(milliseconds() & 0x7fffffff); }

/* Called every idle slice once the USB stack is running. */
static void mouse_poll(void) {
    static int32_t next_look;
    if (g_usb_rc == -99 || g_usb_rc == -1 || g_mouse_rc == -1) return;
    if (g_mouse_rc != 0) {
        int32_t now = now_ms();
        if (now < next_look) return;
        next_look = now + 500;
        int rc = mouse_ask(2);
        if (rc != g_mouse_rc) {
            g_mouse_rc = rc;
            if (rc == 0) { say("[usb] mouse found, "); say_number(milliseconds()); say(" ms since the start\n"); }
        }
        input_stats[6] = rc;
        if (rc != 0) return;
    }
    int rc = mouse_ask(3);
    if (rc != -2 && rc < 0) { g_mouse_rc = -1; return; }
    int wheel = g_m.wheel, pr = g_m.pressed, rl = g_m.released;
    g_m.pressed = g_m.released = 0;
    g_m.wheel = 0;
    /* NEos's pointer_set is called on every poll, and makes the pointer "present" at the first. Here a report has to have come
     * first, or the pointer would be shown in an image that has only the stand-in. */
    if (g_m.ok) input_pointer_set(g_m.x, g_m.y, g_m.buttons, pr, rl, wheel);
    input_stats[6] = g_m.state == 3 ? 0 : -2;
    input_stats[7] = g_m.ok;
    input_stats[8] = g_m.err;
    if (g_m.state != 3) g_mouse_rc = -2;
}

int usb_is_up(void) { return g_usb_rc == 0 || g_mouse_rc == 0; }

static int q[8], qn;       /* keys that came and are not taken yet */
static int g_between;      /* usb_between is asking */
static int g_round;        /* a round is under way */
static uint32_t g_asked;   /* microseconds() when the module was asked last */

/* One round: the keyboard is asked, its keys go to `q`, and the pointer is asked. */
static void usb_round(void) {
    static int32_t next_look;
    if (g_usb_rc == -1) return;
    /* Asked from inside desktop_pump: what is there already. NEos calls the module here too, but as machine code. Here finding the
     * devices can take seconds, and the picture does not wait for it; once they are found, usb_between asks. */
    if (acts_n && !g_between) return;
    /* NEos's kernel asks twice a second for a module that may still come from the card. Here no module comes later: without the
     * USB module in the image nothing is asked, and host_input_stat goes on saying "USB not started". */
    if (g_usb_rc == -99 && module_function(kinds[0], 2) < 0) return;
    if (g_usb_rc != 0) {
        int32_t now = now_ms();
        if (now < USB_START_MS || now < next_look) return;
        next_look = now + 500;                 /* look twice a second */
        int rc = pi_kbd_init();
        if (rc != g_usb_rc) {
            g_usb_rc = rc;
            say("[usb] "); say(rc == 0 ? "keyboard found" : rc == -1 ? "no USB controller" : "looking for a keyboard");
            say(", "); say_number(milliseconds()); say(" ms since the start\n");
        }
        input_stats[0] = rc;
        if (rc != 0) { mouse_poll(); return; }
    }
    g_round = 1;
    int code[4], down[4];
    int n = pi_kbd_poll(code, down, 4);
    for (int k = 0; k < n && qn < 8; k++) {
        if (!down[k]) continue;
        int c, hid = code[k];
        int shift = g_k.held[0] & 0x22;
        if      (hid == 0x52) c = 1;
        else if (hid == 0x51) c = 2;
        else if (hid == 0x4F) c = shift ? 261 : 3;  /* Shift-Right: 261 */
        else if (hid == 0x50) c = shift ? 260 : 4;  /* Shift-Left: 260 */
        else if (hid == 0x4A) c = 256;              /* Home */
        else if (hid == 0x4D) c = 257;              /* End */
        else if (hid == 0x4B) c = 258;              /* Page Up */
        else if (hid == 0x4E) c = 259;              /* Page Down */
        else if (hid == 0x28 || hid == 0x58) c = 13;       /* Enter, keypad Enter */
        else if (hid == 0x4C) c = 262;                      /* Delete (Backspace is 8; 127 from a serial terminal) */
        else if (hid >= 0x59 && hid <= 0x61) c = '1' + (hid - 0x59);  /* keypad */
        else if (hid == 0x62) c = '0';
        else if (hid == 0x63) c = '.';
        else if (hid == 0x54) c = '/';
        else if (hid == 0x55) c = '*';
        else if (hid == 0x56) c = '-';
        else if (hid == 0x57) c = '+';
        else if (hid == 0x39) {                     /* Caps Lock: letters flip */
            g_caps = !g_caps;
            pi_kbd_set_leds(g_caps ? 2 : 0);
            c = 0;
        } else {
            int mod = g_k.held[0];
            if (g_caps && hid >= 0x04 && hid <= 0x1D)       /* a letter: */
                mod = (mod & 0x22) ? (mod & ~0x22) : (mod | 0x02);  /* shift flips */
            c = hid_to_ascii(hid, mod);
        }
        if (c > 0) { q[qn++] = c; usb_keys++; input_stats[3]++; }
    }
    input_stats[0] = g_k.state == 3 ? 0 : g_k.state == 2 ? -1 : -2;
    input_stats[1] = g_k.ok; input_stats[2] = g_k.err;
    if (g_k.state != 3) g_usb_rc = -2;  /* keyboard went away: look again */
    mouse_poll();
    g_asked = microseconds();
    g_round = 0;
}

/* The next key from the USB keyboard, or -1. The pointer is polled on the way. */
int usb_getc(void) {
    if (qn == 0) usb_round();
    if (qn > 0) { int c = q[0]; qn--; for (int i = 0; i < qn; i++) q[i] = q[i + 1]; return c; }
    return -1;
}

/* While another module runs: run.c calls this each time that module asks for a native function. The USB module starts its next read
 * as one ends, and the hub keeps its answer for about a quarter of a millisecond. A pump that draws takes far longer, and NEos has
 * other cores for that; here there is one. So the module is asked from inside the pump too, once USB_BETWEEN_US have passed, unless
 * it is itself among the functions that are open. What came waits in `q` and in the pointer's state, as between two pumps. */
#ifndef USB_BETWEEN_US
#define USB_BETWEEN_US 120
#endif
void usb_between(void) {
#ifdef USB_BETWEEN
    if (g_round || g_between || g_usb_rc != 0 || qn >= 4) return;
    if ((uint32_t)(microseconds() - g_asked) < USB_BETWEEN_US) return;
    long f = module_function(kinds[1], 2);
    if (f < 0 || run_has_module(functions[f].f0)) return;
    g_between = 1;
    usb_round();
    g_between = 0;
#endif
}

uint64_t usb_keys;

void usb_report(void) {
    if (!usb_times[0].calls) return;
    say("USB, through the module usb:\n");
    for (int k = 0; k < 4; k++) {
        const struct usb_times* t = &usb_times[k];
        if (!t->calls) continue;
        say("  "); say(kinds[k]); say(": "); say_number(t->calls); say(" calls, on average "); say_number(t->steps / t->calls); say(" steps and ");
        say_number(t->us / t->calls); say(" us, the longest "); say_number(t->worst_us); say(" us, the most steps "); say_number(t->worst_steps);
        if (t->failed) { say(", "); say_number(t->failed); say(" DID NOT FINISH"); }
        say("\n");
    }
    say("  registers: "); say_number(hw_reads); say(" reads, "); say_number(hw_writes); say(" writes, "); say_number(hw_waits); say(" waits of ");
    say_number(hw_waited_us / 1000); say(" ms in all, "); say_number(hw_moves); say(" copies to and from the transfer area, "); say_number(hw_refused);
    say(" refused\n");
    say("  keyboard: state "); say_signed(g_k.state); say(", "); say_signed(g_k.ok); say(" reports, "); say_signed(g_k.err); say(" errors, ");
    say_number(usb_keys); say(" keys; mouse: state "); say_signed(g_m.state); say(", "); say_signed(g_m.ok); say(" reports, "); say_signed(g_m.err); say(" errors\n");
}
