/* Only in an image built with -DMETER: how long the USB driver module takes to answer the hub, measured on the device and shown over
 * the screen's top. QEMU has no split transactions, so only a real Pi has anything to show here.
 *
 * A keyboard or a mouse behind the hub is read in two parts. The start-split asks the hub, and the complete-split fetches the answer,
 * which the hub drops after a few eighths of a millisecond.
 *   first asked   from a start-split's write to HCCHAR to that of its first complete-split. This is what the hub sees.
 *   our part      of that, from the end of the module's last wait for an interrupt. This is what the kernel can make faster.
 *   hub said      what the hub answered to each complete-split, by how long after the start-split it was asked: ok (a report, or
 *                 nothing new), or "not yet". After two frames of "not yet" the module gives the read up.
 * (The first card with this showed the processor's counters too: 1.4 GHz and 0.9 instructions a cycle. The caches are not the matter.) */
#ifdef METER
#include "glue.h"
#include "input.h"
#include "meter.h"

static uint64_t now_ns10(void) {      /* tenths of a microsecond */
    uint64_t c, f;
    __asm__ volatile("isb\n mrs %0, cntpct_el0" : "=r"(c));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return f ? c * 10000000ull / f : 0;
}

void meter_start(void) {}

/* Per channel: when its start-split was written, how often its complete-split was asked since, and the ask whose answer is awaited. */
static uint64_t started[16], woke, splits, unwaited, least_asked, least_ours;
static uint32_t splt[16], tries[16];
static int awaited[16];               /* the bucket of that ask, or 0: none; 1 + bucket */
static uint64_t asked[5], ours[5];    /* the first ask: after the start-split, and after the wait's end, by time */
static uint64_t said_ok[6], said_not_yet[6], with_data, nothing_new, errors, asks;

static int bucket(uint64_t tenths, int n, const uint16_t* ends) {
    int b = 0;
    while (b < n - 1 && tenths >= (uint64_t)ends[b] * 10) b++;
    return b;
}
static const uint16_t asked_ends[4] = {125, 250, 375, 500}, ours_ends[4] = {60, 125, 190, 250}, said_ends[5] = {125, 250, 375, 500, 1000};

void meter_wait_ends(int has_bit) {
    if (has_bit) woke = now_ns10();
}

/* What the controller says of a channel (HCINT): the hub's answer to the complete-split that is awaited. */
void meter_read(uint32_t address, uint32_t value) {
    if (address < 0x3F980500u || address >= 0x3F980700u || address % 0x20 != 8) return;
    uint32_t channel = (address - 0x3F980500u) / 0x20;
    if (!awaited[channel] || !(value & 0x7d9)) return;
    int b = awaited[channel] - 1;
    awaited[channel] = 0;
    if (value & 1u << 6) { said_not_yet[b]++; return; }
    if (value & 1) { said_ok[b]++; with_data++; return; }
    if (value & 1u << 4) { said_ok[b]++; nothing_new++; return; }
    errors++;
}

void meter_write(uint32_t address, uint32_t value) {
    if (address < 0x3F980500u || address >= 0x3F980700u) return;
    uint32_t channel = (address - 0x3F980500u) / 0x20, which = address % 0x20;
    if (which == 4) { splt[channel] = value; return; }
#ifdef METER_TEST
    /* For QEMU, which has no splits: every second read counts as a complete-split, so that the counting itself can be looked at. */
    static uint32_t second[16];
    if (which == 0 && value >> 31) splt[channel] = 1u << 31 | (second[channel]++ & 1) << 16;
#endif
    if (which != 0 || !(value >> 31) || value >> 30 & 1 || !(splt[channel] >> 31)) return;     /* it starts, isn't stopped, is a split */
    if ((value >> 18 & 3) != 3) return;                                                        /* a keyboard's or a mouse's kind of read */
    uint64_t now = now_ns10();
    if (!(splt[channel] >> 16 & 1)) { started[channel] = now; tries[channel] = 0; awaited[channel] = 0; splits++; return; }
    if (!started[channel]) return;
    uint64_t took = now - started[channel];
    asks++;
    awaited[channel] = 1 + bucket(took, 6, said_ends);
    if (tries[channel]++) return;                         /* asked again: the first time is what is timed */
    asked[bucket(took, 5, asked_ends)]++;
    if (!least_asked || took < least_asked) least_asked = took;
    if (woke <= started[channel]) { unwaited++; return; }
    uint64_t mine = now - woke;
    ours[bucket(mine, 5, ours_ends)]++;
    if (!least_ours || mine < least_ours) least_ours = mine;
}

/* The text, made without the serial line. */
static char text[METER_ROWS][161];
static int col;
static void add(int r, const char* s) { while (*s && col < 160) text[r][col++] = *s++; text[r][col] = 0; }
static void add_number(int r, uint64_t v) {
    char d[21]; int n = 20; d[20] = 0;
    do { d[--n] = (char)('0' + v % 10); v /= 10; } while (v);
    add(r, d + n);
}
static void add_shares(int r, const uint64_t* v, const uint16_t* ends) {
    uint64_t n = v[0] + v[1] + v[2] + v[3] + v[4];
    if (!n) n = 1;
    for (int i = 0; i < 5; i++) {
        if (i < 4) { add(r, " <"); add_number(r, ends[i]); } else add(r, " more");
        add(r, " "); add_number(r, v[i] * 100 / n); add(r, "%");
    }
}

#ifndef METER_NAME
#define METER_NAME "timing"
#endif
const char* meter_text(int r) {
    static uint64_t next, was_splits, was_given_up, percent, last;
    uint64_t now = milliseconds();
    if (r == 0 && now >= next) {
        next = now + 500;
        uint64_t up = (uint64_t)(uint32_t)input_stats[13];
        if (now - last >= 5000) {     /* of the last 5 seconds */
            uint64_t s = splits - was_splits, g = up - was_given_up;
            percent = s ? g * 100 / s : 0;
            last = now; was_splits = splits; was_given_up = up;
        }
        col = 0; add(0, METER_NAME ": "); add_number(0, percent); add(0, "% too late in the last 5 s; all: "); add_number(0, up); add(0, " of "); add_number(0, splits);
        add(0, "; keys "); add_number(0, usb_keys); add(0, ", mouse "); add_number(0, (uint64_t)(uint32_t)input_stats[7]);
        col = 0; add(1, " first asked, us after the start:"); add_shares(1, asked, asked_ends); add(1, "; least "); add_number(1, least_asked / 10);
        col = 0; add(2, " our part of that, us:"); add_shares(2, ours, ours_ends); add(2, "; least "); add_number(2, least_ours / 10);
        add(2, "; no wait before "); add_number(2, unwaited);
        col = 0; add(3, " hub said ok/not yet, by us:");
        for (int i = 0; i < 6; i++) {
            if (i < 5) { add(3, " <"); add_number(3, said_ends[i]); } else add(3, " more");
            add(3, " "); add_number(3, said_ok[i]); add(3, "/"); add_number(3, said_not_yet[i]);
        }
        col = 0; add(4, " asks "); add_number(4, asks); add(4, " for "); add_number(4, splits); add(4, " reads; ok with data "); add_number(4, with_data);
        add(4, ", nothing new "); add_number(4, nothing_new); add(4, "; errors "); add_number(4, errors);
    }
    return text[r];
}
#endif
