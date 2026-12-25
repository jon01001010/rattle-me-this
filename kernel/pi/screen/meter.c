/* Only in an image built with -DMETER: how long the USB driver module takes to answer the hub, measured on the device and shown over
 * the screen's top. QEMU has no split transactions, so only a real Pi has anything to show here.
 *
 * A keyboard or a mouse behind the hub is read in two parts. The start-split asks the hub, and the complete-split fetches the answer,
 * which the hub drops after a few eighths of a millisecond.
 *   hub    from a start-split's write to HCCHAR to that of its first complete-split. This is what the hub sees.
 *   round  from the end of the module's wait for an interrupt to the write of the complete-split. This is what the kernel can make
 *          faster. A complete-split that no wait came before (its interrupt was there when the poll began) has no round.
 * And what the processor did in the rounds, by its own counters: cycles, instructions, what the caches did not have. */
#ifdef METER
#include "glue.h"
#include "input.h"
#include "meter.h"

enum { CYCLES, INSTRUCTIONS, L1D, L1I, L2, BRANCHES, COUNTS };
static const uint32_t events[COUNTS] = {0, 0x08, 0x03, 0x01, 0x17, 0x10};

static uint64_t now_ns10(void) {      /* tenths of a microsecond */
    uint64_t c, f;
    __asm__ volatile("isb\n mrs %0, cntpct_el0" : "=r"(c));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
    return f ? c * 10000000ull / f : 0;
}

static void look(uint32_t v[COUNTS]) {
    uint64_t c;
    __asm__ volatile("isb\n mrs %0, pmccntr_el0" : "=r"(c)); v[CYCLES] = (uint32_t)c;
    __asm__ volatile("mrs %0, pmevcntr0_el0" : "=r"(c)); v[1] = (uint32_t)c;
    __asm__ volatile("mrs %0, pmevcntr1_el0" : "=r"(c)); v[2] = (uint32_t)c;
    __asm__ volatile("mrs %0, pmevcntr2_el0" : "=r"(c)); v[3] = (uint32_t)c;
    __asm__ volatile("mrs %0, pmevcntr3_el0" : "=r"(c)); v[4] = (uint32_t)c;
    __asm__ volatile("mrs %0, pmevcntr4_el0" : "=r"(c)); v[5] = (uint32_t)c;
}

/* The processor has six counters (QEMU's may have fewer: those say 0). */
static int counters;
void meter_start(void) {
    uint64_t v;
    __asm__ volatile("mrs %0, pmcr_el0" : "=r"(v));
    counters = (int)(v >> 11 & 31);
    if (counters < 5) return;
    __asm__ volatile("msr pmevtyper0_el0, %0" :: "r"((uint64_t)events[1]));
    __asm__ volatile("msr pmevtyper1_el0, %0" :: "r"((uint64_t)events[2]));
    __asm__ volatile("msr pmevtyper2_el0, %0" :: "r"((uint64_t)events[3]));
    __asm__ volatile("msr pmevtyper3_el0, %0" :: "r"((uint64_t)events[4]));
    __asm__ volatile("msr pmevtyper4_el0, %0" :: "r"((uint64_t)events[5]));
    __asm__ volatile("msr pmccfiltr_el0, xzr");
    __asm__ volatile("msr pmcntenset_el0, %0" :: "r"((uint64_t)(1u << 31 | 31u)));
    __asm__ volatile("msr pmcr_el0, %0\n isb" :: "r"((uint64_t)7));      /* on, and all from 0 */
}

struct times { uint64_t n, sum, least, most; };
static struct times hub, rounds;
static uint64_t under[5];             /* hub: under 125, 250, 375, 500 us, and more */
static uint64_t sums[COUNTS], splits, unwaited, round_turns;
static uint64_t started[16], woke;
static uint32_t splt[16], at_wake[COUNTS];
static uint64_t woke_turns;
static int armed;

static void note(struct times* t, uint64_t v) {
    if (!t->n || v < t->least) t->least = v;
    if (v > t->most) t->most = v;
    t->n++; t->sum += v;
}

void meter_wait_ends(int has_bit) {
    armed = has_bit;
    if (!has_bit) return;
    woke = now_ns10();
    woke_turns = turns_taken;
    if (counters >= 5) look(at_wake);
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
    if (!(splt[channel] >> 16 & 1)) { started[channel] = now; splits++; return; }
    if (!started[channel]) return;                        /* asked again: the first time counts */
    uint64_t took = now - started[channel];
    started[channel] = 0;
    note(&hub, took);
    under[took < 1250 ? 0 : took < 2500 ? 1 : took < 3750 ? 2 : took < 5000 ? 3 : 4]++;
    if (!armed) { unwaited++; return; }
    armed = 0;
    note(&rounds, now - woke);
    round_turns += turns_taken - woke_turns;
    if (counters < 5) return;
    uint32_t v[COUNTS];
    look(v);
    for (int i = 0; i < COUNTS; i++) sums[i] += (uint32_t)(v[i] - at_wake[i]);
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
static void add_times(int r, const char* name, const struct times* t) {
    add(r, name); add_number(r, t->least / 10); add(r, " least, "); add_number(r, t->n ? t->sum / t->n / 10 : 0); add(r, " average, ");
    add_number(r, t->most / 10); add(r, " most us, "); add_number(r, t->n); add(r, " times");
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
        col = 0; add_times(1, "hub   ", &hub);
        if (hub.n) {
            add(1, "; <125 "); add_number(1, under[0] * 100 / hub.n); add(1, "% <250 "); add_number(1, under[1] * 100 / hub.n); add(1, "% <375 ");
            add_number(1, under[2] * 100 / hub.n); add(1, "% <500 "); add_number(1, under[3] * 100 / hub.n); add(1, "% more "); add_number(1, under[4] * 100 / hub.n); add(1, "%");
        }
        col = 0; add_times(2, "round ", &rounds); add(2, "; not waited for "); add_number(2, unwaited);
        uint64_t n = rounds.n ? rounds.n : 1;
        col = 0; add(3, "a round: "); add_number(3, sums[CYCLES] / n); add(3, " cycles, "); add_number(3, sums[INSTRUCTIONS] / n); add(3, " instr, turns ");
        add_number(3, round_turns / n); add(3, "; misses L1D "); add_number(3, sums[L1D] / n); add(3, ", L1I "); add_number(3, sums[L1I] / n);
        add(3, ", L2 "); add_number(3, sums[L2] / n); add(3, ", branch "); add_number(3, sums[BRANCHES] / n);
        add(3, "; "); add_number(3, rounds.sum ? sums[CYCLES] * 10 / rounds.sum : 0); add(3, " MHz");
    }
    return text[r];
}
#endif
