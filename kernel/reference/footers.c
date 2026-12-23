/* Footers and data blocks, read and changed by the crates footer and blocks behind pi/screen/files.c, and by the C that did it before
 * (footers_old.c): the same calls, and every answer compared.
 *
 *     footers.sh FOLDER OF .nb FILES [DAMAGED COPIES OF EACH] [CHANGES FOR EACH FILE]
 *
 * Each file is a module, and so is each damaged copy: bytes changed, cut out, doubled or put in, with most of the damage at the footer
 * and at lines that begin a comment. For every module it asks for the header's keys, every key of the footer by number and by name, the
 * hardware (`mmio`, `dma_regs`, `fw_tags`, `dma`) and every block, by size and in parts. Then it changes values, defaults and blocks of
 * all of them in a mixed order and asks again. It prints counts, and for a difference the number of the file and the kind of call. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <sys/wait.h>
#include <unistd.h>
#include "glue.h"

struct module mods[MODS];
size_t mods_n;
static int full;
void say(const char* text) { (void)text; full++; }
_Noreturn void rt_fault(void) { printf("FAULT in the translated crates\n"); fflush(stdout); _exit(3); }
_Noreturn void rt_abort(int kind) { (void)kind; rt_fault(); }
#include "footers_old.c"

enum { HEADER, COUNT, ITEM, GET, GRANT, BLOCK_SIZE, BLOCK_READ, BLOCK_WRITE, DIRTY, KINDS_N };
static const char* const kinds[] = {"header values", "footers counted", "keys by number", "values by key", "grants of hardware", "sizes of blocks",
    "parts of blocks", "blocks written", "counts of changes"};
static uint64_t asked[KINDS_N], differ[KINDS_N], found[KINDS_N];
static int file_n;

static uint64_t seed;
static uint32_t rnd(uint32_t n) { seed = seed * 6364136223846793005ull + 1442695040888963407ull; return n ? (uint32_t)((seed >> 33) % n) : 0; }

static void told(int kind, int same, int any) {
    asked[kind]++;
    if (any) found[kind]++;
    if (!same && differ[kind]++ < 3) printf("DIFFERENT: file %d, %s\n", file_n, kinds[kind]);
}

static void ask_value(const struct module* m, const char* key, int header) {
    char a[128], b[128];
    memset(a, 1, sizeof a); memset(b, 1, sizeof b);
    size_t max = rnd(4) ? sizeof a : 1 + rnd(40);
    int x = header ? old_header_get(m, key, a, max) : old_footer_get(m, key, a, max);
    int y = header ? header_get(m, key, b, max) : footer_get(m, key, b, max);
    told(header ? HEADER : GET, x == y && (x < 0 || memcmp(a, b, (size_t)x + 1) == 0), x >= 0);
}

static void ask_grant(const struct module* m) {
    struct grant g;
    memset(&g, 0, sizeof g);
    grant_of((size_t)(m - mods), &g);
    footer_Grant n = footer_grant(m);
    int same = g.mmio_n == n.f1 && g.regs_n == n.f3 && g.tags_n == n.f5 && g.has_dma == (int)n.f6.tag
        && memcmp(g.mmio, n.f0.a, g.mmio_n * sizeof g.mmio[0]) == 0 && memcmp(g.regs, n.f2.a, g.regs_n * sizeof g.regs[0]) == 0
        && memcmp(g.tags, n.f4.a, g.tags_n * 4) == 0;
    /* The most that a transfer area can have is a megabyte. The old C counts no further from 400,000,000 on. */
    if (same && g.has_dma) same = g.dma == n.f6.u.v1.f0 || (g.dma >= 40000000u && n.f6.u.v1.f0 >= 40000000u);
    told(GRANT, same, g.mmio_n || g.regs_n || g.tags_n || g.has_dma);
}

static char keys[400][24];
static int keys_n;
static char names[600][32];
static int names_n;
static void note_key(const char* k) {
    for (int i = 0; i < keys_n; i++) if (!strcmp(keys[i], k)) return;
    if (keys_n < 400) strcpy(keys[keys_n++], k);
}

/* Every name that stands behind `// data `. */
static void note_names(const struct module* m) {
    for (size_t at = 0; at + 9 < m->text_len; at++) {
        if (memcmp(m->text + at, "// data ", 8) != 0) continue;
        size_t n = 0;
        while (n < 30 && at + 8 + n < m->text_len && m->text[at + 8 + n] > ' ') n++;
        char name[32];
        memcpy(name, m->text + at + 8, n); name[n] = 0;
        int known = !n;
        for (int i = 0; i < names_n && !known; i++) known = !strcmp(names[i], name);
        if (!known && names_n < 600) strcpy(names[names_n++], name);
    }
}

static void ask_footer(const struct module* m) {
    int a = old_footer_count(m), b = footer_count(m);
    told(COUNT, a == b, a > 0);
    for (int i = 0; i <= a + 1; i++) {
        char k1[25] = "", k2[25] = "", v1[128] = "", v2[128] = "";
        int x = old_footer_item(m, i, k1, v1, sizeof v1), y = footer_item(m, i, k2, v2, sizeof v2);
        told(ITEM, x == y && (!x || (!strcmp(k1, k2) && !strcmp(v1, v2))), x);
        if (x) { note_key(k1); ask_value(m, k1, 0); }
    }
    ask_grant(m);
}

static void ask_block(const struct module* m, const char* name) {
    static uint8_t a[1 << 16], b[1 << 16];
    long x = old_block_size(m, name), y = block_size(m, name);
    told(BLOCK_SIZE, x == y, x >= 0);
    for (int i = 0; i < 4; i++) {
        size_t n = i == 0 ? sizeof a : rnd(300), offset = i == 0 || x <= 0 ? rnd(2) * rnd(20) : rnd((uint32_t)x + 5);
        memset(a, 7, sizeof a); memset(b, 7, sizeof b);
        long p = old_block_read(m, name, offset, a, n), q = block_read(m, name, offset, b, n);
        told(BLOCK_READ, p == q && memcmp(a, b, sizeof a) == 0, p > 0);
    }
}

/* What C's texts can't hold: a value or a key with a byte 0 in it is cut off there by the old C. Damage puts none in. */
static const char* const pieces[] = {"\n", "//", "// ", ":", "//|", "//| ", "// data ", " ", "\r", "\r\n", "// mmio: 3f980000 3f990000 3F200000 3f2000ff\n", "// dma: 65536\n",
    "// fw_tags: 28001 30002 100000000\n", "// dma_regs: 3f980514 20 10 1 2\n", "// cas10:\n", ",", "g", "F"};

static void place_footer(struct module* m) {
    m->footer = m->text_len;
    for (size_t at = 0; at + 9 <= m->text_len; at++) if (memcmp(m->text + at, "// cas10:", 9) == 0) m->footer = at;
}

static void damage(struct module* m, const struct module* of) {
    uint8_t* t = malloc(of->text_len + 4096);
    size_t n = of->text_len;
    memcpy(t, of->text, n);
    int times = 1 + (int)rnd(12);
    for (int i = 0; i < times && n; i++) {
        size_t at = rnd(3) && of->footer < n ? of->footer + rnd((uint32_t)(n - of->footer)) : rnd((uint32_t)n);
        if (rnd(2)) while (at > 0 && t[at - 1] != '\n') at--;                /* at the beginning of a line */
        switch (rnd(5)) {
        case 0: t[at] = (uint8_t)(1 + rnd(255)); break;
        case 1: { size_t cut = 1 + rnd(12); if (cut > n - at) cut = n - at; memmove(t + at, t + at + cut, n - at - cut); n -= cut; break; }
        case 2: { const char* p = pieces[rnd(sizeof pieces / sizeof pieces[0])]; size_t l = strlen(p); memmove(t + at + l, t + at, n - at); memcpy(t + at, p, l); n += l; break; }
        case 3: { size_t l = 1 + rnd(60); if (l > n - at) l = n - at; memmove(t + at + l, t + at, n - at); n += l; break; }
        case 4: if (rnd(4) == 0) n = at; else t[at] = (uint8_t)" \n/:|\r0fF"[rnd(9)]; break;
        }
    }
    *m = *of;
    m->text = t; m->text_len = n;
    /* An exact copy, so that a tool that watches memory sees a read behind the end. */
    uint8_t* exact = malloc(n ? n : 1);
    memcpy(exact, t, n); free(t);
    m->text = exact;
    place_footer(m);
}

static void random_value(char* v) {
    if (rnd(3) == 0) {
        const char* const some[] = {"", "3f980000 3f990000", "3f200000 3f2000ff 3F980000 3f98ffff", "65536", "1048576", "4294967295999", "ffffffffff 1", "1 2 3 4 5 6 7 8 9 a b c d e f 10 11 12 13",
            "12x", " 7 8", "0x10", "1  2   3 ", "30002 28001"};
        strcpy(v, some[rnd(sizeof some / sizeof some[0])]);
        return;
    }
    size_t n = rnd(6) ? rnd(30) : 95 + rnd(15);
    for (size_t i = 0; i < n; i++) v[i] = (char)(" 0123456789abcdefABCDEFxyz:,\n/"[rnd(30)]);
    v[n] = 0;
}

static void change(int changes) {
    static uint8_t bytes[5000];
    static const char* const hw[] = {"mmio", "dma_regs", "fw_tags", "dma"};
    for (int i = 0; i < changes; i++) {
        const struct module* m = &mods[rnd((uint32_t)mods_n)];
        const char* k = rnd(4) == 0 || !keys_n ? hw[rnd(4)] : keys[rnd((uint32_t)(keys_n < 80 ? keys_n : 80))];
        char v[128];
        random_value(v);
        uint32_t before_old = old_dirty_seq, before = dirty_seq;
        switch (rnd(5)) {
        case 0: old_footer_set(m, k, v); footer_set(m, k, v); break;
        case 1: old_footer_default(m, k, v); footer_default(m, k, v); break;
        case 2: { const char* long_key = &"a key that is longer than 24"[rnd(8)]; old_footer_set(m, long_key, v); footer_set(m, long_key, v); break; }
        case 3: {
            const char* name = names_n && rnd(5) ? names[rnd((uint32_t)(names_n < 40 ? names_n : 40))] : rnd(2) ? "~kept" : rnd(9) ? "new" : "";
            size_t n = rnd(4) ? rnd(200) : rnd(sizeof bytes);
            for (size_t j = 0; j < n; j++) bytes[j] = (uint8_t)rnd(256);
            int x = old_block_write(m, name, bytes, n), y = block_write(m, name, bytes, n);
            told(BLOCK_WRITE, x == y, x == 0);
            ask_block(m, name);
            break;
        }
        case 4: break;          /* only questions */
        }
        told(DIRTY, old_dirty_seq - before_old == dirty_seq - before, old_dirty_seq != before_old);
        ask_value(m, k, 0);
        ask_value(&mods[rnd((uint32_t)mods_n)], keys_n ? keys[rnd((uint32_t)keys_n)] : "dma", 0);
        if (rnd(8) == 0) ask_grant(m);
        if (names_n && rnd(8) == 0) ask_block(&mods[rnd((uint32_t)mods_n)], names[rnd((uint32_t)names_n)]);
        if (rnd(60) == 0) ask_footer(m);
    }
}

static void one_file(const char* path, int copies, int changes) {
    FILE* f = fopen(path, "rb");
    if (!f) _exit(2);
    fseek(f, 0, SEEK_END);
    size_t n = (size_t)ftell(f);
    rewind(f);
    uint8_t* t = malloc(n ? n : 1);
    if (fread(t, 1, n, f) != n) _exit(2);
    fclose(f);
    mods[0].text = t; mods[0].text_len = n;
    place_footer(&mods[0]);
    mods_n = 1;
    for (; mods_n <= (size_t)copies && mods_n < MODS; mods_n++) damage(&mods[mods_n], &mods[0]);
    static const char* const header[] = {"name", "exports", "requires", "deps", "cas10", "description", "version", "no such key"};
    for (size_t i = 0; i < mods_n; i++) {
        note_names(&mods[i]);
        for (size_t h = 0; h < sizeof header / sizeof header[0]; h++) ask_value(&mods[i], header[h], 1);
        ask_footer(&mods[i]);
    }
    for (size_t i = 0; i < mods_n; i++) {
        for (int j = 0; j < 12 && j < names_n; j++) ask_block(&mods[i], names[rnd((uint32_t)names_n)]);
        ask_block(&mods[i], "no such block");
        for (int j = 0; j < 12 && j < keys_n; j++) ask_value(&mods[i], keys[rnd((uint32_t)keys_n)], 0);
    }
    change(changes);
    for (size_t i = 0; i < mods_n; i++) ask_footer(&mods[i]);
}

static int by_name(const void* a, const void* b) { return strcmp(*(char* const*)a, *(char* const*)b); }

int main(int argc, char** argv) {
    int copies = argc > 2 ? atoi(argv[2]) : 30, changes = argc > 3 ? atoi(argv[3]) : 3000;
    DIR* d = argc > 1 ? opendir(argv[1]) : NULL;
    if (!d) { fprintf(stderr, "footers.sh FOLDER [COPIES] [CHANGES]\n"); return 2; }
    static char* files[4096];
    int n = 0, failed = 0;
    for (struct dirent* e; (e = readdir(d)) && n < 4096; )
        if (strlen(e->d_name) > 3 && !strcmp(e->d_name + strlen(e->d_name) - 3, ".nb")) files[n++] = strdup(e->d_name);
    qsort(files, (size_t)n, sizeof files[0], by_name);
    for (file_n = 0; file_n < n; file_n++) {
        int p[2];
        if (pipe(p)) return 2;
        fflush(stdout);
        pid_t child = fork();
        if (!child) {
            char path[4096];
            snprintf(path, sizeof path, "%s/%s", argv[1], files[file_n]);
            seed = (uint64_t)file_n * 7919 + 5;
            memset(asked, 0, sizeof asked); memset(differ, 0, sizeof differ); memset(found, 0, sizeof found);
            one_file(path, copies, changes);
            uint64_t all[3 * KINDS_N];
            memcpy(all, asked, sizeof asked); memcpy(all + KINDS_N, differ, sizeof differ); memcpy(all + 2 * KINDS_N, found, sizeof found);
            if (write(p[1], all, sizeof all) != sizeof all) _exit(2);
            fflush(stdout);
            _exit(0);
        }
        close(p[1]);
        uint64_t all[3 * KINDS_N];
        if (read(p[0], all, sizeof all) == sizeof all)
            for (int i = 0; i < KINDS_N; i++) { asked[i] += all[i]; differ[i] += all[KINDS_N + i]; found[i] += all[2 * KINDS_N + i]; }
        close(p[0]);
        int status;
        waitpid(child, &status, 0);
        if (status) { printf("file %d: the check ended with status %d\n", file_n, status); failed = 1; }
    }
    closedir(d);
    printf("%d files, %d damaged copies of each, %d changes for each\n", n, copies, changes);
    uint64_t sum = 0, bad = 0;
    for (int i = 0; i < KINDS_N; i++) {
        printf("%-20s %9llu asked, %9llu with something there, %llu different\n", kinds[i], (unsigned long long)asked[i], (unsigned long long)found[i], (unsigned long long)differ[i]);
        sum += asked[i]; bad += differ[i];
    }
    printf("%llu answers compared, %llu different\n", (unsigned long long)sum, (unsigned long long)bad);
    return bad || failed;
}
