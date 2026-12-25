/* What a person sees before the desktop: a line of text and a bar on the screen, and the green light. The serial line says more, but
 * most people have no cable on it. Drawn straight into the framebuffer, as NEos's neos_status is. After an exception or a refusal, all
 * that goes to the serial line is on the screen too (boot_echo). Nothing here is proven. */
#include "glue.h"
#include "fb.h"
#include "canvas.h"
#include "input.h"
#include "meter.h"
#include "neos/font_8x16.h"

extern struct fb screen_fb;

#define GPFSEL2 (*(volatile uint32_t*)0x3f200008ul)
#define GPSET0 (*(volatile uint32_t*)0x3f20001cul)
#define GPCLR0 (*(volatile uint32_t*)0x3f200028ul)
#define LIGHT 29u                       /* the 3B+'s green light, on when high */

static int echoing, echo_x, echo_y;

void boot_light(int on) {
    if (on) GPSET0 = 1u << LIGHT; else GPCLR0 = 1u << LIGHT;
}

void boot_light_start(void) {
    GPFSEL2 = (GPFSEL2 & ~(7u << 27)) | (1u << 27);
    boot_light(1);
}

static void box(int x, int y, int w, int h, uint32_t colour) {
    for (int j = y < 0 ? 0 : y; j < y + h && j < screen_fb.height; j++) {
        volatile uint32_t* row = (volatile uint32_t*)(void*)(screen_fb.pixels + (size_t)j * (size_t)screen_fb.pitch);
        for (int i = x < 0 ? 0 : x; i < x + w && i < screen_fb.width; i++) row[i] = colour;
    }
}

static void letter(int x, int y, char c, uint32_t ink, uint32_t paper) {
    if (c < FONT_FIRST || c > FONT_LAST || x < 0 || y < 0 || x + 8 > screen_fb.width || y + 16 > screen_fb.height) return;
    for (int j = 0; j < 16; j++) {
        volatile uint32_t* row = (volatile uint32_t*)(void*)(screen_fb.pixels + (size_t)(y + j) * (size_t)screen_fb.pitch);
        uint8_t bits = font_8x16[c - FONT_FIRST][j];
        for (int i = 0; i < 8; i++) row[x + i] = bits & (0x80u >> i) ? ink : paper;
    }
}

static int words(int x, int y, const char* text, size_t len) {
    for (size_t i = 0; i < len && text[i]; i++, x += 8) letter(x, y, text[i], 0xffe0e0f0u, 0xff000000u);
    return x;
}

/* `what NAME`, and a bar that is done/total long. The light changes each time, so it flickers while the start goes on. */
void boot_step(const char* what, const char* name, size_t len, size_t done, size_t total) {
    static size_t drawn;
    boot_light((int)(done & 1));
    if (!screen_fb.pixels || echoing) return;
    int left = 40, wide = screen_fb.width - 80, y = screen_fb.height / 2;
    if (!drawn++) words(left, y - 60, "NEos modules on the Rattle kernel", 99);
    box(left, y - 20, wide, 16, 0xff000000u);
    words(words(left, y - 20, what, 99) + 8, y - 20, name, len);
    int bar = total ? (int)((size_t)wide * done / total) : 0;
    box(left, y + 4, bar, 8, 0xff00a0ffu);
    box(left + bar, y + 4, wide - bar, 8, 0xff303038u);
}

/* From here on, what is said on the serial line is at the screen's top too. */
void boot_echo(void) {
    if (!screen_fb.pixels || echoing) return;
    box(0, 0, screen_fb.width, 100, 0xff000080u);
    boot_light(1);
    echoing = 1; echo_x = 8; echo_y = 8;
}

/* The desktop's first minutes: the last two lines of the serial line's log are over the screen's top, so that a photo of the screen
 * says what happens, as NEos's status line does. After LOG_MS it goes, unless a pump failed. */
#ifndef LOG_MS
#define LOG_MS 120000
#endif
#define LOG_ROWS 2
#ifdef METER_SHOWN
#define SHOWN_ROWS METER_ROWS
#else
#define SHOWN_ROWS LOG_ROWS
#endif
static char row[LOG_ROWS][161], coming[161];
static int coming_n, log_on, log_new, log_kept;
static uint64_t log_until;

void boot_log_start(void) { log_on = LOG_MS > 0; log_new = 1; log_until = milliseconds() + LOG_MS; }
void boot_log_keep(void) { log_kept = 1; }

void boot_log_show(void) {
    static uint64_t next;
    if (!log_on || echoing || !screen_fb.pixels) return;
    uint64_t now = milliseconds();
#ifdef METER_SHOWN
    /* What was measured, over the top of the screen for as long as the image runs, unless a pump failed: then the log. Drawing it
     * takes time between two polls of USB, so it is asked for with -DMETER_SHOWN; without, the terminal's `read meter` prints it. */
    if (!log_kept) {
        if (now < next) return;
        next = now + 500;
        box(0, 0, screen_fb.width, SHOWN_ROWS * 16, 0xff000000u);
        for (int i = 0; i < SHOWN_ROWS; i++) { const char* text = meter_text(i); words(4, i * 16, text, 161); }
        return;
    }
#endif
    if (!log_kept && now >= log_until) { log_on = 0; canvas_all(); canvas_show(); cursor_show(); return; }
    if (!log_new && now < next) return;
    next = now + 500; log_new = 0;
    box(0, 0, screen_fb.width, LOG_ROWS * 16, 0xff000000u);
    for (int i = 0; i < LOG_ROWS; i++) words(4, i * 16, row[i], sizeof row[i]);
}

static void log_put(char c) {
    if (c == '\r') return;
    if (c != '\n') { if (coming_n < 160) coming[coming_n++] = c; return; }
    coming[coming_n] = 0;
    /* CherryUSB's own talk is long and says little: its errors are kept. */
    int dull = coming_n < 4 || (coming_n > 17 && memcmp(coming, "[module usb] [I/", 16) == 0);
    coming_n = 0;
    if (dull) return;
    memcpy(row[0], row[1], sizeof row[0]);
    memcpy(row[1], coming, sizeof row[1]);
    log_new = 1;
}

void boot_put(char c) {
    if (!echoing) { log_put(c); return; }
    if (c == '\r') return;
    if (c == '\n' || echo_x + 16 > screen_fb.width) { echo_x = 8; echo_y += 16; if (echo_y > 80) echo_y = 80; if (c == '\n') return; }
    letter(echo_x, echo_y, c, 0xffffffffu, 0xff000080u);
    echo_x += 8;
}
