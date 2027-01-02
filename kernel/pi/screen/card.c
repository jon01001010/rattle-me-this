/* The modules come from the SD card, as in NEos: the kernel's file has none. The card's two drivers (SDHOST and EMMC), the choice
 * between them and the read-only FAT reader are NEos's, unchanged (neos/pi_*.c, neos/fat_boot.c). Here is what NEos's shell does
 * with them at the start: every .NB file of the folder MODULES is read, and they are loaded in NEos's order (shell/shell_host.c:
 * boot_storage, card_load_passes, card_load_one):
 *
 *   1. storage;
 *   2. the modules that ramload's footer names in `first`, then those in `loader`;
 *   3. pass 1: a module whose category is `service` or `library`, or whose header says `unload: no`, in the folder's order;
 *   4. pass 2: the rest, those that a person opens first, then the smaller first.
 *
 * Each text goes to the proven crate `parse`, which makes the module's bytes, and these to the proven crate `load` (load.c). Writing
 * is storage.nb's work (save.c); here is only its last step, the sectors. What is in FOREIGN is not looked at: a module from
 * elsewhere needs the person's yes, and this image has no way to ask for it yet. Nothing in this file is proven.
 *
 * Below that: what modules may read of the card later. */
#include <stdarg.h>
#include "glue.h"
#include "neos/pi_block.h"
#include "neos/fat_boot.h"

#define FILES MODS
#define TEXT_MOST (96u << 20)          /* the texts of all modules together. They stay: a module's data and footer are read there */

static uint8_t text[TEXT_MOST];
static size_t text_n;
static struct file {
    char name[13];
    uint32_t size, at;
    uint8_t opened, first_pass, taken;
} files[FILES];
static size_t files_n, passed_over;

/* ── What NEos's drivers ask of the C library ───────────────────────── */

static int format(char* to, size_t max, const char* f, va_list args) {
    size_t n = 0;
#define OUT(c) do { char it = (char)(c); if (to) { if (n + 1 < max) to[n] = it; } else put(it); n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { OUT(*f); continue; }
        int zero = *++f == '0', wide = 0, longs = 0;
        while (*f >= '0' && *f <= '9') wide = wide * 10 + (*f++ - '0');
        while (*f == 'l') { longs++; f++; }
        if (*f == 's') { const char* s = va_arg(args, const char*); while (s && *s) { OUT(*s); s++; } continue; }
        if (*f == 'c') { OUT(va_arg(args, int)); continue; }
        if (*f == '%') { OUT('%'); continue; }
        int64_t v = *f == 'd' ? (longs ? va_arg(args, int64_t) : va_arg(args, int)) : (int64_t)(longs ? va_arg(args, uint64_t) : va_arg(args, uint32_t));
        uint64_t u = *f == 'd' && v < 0 ? (uint64_t)-v : (uint64_t)v;
        unsigned base = *f == 'x' ? 16 : 10;
        char digits[24];
        int k = 0;
        do { digits[k++] = "0123456789abcdef"[u % base]; u /= base; } while (u);
        if (*f == 'd' && v < 0) OUT('-');
        for (int i = k; i < wide; i++) OUT(zero ? '0' : ' ');
        while (k) OUT(digits[--k]);
    }
#undef OUT
    if (to && max) to[n < max ? n : max - 1] = 0;
    return (int)n;
}

int printf(const char* f, ...) { va_list a; va_start(a, f); int n = format(NULL, 0, f, a); va_end(a); return n; }
int snprintf(char* to, size_t max, const char* f, ...) { va_list a; va_start(a, f); int n = format(to, max, f, a); va_end(a); return n; }

char* strstr(const char* in, const char* what) {
    size_t n = strlen(what), have = strlen(in);
    for (size_t i = 0; i + n <= have; i++) if (memcmp(in + i, what, n) == 0) return (char*)(uintptr_t)(in + i);
    return NULL;
}

/* The clock of NEos's drivers (neos/pi_timer.h). */
uint64_t pi_timer_us(void) {
    uint64_t count, rate;
    __asm__ volatile("isb\n mrs %0, cntvct_el0\n mrs %1, cntfrq_el0" : "=r"(count), "=r"(rate));
    return rate ? count * 1000000 / rate : 0;
}

/* ── The card ───────────────────────────────────────────────────────── */

static int note(void* user, const char* name, uint32_t size, int is_dir) {
    (void)user;
    size_t n = strlen(name);
    if (is_dir || size == 0 || n < 4 || n > 12 || memcmp(name + n - 3, ".NB", 4) != 0) return 0;
    if (files_n == FILES) { passed_over++; return 0; }
    struct file* f = &files[files_n++];
    memcpy(f->name, name, n + 1);
    f->size = size;
    return 0;
}

/* The value of the footer's line `// KEY:`, the last one of the text, as NEos's file_footer_str. */
static void footer_line(const struct file* f, const char* key, char* to, size_t max) {
    size_t k = strlen(key), n = 0;
    const char* t = (const char*)text + f->at;
    to[0] = 0;
    for (size_t i = f->size; i-- > 1;) {
        if (t[i - 1] != '\n' || i + k + 4 > f->size || memcmp(t + i, "// ", 3) != 0 || memcmp(t + i + 3, key, k) != 0 || t[i + 3 + k] != ':') continue;
        for (i += k + 4; i < f->size && t[i] == ' '; i++) {}
        while (i < f->size && t[i] != '\n' && n + 1 < max) to[n++] = t[i++];
        while (n && (to[n - 1] == ' ' || to[n - 1] == '\r')) n--;
        to[n] = 0;
        return;
    }
}

static int header(const struct file* f, const char* key, char* to, size_t max) {
    struct module m;
    memset(&m, 0, sizeof m);
    set_text(&m, text + f->at, f->size < 4096 ? f->size : 4096);       /* the header is at the top */
    return header_get(&m, key, to, max);
}

static size_t loaded_n;

static void take(struct file* f) {
    if (f->taken) return;
    f->taken = 1;
    char name[64];
    int n = header(f, "name", name, sizeof name);
    boot_step("loading", n > 0 ? name : f->name, 64, files_n + ++loaded_n, 2 * files_n);
    load_file(f->name, text + f->at, f->size);
}

static void take_named(const char* name, size_t len) {
    for (size_t i = 0; i < files_n; i++) {
        char has[64];
        int n = header(&files[i], "name", has, sizeof has);
        if (n == (int)len && memcmp(has, name, len) == 0) { take(&files[i]); return; }
    }
}

static void take_list(const char* list) {
    while (*list) {
        const char* at = list;
        while (*list && *list != ' ') list++;
        if (list > at) take_named(at, (size_t)(list - at));
        while (*list == ' ') list++;
    }
}

static _Noreturn void no_modules(const char* why, const char* more) {
    boot_echo();
    say("NO MODULES: "); say(why); say("\n"); say(more); say("\n");
    stop();
}

static pi_block_dev disk;
static fatb_fs fs;
static int there;              /* the card was understood at the start. 0 in the images that carry their modules */

void card_load(void) {
    const char *via = "", *why = "";
    boot_step("the SD card", "", 0, 0, 1);
    if (pi_block_init_card(&disk, &via) != 0) no_modules("the SD card does not answer", pi_block_why);
    if (fatb_mount(&fs, &disk, &why) != 0) no_modules("the SD card was not understood", why);
    if (fatb_list(&fs, "MODULES", note, NULL) != 0 || files_n == 0) no_modules("the card has no folder `modules` with .nb files in it", "");
    say("card: "); say(via); say(", FAT"); say_number((uint64_t)fs.bits); say(", "); say_number(files_n); say(" modules\n");
    if (pi_sdhost_runs[0]) { say("card: "); say(pi_sdhost_runs); say("\n"); }
    there = 1;
    if (passed_over) { say("card: "); say_number(passed_over); say(" files more than there is room for\n"); }

    uint64_t start = milliseconds();
    for (size_t i = 0; i < files_n; i++) {
        struct file* f = &files[i];
        uint32_t got = 0;
        boot_step("reading", f->name, 13, i, 2 * files_n);
        if (f->size >= TEXT_MOST - text_n) { say("NOT LOADED: "); say(f->name); say(": no room for its text\n"); f->taken = 1; f->size = 0; continue; }
        f->at = (uint32_t)text_n;
        if (fatb_read_at(&fs, "MODULES", f->name, 0, text + text_n, f->size, &got, NULL) != 0 || got != f->size) {
            say("NOT LOADED: "); say(f->name); say(": the card could not read it\n");
            f->taken = 1; f->size = 0;
            continue;
        }
        text_n += f->size;
        text[text_n++] = 0;
    }
    uint64_t took = milliseconds() - start;
    say("card: read "); say_number(text_n); say(" bytes in "); say_number(took); say(" ms\n");

    static const char* const opened[] = {"app", "system", "face", "document", "picture", "program", "device", "input", "folder"};
    char first[128] = "", loader[128] = "", v[32];
    for (size_t i = 0; i < files_n; i++) {
        struct file* f = &files[i];
        if (f->taken) continue;
        if (header(f, "category", v, sizeof v) > 0) {
            f->first_pass = !strcmp(v, "service") || !strcmp(v, "library");
            for (size_t k = 0; k < sizeof opened / sizeof opened[0]; k++) if (!strcmp(v, opened[k])) f->opened = 1;
        }
        if (header(f, "unload", v, sizeof v) >= 2 && memcmp(v, "no", 2) == 0) f->first_pass = 1;
        if (header(f, "name", v, sizeof v) > 0 && !strcmp(v, "ramload")) { footer_line(f, "first", first, sizeof first); footer_line(f, "loader", loader, sizeof loader); }
    }
    take_list("storage");
    take_list(first);
    take_list(loader);
    for (size_t i = 0; i < files_n; i++) if (files[i].first_pass) take(&files[i]);
    for (;;) {
        struct file* best = NULL;
        for (size_t i = 0; i < files_n; i++) {
            struct file* f = &files[i];
            if (f->taken) continue;
            if (!best || f->opened > best->opened || (f->opened == best->opened && f->size < best->size)) best = f;
        }
        if (!best) break;
        take(best);
    }
}

/* ── What modules may read of the card while the desktop runs ─────────
 * NEos's host_card_list, host_card_read and host_block_read (shell/cardsvc_core.h), with its boot reader in place of its fat.c. The boot
 * reader knows folders of the top only; a path of more parts is walked here.
 *
 * A folder is asked for one entry at a time, from 0 on. NEos walks the folder from its start for each (its docs/TODO-LOG.md of
 * 2026-12-28: 7 seconds for MODULES). Here the folder is walked when entry 0 is asked for, and kept for the others. */
#define ENTRIES 2048
static struct entry { char name[13]; uint8_t is_dir; uint32_t size; } entries[ENTRIES];
static size_t entries_n;
static char listed[CARD_PATH];
static int is_listed;

/* Something was written: the kept folder may differ, and what the boot reader keeps of the card too. It is mounted again before the
 * next look at the card, not for each sector. */
static int is_old;
void card_changed(void) { is_listed = 0; is_old = 1; }
static void look_again(void) {
    const char* why;
    fatb_fs now;
    if (is_old && fatb_mount(&now, &disk, &why) == 0) { fs = now; is_old = 0; }
}

static int keep_entry(void* user, const char* name, uint32_t size, int is_dir) {
    (void)user;
    if (entries_n == ENTRIES) return 1;
    struct entry* e = &entries[entries_n++];
    memcpy(e->name, name, strlen(name) + 1);
    e->size = size;
    e->is_dir = is_dir != 0;
    return 0;
}

static uint32_t le(const uint8_t* p, int n) { uint32_t v = 0; while (n--) v = v << 8 | p[n]; return v; }

static uint32_t cluster_after(uint32_t c) {
    uint8_t s[512];
    uint32_t each = fs.bits == 32 ? 4 : 2;
    if (disk.read(disk.ctx, fs.fat_lba + c * each / 512, 1, s) != 0) return 0;
    return le(s + c * each % 512, (int)each) & 0x0FFFFFFF;
}

/* The first cluster of the folder `name`, `len` letters, in the folder that begins at `first` (0: the fixed top folder of FAT16). 0: none. */
static uint32_t folder_in(uint32_t first, const char* name, size_t len) {
    uint8_t want[11], s[512];
    size_t o = 0, i = 0;
    memset(want, ' ', sizeof want);
    for (; i < len && name[i] != '.'; i++) { if (o >= 8) return 0; want[o++] = (uint8_t)name[i]; }
    if (i < len) for (i++, o = 8; i < len; i++) { if (o >= 11) return 0; want[o++] = (uint8_t)name[i]; }
    for (o = 0; o < 11; o++) if (want[o] >= 'a' && want[o] <= 'z') want[o] -= 32;
    if (len == 0 || want[0] == ' ') return 0;
    uint32_t c = first, hops = 0;
    for (uint32_t n = 0;; n++) {
        uint32_t lba;
        if (first == 0) {
            if (n >= fs.root_sectors) return 0;
            lba = fs.root_lba + n;
        } else {
            if (n == fs.spc) { c = cluster_after(c); n = 0; if (++hops > fs.n_clusters) return 0; }
            if (c < 2 || c >= fs.n_clusters + 2) return 0;
            lba = fs.data_lba + (c - 2) * fs.spc + n;
        }
        if (disk.read(disk.ctx, lba, 1, s) != 0) return 0;
        for (const uint8_t* e = s; e < s + 512; e += 32) {
            if (e[0] == 0) return 0;
            if (e[0] == 0xE5 || (e[11] & 0x08) || !(e[11] & 0x10) || memcmp(e, want, 11) != 0) continue;
            return le(e + 26, 2) | (fs.bits == 32 ? le(e + 20, 2) << 16 : 0);
        }
    }
}

/* The volume as the boot reader has to see it to find `path`: its own for the top and a folder of the top. For a folder further down, the
 * same with the folder above it as the top, which only FAT32's reader can be told. `last`: the part of the path that is left. */
static int seen_from(const char* path, fatb_fs* as, const char** last) {
    *as = fs;
    for (;;) {
        const char* end = path;
        while (*end && *end != '/') end++;
        *last = path;
        if (!*end) return 1;
        uint32_t c = folder_in(as->bits == 32 ? as->root_cluster : 0, path, (size_t)(end - path));
        if (c < 2 || fs.bits != 32) return 0;
        as->root_cluster = c;
        path = end + 1;
    }
}

/* "0:DIR" is DIR on volume 0, the card that the modules came from. There is no other. */
static const char* on_card(const char* dir) {
    if (!there) return NULL;
    look_again();
    if (dir[0] >= '0' && dir[0] <= '9' && dir[1] == ':') { if (dir[0] != '0') return NULL; dir += 2; }
    return dir;
}

int card_entry(const char* dir, uint32_t at, const char** name, uint32_t* size, int* is_dir) {
    if (!(dir = on_card(dir))) return 0;
    if (at == 0 || !is_listed || strcmp(listed, dir) != 0) {
        fatb_fs as;
        const char* last;
        is_listed = 0;
        entries_n = 0;
        if (strlen(dir) >= sizeof listed || !seen_from(dir, &as, &last) || fatb_list(&as, last, keep_entry, NULL) != 0) return 0;
        memcpy(listed, dir, strlen(dir) + 1);
        is_listed = 1;
    }
    if (at >= entries_n) return 0;
    *name = entries[at].name; *size = entries[at].size; *is_dir = entries[at].is_dir;
    return 1;
}

long card_read(const char* dir, const char* name, uint32_t offset, uint8_t* to, uint32_t n) {
    fatb_fs as;
    const char* last;
    uint32_t got = 0;
    if (!(dir = on_card(dir)) || !seen_from(dir, &as, &last)) return -1;
    return fatb_read_at(&as, last, name, offset, to, n, &got, NULL) == 0 ? (long)got : -1;
}

int card_sectors(uint32_t lba, uint32_t n, uint8_t* to) { return there && disk.read(disk.ctx, lba, n, to) == 0; }

int card_put_sectors(uint32_t lba, uint32_t n, const uint8_t* from) {
    if (!there || !disk.write) return 0;
    card_changed();
#ifdef CARD_CUT
    /* For a test (cut.py): once cardsave has its key `mood`, the card takes as many writes as its key `cut` says, and then none, as if
     * the power had gone at that place. */
    static int is_on, left;
    char v[16];
    long who = module_named("cardsave", 8);
    if (!is_on && who >= 0 && footer_get(&mods[who], "mood", v, sizeof v) > 0 && footer_get(&mods[who], "cut", v, sizeof v) > 0) {
        is_on = 1;
        for (int i = 0; v[i]; i++) left = left * 10 + (v[i] - '0');
    }
    if (is_on && left == 0) say("card: cut off here\n");
    if (is_on && left-- <= 0) return 0;
#endif
    return disk.write(disk.ctx, lba, n, from) == 0;
}

/* 0: 16 or 32, FAT's kind. 1: its size in MB. */
int32_t card_stat(uint32_t what) {
    if (!there) return 0;
    return what == 0 ? fs.bits : what == 1 ? (int32_t)((uint64_t)fs.n_clusters * fs.spc / 2048) : 0;
}
