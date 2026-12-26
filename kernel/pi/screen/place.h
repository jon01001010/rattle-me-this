/* place.h: NEos's nb/nb_place.h (at 9bdde094), copied. Changed here: the text has a length and no 0 at its end, and the reason is
 * put together without snprintf, which this kernel does not have. */
/* nb_place.h: DATA LINES. A module's starting memory, written in its
 * text and put in place by the loader, with no copying code in the
 * module (the person, 2026-12-01: "yes on the todo, it was an issue with
 * doom, 50+ million"; 2026-12-24: "Yes to data").
 *
 * In the module's header (the `//` lines before its code), a line a
 * block:
 *
 *     // place: NAME ADDRESS BYTES hex
 *     // place: NAME ADDRESS BYTES text
 *
 * the data block NAME (`// data NAME` ... `// end NAME`), read as hex
 * (pairs of hex digits, anything else passed over) or as text (each
 * character its byte, \xx one byte, line ends are not bytes), is BYTES
 * bytes that start at ADDRESS (decimal) of the module's memory. Done
 * before the module's first call, its init's too, and again each time
 * the module is built again.
 *
 * The same text for the shell (which reads a block from memory or from
 * the module's file) and for the tests (tests/place_text.h). */
#ifndef NB_PLACE_H
#define NB_PLACE_H
#include <stdint.h>
#include <stddef.h>

#ifndef NB_PLACE_PIECE
#define NB_PLACE_PIECE 1024
#endif

/* bytes off .. of a block's text into out: how many, 0 at its end, -1 no
 * such block */
typedef int (*nb_place_read)(void* u, const char* block, uint32_t off, char* out, uint32_t n);
/* n bytes at addr of the module's memory: 0, or not 0 (outside it) */
typedef int (*nb_place_write)(void* u, uint32_t addr, const uint8_t* p, size_t n);

static int nb_place_hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* One block: 0; -1 no such block; -2 it holds fewer bytes than said; -3
 * outside the module's memory. A longer block: its first `bytes`. */
static int nb_place_block(const char* name, uint32_t addr, uint32_t bytes, int hex,
                          nb_place_read rd, nb_place_write wr, void* u) {
    char in[NB_PLACE_PIECE];
    uint8_t out[NB_PLACE_PIECE];
    uint32_t off = 0, done = 0;
    int k = 0, v = 0;                     /* 0 none begun, 2 a \ read, 1 one digit read */
    while (done < bytes) {
        int got = rd(u, name, off, in, NB_PLACE_PIECE);
        if (got < 0) return -1;
        if (got == 0 || got > NB_PLACE_PIECE) return -2;
        off += (uint32_t)got;
        uint32_t n = 0;                   /* at most a byte a character */
        for (int i = 0; i < got && done + n < bytes; i++) {
            char c = in[i];
            int d = nb_place_hexval(c);
            if (hex || k) {
                if (d < 0) continue;
                if (k != 1) { v = d; k = 1; continue; }     /* the first of two */
                out[n++] = (uint8_t)(v * 16 + d);
                k = 0;
            } else if (c == '\\') {
                k = 2;
            } else if (c != '\n') {
                out[n++] = (uint8_t)c;
            }
        }
        if (n && wr(u, addr + done, out, n) != 0) return -3;
        done += n;
    }
    return 0;
}

/* The next word of a line (from *p, never past end) into w: its length,
 * 0 none, -1 longer than w holds. */
static int nb_place_word(const char** p, const char* end, char* w, int max) {
    const char* q = *p;
    int n = 0;
    while (q < end && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
    while (q < end && *q != ' ' && *q != '\t' && *q != '\r') {
        if (n >= max - 1) return -1;
        w[n++] = *q++;
    }
    w[n] = 0;
    *p = q;
    return n;
}

/* a whole number under 1 GB, or -1 */
static int32_t nb_place_num(const char* w) {
    int32_t v = 0;
    if (!*w) return -1;
    for (; *w; w++) {
        if (*w < '0' || *w > '9') return -1;
        if (v > (0x3FFFFFFF - 9) / 10) return -1;
        v = v * 10 + (*w - '0');
    }
    return v;
}

static void nb_place_why(char* why, size_t max, const char* a, const char* b) {
    size_t n = 0;
    for (; *a && n + 1 < max; a++) why[n++] = *a;
    for (; *b && n + 1 < max; b++) why[n++] = *b;
    if (max) why[n] = 0;
}

/* Every `// place:` line of the text's header. How many blocks were put
 * in place, or -1 with the reason in why. With wr NULL nothing is read or
 * written: only the lines are counted and looked at. */
static int nb_place_all(const char* src, size_t src_len, nb_place_read rd, nb_place_write wr, void* u,
                        char* why, size_t why_max) {
    static const char key[] = "// place:";
    int n = 0;
    if (why_max) why[0] = 0;
    const char* stop = src + src_len;
    for (const char* p = src; p < stop; ) {
        const char* end = p;
        while (end < stop && *end != '\n') end++;
        const char* q = p;
        while (q < end && (*q == ' ' || *q == '\t' || *q == '\r')) q++;
        if (q < end && !(q[0] == '/' && q + 1 < end && q[1] == '/')) break;      /* code begins */
        int i = 0;
        while (key[i] && p + i < end && p[i] == key[i]) i++;
        if (!key[i]) {
            char name[24], a[12], b[12], how[8], more[2];
            const char* w = p + i;
            int32_t at = -1, len = -1;
            int ok = nb_place_word(&w, end, name, sizeof name) > 0 &&
                     nb_place_word(&w, end, a, sizeof a) > 0 && (at = nb_place_num(a)) >= 0 &&
                     nb_place_word(&w, end, b, sizeof b) > 0 && (len = nb_place_num(b)) >= 0 &&
                     nb_place_word(&w, end, how, sizeof how) > 0 &&
                     nb_place_word(&w, end, more, sizeof more) == 0;
            int hex = ok && how[0] == 'h' && how[1] == 'e' && how[2] == 'x' && !how[3];
            int text = ok && how[0] == 't' && how[1] == 'e' && how[2] == 'x' && how[3] == 't' && !how[4];
            if (!hex && !text) {
                nb_place_why(why, why_max, "a place line is not NAME ADDRESS BYTES hex|text", "");
                return -1;
            }
            int rc = wr ? nb_place_block(name, (uint32_t)at, (uint32_t)len, hex, rd, wr, u) : 0;
            if (rc) {
                nb_place_why(why, why_max, rc == -1 ? "its data block is not there: " :
                             rc == -2 ? "its data block holds fewer bytes than its place line says: " :
                                        "its data block does not fit its memory: ", name);
                return -1;
            }
            n++;
        }
        /* the footer or a data block: no code in this file */
        if (end - p >= 9 && p[3] == 'c' && p[4] == 'a' && p[5] == 's' && p[6] == '1' && p[7] == '0' && p[8] == ':') break;
        p = end < stop ? end + 1 : end;
    }
    return n;
}
#endif
