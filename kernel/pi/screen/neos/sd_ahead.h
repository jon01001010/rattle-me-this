/* sd_ahead.h: the card read a piece ahead (2027-01-02).
 *
 * storage.nb asks for 8 sectors (4 KB) a call; on the person's card about
 * 0.4 ms of each such read is the card's answer and the command that ends the
 * run, 0.65 ms the bytes. Who reads on where the last read ended is given the
 * next pieces out of one longer read: 16 sectors, then 32, then 64 at a time.
 * One file read on and on gains; a read here and one there costs nothing more
 * (two in a row are needed).
 *
 * What is kept is thrown away by any write that touches it and by a card
 * started again. Nothing is written later: writes go straight through.
 * drivers/rpi/pi_sdhost.c uses it; tests/test_sdahead.c tries it against a
 * plain card. The caller sees to it that one core at a time is in here (as
 * for the controller itself). */
#ifndef SD_AHEAD_H
#define SD_AHEAD_H
#include <stdint.h>
#include <string.h>

#define AHEAD_MOST 64                   /* sectors kept: 32 KB */

typedef int (*sd_read_fn)(uint64_t lba, uint32_t count, void* buf);

typedef struct {
    uint64_t at, next;                  /* the first sector kept; where the last read ended */
    uint32_t n, step;                   /* how many are kept; how many the next longer read takes */
    uint32_t data[AHEAD_MOST * 128];
} sd_ahead;

static void ahead_forget(sd_ahead* a) { a->n = 0; a->step = 0; a->next = ~(uint64_t)0; }

/* sectors lba .. lba + count are written now */
static void ahead_written(sd_ahead* a, uint64_t lba, uint32_t count) {
    if (a->n && lba < a->at + a->n && a->at < lba + count) a->n = 0;
}

/* count sectors from lba on into buf, out of what is kept or through read;
 * total: the card's sectors (never read past). 0, or read's failure */
static int ahead_read(sd_ahead* a, sd_read_fn read, uint64_t total, uint64_t lba, uint32_t count, void* buf) {
    uint8_t* p = (uint8_t*)buf;
    int on = lba == a->next;            /* goes on where the last one ended */
    a->next = lba + count;
    if (a->n && lba >= a->at && lba < a->at + a->n) {
        uint32_t k = (uint32_t)(a->at + a->n - lba);
        if (k > count) k = count;
        memcpy(p, (uint8_t*)a->data + (lba - a->at) * 512, k * 512u);
        lba += k; p += k * 512u; count -= k;
        if (!count) return 0;
    }
    if (!on) a->step = 0;
    if (on && count < AHEAD_MOST) {
        uint32_t want = a->step < 8 ? 16 : a->step;
        if (want < count) want = AHEAD_MOST;
        if (lba < total && want > total - lba) want = (uint32_t)(total - lba);
        if (want > count) {
            a->n = 0;
            if (read(lba, want, a->data) == 0) {
                a->at = lba; a->n = want;
                a->step = want * 2 > AHEAD_MOST ? AHEAD_MOST : want * 2;
                memcpy(p, a->data, count * 512u);
                return 0;
            }
            a->step = 0;                /* not had: only what was asked for */
        }
    }
    return read(lba, count, p);
}
#endif
