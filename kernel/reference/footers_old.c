/* How the image read footers and data blocks before the crates footer and blocks did it: pi/screen/files.c and the first part of
 * pi/screen/usb.c as they were, with `old_` before the names that both have. footers.c compares the two. */

uint32_t old_dirty_seq;

/* A data block that a module wrote (host_data_write). It stands in for the block in the text. */
#define OLD_BLOCKS 256
#define OLD_ARENA (4u << 20)
static struct { const struct module* m; char name[24]; uint8_t* at; size_t len, room; } old_blocks[OLD_BLOCKS];
static size_t old_blocks_n;
static uint8_t old_arena[OLD_ARENA];
static size_t old_arena_n;

/* A footer value that was set while the image runs: by a module (host_cas10_set, host_cas10_put), or as a default that NEos's
 * register and cas10 modules hand out (host_cas10_default). Each module's are a chain. */
#define OLD_SETS 8192
#define OLD_VALUE 105
static struct old_set { char key[24]; char value[OLD_VALUE]; uint8_t is_default; int next; } old_sets[OLD_SETS];
static int old_sets_n;
static int old_first_set[MODS], old_last_set[MODS];
static uint8_t old_chained[MODS];

static struct old_set* old_set_find(const struct module* m, const char* key) {
    size_t who = (size_t)(m - mods);
    if (!old_chained[who]) return NULL;
    for (int i = old_first_set[who]; i >= 0; i = old_sets[i].next) if (strcmp(old_sets[i].key, key) == 0) return &old_sets[i];
    return NULL;
}

/* The footer's lines in the text: the lines after the last `// cas10:` line, each `// key: value`, up to the first line that is
 * no comment. Gives line `index`'s key and value, or looks for `key`. 1 if found. */
static int old_text_line(const struct module* m, int index, const char* key, char* key_out, char* to, size_t max) {
    const uint8_t* t = m->text;
    size_t kl = key ? strlen(key) : 0, at = m->footer, end = m->text_len;
    int line = 0;
    while (at < end && t[at] != '\n') at++;
    at++;
    while (at + 2 <= end && t[at] == '/' && t[at + 1] == '/') {
        size_t eol = at;
        while (eol < end && t[eol] != '\n') eol++;
        size_t k = at + 2;
        while (k < eol && t[k] == ' ') k++;
        size_t colon = k;
        while (colon < eol && t[colon] != ':') colon++;
        if (colon < eol && colon > k && colon - k < 24) {
            if (key ? (colon - k == kl && memcmp(t + k, key, kl) == 0) : line == index) {
                size_t v = colon + 1;
                while (v < eol && t[v] == ' ') v++;
                size_t vl = eol - v;
                while (vl > 0 && (t[v + vl - 1] == ' ' || t[v + vl - 1] == '\r')) vl--;
                if (vl >= OLD_VALUE) vl = OLD_VALUE - 1;
                if (to) { if (vl > max - 1) vl = max - 1; memcpy(to, t + v, vl); to[vl] = 0; }
                if (key_out) { memcpy(key_out, t + k, colon - k); key_out[colon - k] = 0; }
                return 1;
            }
            line++;
        }
        at = eol + 1;
    }
    return 0;
}

int old_footer_get(const struct module* m, const char* key, char* to, size_t max) {
    const struct old_set* s = old_set_find(m, key);
    if (s) {
        size_t n = strlen(s->value);
        if (n > max - 1) n = max - 1;
        memcpy(to, s->value, n); to[n] = 0;
        return (int)n;
    }
    return old_text_line(m, 0, key, NULL, to, max) ? (int)strlen(to) : -1;
}

static void old_set_put(const struct module* m, const char* key, const char* value, int is_default) {
    size_t who = (size_t)(m - mods);
    struct old_set* s = old_set_find(m, key);
    if (!s) {
        if (old_sets_n == OLD_SETS) { say("files: no room for another footer value\n"); return; }
        s = &old_sets[old_sets_n];
        memcpy(s->key, key, strlen(key) + 1);
        s->next = -1;
        if (!old_chained[who]) { old_chained[who] = 1; old_first_set[who] = old_sets_n; } else old_sets[old_last_set[who]].next = old_sets_n;
        old_last_set[who] = old_sets_n++;
    }
    memcpy(s->value, value, strlen(value) + 1);
    s->is_default = (uint8_t)is_default;
}

void old_footer_set(const struct module* m, const char* key, const char* value) {
    char old[OLD_VALUE];
    if (strlen(key) >= 24 || strlen(value) >= OLD_VALUE) return;
    if (old_footer_get(m, key, old, sizeof old) >= 0 && strcmp(old, value) == 0) return;
    old_set_put(m, key, value, 0);
    old_dirty_seq++;
}

/* A default: it is the value only while the module's own footer has no such key, and no module has set one. */
void old_footer_default(const struct module* m, const char* key, const char* value) {
    char old[OLD_VALUE];
    if (strlen(key) >= 24 || strlen(value) >= OLD_VALUE) return;
    const struct old_set* s = old_set_find(m, key);
    if (s ? !s->is_default : old_text_line(m, 0, key, NULL, old, sizeof old)) return;
    if (s && strcmp(s->value, value) == 0) return;
    old_set_put(m, key, value, 1);
    old_dirty_seq++;
}

/* The footer's keys, counted: those of the text in its order, then those that were added. NEos keeps them in the order of the
 * shared defaults instead. */
int old_footer_count(const struct module* m) {
    size_t who = (size_t)(m - mods);
    int n = 0;
    char key[24];
    while (old_text_line(m, n, NULL, key, NULL, 0)) n++;
    if (old_chained[who])
        for (int i = old_first_set[who]; i >= 0; i = old_sets[i].next) if (!old_text_line(m, 0, old_sets[i].key, NULL, NULL, 0)) n++;
    return n;
}

int old_footer_item(const struct module* m, int index, char* key, char* value, size_t max) {
    size_t who = (size_t)(m - mods);
    if (old_text_line(m, index, NULL, key, value, max)) { old_footer_get(m, key, value, max); return 1; }
    int n = 0;
    while (old_text_line(m, n, NULL, key, NULL, 0)) n++;
    if (old_chained[who])
        for (int i = old_first_set[who]; i >= 0; i = old_sets[i].next) {
            if (old_text_line(m, 0, old_sets[i].key, NULL, NULL, 0)) continue;
            if (n++ == index) { memcpy(key, old_sets[i].key, 24); old_footer_get(m, key, value, max); return 1; }
        }
    return 0;
}

/* A `// key: value` line of the header, which ends at the first line that is no comment. */
int old_header_get(const struct module* m, const char* key, char* to, size_t max) {
    const uint8_t* t = m->text;
    size_t kl = strlen(key), at = 0, end = m->text_len;
    while (at + 2 <= end && t[at] == '/' && t[at + 1] == '/') {
        size_t eol = at;
        while (eol < end && t[eol] != '\n') eol++;
        size_t k = at + 2;
        while (k < eol && t[k] == ' ') k++;
        if (k + kl < eol && memcmp(t + k, key, kl) == 0 && t[k + kl] == ':') {
            size_t v = k + kl + 1;
            while (v < eol && t[v] == ' ') v++;
            size_t vl = eol - v;
            while (vl > 0 && (t[v + vl - 1] == ' ' || t[v + vl - 1] == '\r')) vl--;
            if (vl > max - 1) vl = max - 1;
            memcpy(to, t + v, vl); to[vl] = 0;
            return (int)vl;
        }
        at = eol + 1;
    }
    return -1;
}

/* Where the first `//|` line of the block is in the text, or -1. */
static long old_block_at(const struct module* m, const char* name) {
    const uint8_t* t = m->text;
    size_t nl = strlen(name), end = m->text_len;
    for (size_t at = 0; at + 8 + nl < end; ) {
        size_t eol = at;
        while (eol < end && t[eol] != '\n') eol++;
        if (eol - at >= 8 + nl && memcmp(t + at, "// data ", 8) == 0 && memcmp(t + at + 8, name, nl) == 0) {
            size_t rest = at + 8 + nl;
            while (rest < eol && (t[rest] == ' ' || t[rest] == '\r')) rest++;
            if (rest == eol) return (long)(eol + 1);
        }
        at = eol + 1;
    }
    return -1;
}

/* Walks the block's lines: each is `//|`, a blank, and the text. The block's text is the lines with a newline between them.
 * Copies bytes `offset` to `offset + n` of it into `to`, if `to` is there. The answer is how many bytes the block has. */
static size_t old_block_walk(const struct module* m, size_t at, size_t offset, uint8_t* to, size_t n, size_t* copied) {
    const uint8_t* t = m->text;
    size_t end = m->text_len, total = 0, done = 0;
    int first = 1;
    while (at + 3 <= end && t[at] == '/' && t[at + 1] == '/' && t[at + 2] == '|') {
        size_t l = at + 3;
        if (l < end && t[l] == ' ') l++;
        size_t eol = l;
        while (eol < end && t[eol] != '\n') eol++;
        if (!first) {
            if (to && total >= offset && done < n) to[done++] = '\n';
            total++;
        }
        first = 0;
        size_t ll = eol - l;
        if (to && done < n && total + ll > offset) {
            size_t from = total < offset ? offset - total : 0;
            size_t take = ll - from;
            if (take > n - done) take = n - done;
            memcpy(to + done, t + l + from, take);
            done += take;
        }
        total += ll;
        if (to && done >= n) { if (copied) *copied = done; return total; }
        at = eol + 1;
    }
    if (copied) *copied = done;
    return total;
}

static long old_written(const struct module* m, const char* name) {
    for (size_t i = 0; i < old_blocks_n; i++) if (old_blocks[i].m == m && strcmp(old_blocks[i].name, name) == 0) return (long)i;
    return -1;
}

long old_block_size(const struct module* m, const char* name) {
    long w = old_written(m, name);
    if (w >= 0) return (long)old_blocks[w].len;
    long at = old_block_at(m, name);
    if (at < 0) return -1;
    return (long)old_block_walk(m, (size_t)at, 0, NULL, 0, NULL);
}

long old_block_read(const struct module* m, const char* name, size_t offset, uint8_t* to, size_t n) {
    long w = old_written(m, name);
    if (w >= 0) {
        if (offset >= old_blocks[w].len) return 0;
        if (n > old_blocks[w].len - offset) n = old_blocks[w].len - offset;
        memcpy(to, old_blocks[w].at + offset, n);
        return (long)n;
    }
    long at = old_block_at(m, name);
    if (at < 0) return -1;
    size_t copied = 0;
    if (n) old_block_walk(m, (size_t)at, offset, to, n, &copied);
    return (long)copied;
}

int old_block_write(const struct module* m, const char* name, const uint8_t* from, size_t n) {
    long w = old_written(m, name);
    if (w < 0) {
        if (old_blocks_n == OLD_BLOCKS || strlen(name) >= 24 || !name[0]) return -1;
        w = (long)old_blocks_n++;
        old_blocks[w].m = m;
        memcpy(old_blocks[w].name, name, strlen(name) + 1);
        old_blocks[w].room = 0;
    }
    if (n > old_blocks[w].room) {
        size_t room = (n + 1023) & ~(size_t)1023;
        if (room > OLD_ARENA - old_arena_n) { say("files: no room for a old_written block\n"); return -1; }
        old_blocks[w].at = old_arena + old_arena_n;
        old_blocks[w].room = room;
        old_arena_n += room;
    }
    memcpy(old_blocks[w].at, from, n);
    old_blocks[w].len = n;
    if (name[0] != '~') old_dirty_seq++;
    return 0;
}
struct grant { hardware_Range mmio[8]; size_t mmio_n; hardware_Regs regs[4]; size_t regs_n; uint32_t tags[8]; size_t tags_n; int has_dma; uint32_t dma; };

static size_t hex_list(const struct module* m, const char* key, uint32_t* to, size_t max) {
    char value[128];
    size_t n = 0;
    if (old_footer_get(m, key, value, sizeof value) < 0) return 0;
    for (const char* p = value; *p && n < max; ) {
        while (*p == ' ') p++;
        uint64_t v = 0;
        const char* start = p;
        for (;; p++) {
            int d = *p >= '0' && *p <= '9' ? *p - '0' : *p >= 'a' && *p <= 'f' ? *p - 'a' + 10 : *p >= 'A' && *p <= 'F' ? *p - 'A' + 10 : -1;
            if (d < 0) break;
            if (v <= 0xffffffffull) v = v * 16 + (uint64_t)d;
        }
        if (p == start) break;
        to[n++] = v > 0xffffffffull ? 0xffffffffu : (uint32_t)v;
    }
    return n;
}
/* What the footer gives, kept until any footer changes (old_dirty_seq counts every change): NEos keeps the numbers too, and looks on
 * every call whether the footer's text is still the same. */
static void grant_of(size_t who, struct grant* g) {
    static struct grant kept;
    static size_t kept_who;
    static uint32_t kept_seq;
    static int kept_any;
    if (kept_any && kept_who == who && kept_seq == old_dirty_seq) { *g = kept; return; }
    const struct module* m = &mods[who];
    uint32_t v[16];
    char value[128];
    size_t n = hex_list(m, "mmio", v, 16);
    g->mmio_n = 0;
    for (size_t i = 0; i + 1 < n; i += 2) g->mmio[g->mmio_n++] = (hardware_Range){v[i], v[i + 1]};
    n = hex_list(m, "dma_regs", v, 12);
    g->regs_n = 0;
    for (size_t i = 0; i + 2 < n; i += 3) g->regs[g->regs_n++] = (hardware_Regs){v[i], v[i + 1], v[i + 2]};
    g->tags_n = hex_list(m, "fw_tags", g->tags, 8);
    g->has_dma = old_footer_get(m, "dma", value, sizeof value) > 0;
    g->dma = 0;
    for (const char* p = value; g->has_dma && *p >= '0' && *p <= '9'; p++) if (g->dma < 400000000u) g->dma = g->dma * 10 + (uint32_t)(*p - '0');
    kept = *g; kept_who = who; kept_seq = old_dirty_seq; kept_any = 1;
}
