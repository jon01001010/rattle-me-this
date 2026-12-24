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
 * Each text goes to the proven crate `parse`, which makes the module's bytes, and these to the proven crate `load` (load.c). Nothing
 * writes to the card. What is in FOREIGN is not looked at: a module from elsewhere needs the person's yes, and this image has no way
 * to ask for it yet. Nothing in this file is proven. */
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

void card_load(void) {
    static pi_block_dev disk;
    static fatb_fs fs;
    const char *via = "", *why = "";
    boot_step("the SD card", "", 0, 0, 1);
    if (pi_block_init_card(&disk, &via) != 0) no_modules("the SD card does not answer", pi_block_why);
    if (fatb_mount(&fs, &disk, &why) != 0) no_modules("the SD card was not understood", why);
    if (fatb_list(&fs, "MODULES", note, NULL) != 0 || files_n == 0) no_modules("the card has no folder `modules` with .nb files in it", "");
    say("card: "); say(via); say(", FAT"); say_number((uint64_t)fs.bits); say(", "); say_number(files_n); say(" modules\n");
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
