/* A module's footer (cas10), header (cas9) and data blocks, read from its .nb text as NEos's shell/modfile_core.h reads them.
 * A value or a block that a module writes is kept in memory, over what the text says, and is lost when the image stops: there is
 * no card. Nothing here is proven. */
#include "glue.h"

uint32_t dirty_seq;

/* A data block that a module wrote (host_data_write). It stands in for the block in the text. */
#define BLOCKS 256
#define ARENA (4u << 20)
static struct { const struct module* m; char name[24]; uint8_t* at; size_t len, room; } blocks[BLOCKS];
static size_t blocks_n;
static uint8_t arena[ARENA];
static size_t arena_n;

/* A footer value that was set while the image runs: by a module (host_cas10_set, host_cas10_put), or as a default that NEos's
 * register and cas10 modules hand out (host_cas10_default). Each module's are a chain. */
#define SETS 8192
#define VALUE 105
static struct set { char key[24]; char value[VALUE]; uint8_t is_default; int next; } sets[SETS];
static int sets_n;
static int first_set[MODS], last_set[MODS];
static uint8_t chained[MODS];

static struct set* set_find(const struct module* m, const char* key) {
    size_t who = (size_t)(m - mods);
    if (!chained[who]) return NULL;
    for (int i = first_set[who]; i >= 0; i = sets[i].next) if (strcmp(sets[i].key, key) == 0) return &sets[i];
    return NULL;
}

/* The footer's lines in the text: the lines after the last `// cas10:` line, each `// key: value`, up to the first line that is
 * no comment. Gives line `index`'s key and value, or looks for `key`. 1 if found. */
static int text_line(const struct module* m, int index, const char* key, char* key_out, char* to, size_t max) {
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
                if (vl >= VALUE) vl = VALUE - 1;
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

int footer_get(const struct module* m, const char* key, char* to, size_t max) {
    const struct set* s = set_find(m, key);
    if (s) {
        size_t n = strlen(s->value);
        if (n > max - 1) n = max - 1;
        memcpy(to, s->value, n); to[n] = 0;
        return (int)n;
    }
    return text_line(m, 0, key, NULL, to, max) ? (int)strlen(to) : -1;
}

static void set_put(const struct module* m, const char* key, const char* value, int is_default) {
    size_t who = (size_t)(m - mods);
    struct set* s = set_find(m, key);
    if (!s) {
        if (sets_n == SETS) { say("files: no room for another footer value\n"); return; }
        s = &sets[sets_n];
        memcpy(s->key, key, strlen(key) + 1);
        s->next = -1;
        if (!chained[who]) { chained[who] = 1; first_set[who] = sets_n; } else sets[last_set[who]].next = sets_n;
        last_set[who] = sets_n++;
    }
    memcpy(s->value, value, strlen(value) + 1);
    s->is_default = (uint8_t)is_default;
}

void footer_set(const struct module* m, const char* key, const char* value) {
    char old[VALUE];
    if (strlen(key) >= 24 || strlen(value) >= VALUE) return;
    if (footer_get(m, key, old, sizeof old) >= 0 && strcmp(old, value) == 0) return;
    set_put(m, key, value, 0);
    dirty_seq++;
}

/* A default: it is the value only while the module's own footer has no such key, and no module has set one. */
void footer_default(const struct module* m, const char* key, const char* value) {
    char old[VALUE];
    if (strlen(key) >= 24 || strlen(value) >= VALUE) return;
    const struct set* s = set_find(m, key);
    if (s ? !s->is_default : text_line(m, 0, key, NULL, old, sizeof old)) return;
    if (s && strcmp(s->value, value) == 0) return;
    set_put(m, key, value, 1);
    dirty_seq++;
}

/* The footer's keys, counted: those of the text in its order, then those that were added. NEos keeps them in the order of the
 * shared defaults instead. */
int footer_count(const struct module* m) {
    size_t who = (size_t)(m - mods);
    int n = 0;
    char key[24];
    while (text_line(m, n, NULL, key, NULL, 0)) n++;
    if (chained[who])
        for (int i = first_set[who]; i >= 0; i = sets[i].next) if (!text_line(m, 0, sets[i].key, NULL, NULL, 0)) n++;
    return n;
}

int footer_item(const struct module* m, int index, char* key, char* value, size_t max) {
    size_t who = (size_t)(m - mods);
    if (text_line(m, index, NULL, key, value, max)) { footer_get(m, key, value, max); return 1; }
    int n = 0;
    while (text_line(m, n, NULL, key, NULL, 0)) n++;
    if (chained[who])
        for (int i = first_set[who]; i >= 0; i = sets[i].next) {
            if (text_line(m, 0, sets[i].key, NULL, NULL, 0)) continue;
            if (n++ == index) { memcpy(key, sets[i].key, 24); footer_get(m, key, value, max); return 1; }
        }
    return 0;
}

/* A `// key: value` line of the header, which ends at the first line that is no comment. */
int header_get(const struct module* m, const char* key, char* to, size_t max) {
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
static long block_at(const struct module* m, const char* name) {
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
static size_t block_walk(const struct module* m, size_t at, size_t offset, uint8_t* to, size_t n, size_t* copied) {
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

static long written(const struct module* m, const char* name) {
    for (size_t i = 0; i < blocks_n; i++) if (blocks[i].m == m && strcmp(blocks[i].name, name) == 0) return (long)i;
    return -1;
}

long block_size(const struct module* m, const char* name) {
    long w = written(m, name);
    if (w >= 0) return (long)blocks[w].len;
    long at = block_at(m, name);
    if (at < 0) return -1;
    return (long)block_walk(m, (size_t)at, 0, NULL, 0, NULL);
}

long block_read(const struct module* m, const char* name, size_t offset, uint8_t* to, size_t n) {
    long w = written(m, name);
    if (w >= 0) {
        if (offset >= blocks[w].len) return 0;
        if (n > blocks[w].len - offset) n = blocks[w].len - offset;
        memcpy(to, blocks[w].at + offset, n);
        return (long)n;
    }
    long at = block_at(m, name);
    if (at < 0) return -1;
    size_t copied = 0;
    if (n) block_walk(m, (size_t)at, offset, to, n, &copied);
    return (long)copied;
}

int block_write(const struct module* m, const char* name, const uint8_t* from, size_t n) {
    long w = written(m, name);
    if (w < 0) {
        if (blocks_n == BLOCKS || strlen(name) >= 24 || !name[0]) return -1;
        w = (long)blocks_n++;
        blocks[w].m = m;
        memcpy(blocks[w].name, name, strlen(name) + 1);
        blocks[w].room = 0;
    }
    if (n > blocks[w].room) {
        size_t room = (n + 1023) & ~(size_t)1023;
        if (room > ARENA - arena_n) { say("files: no room for a written block\n"); return -1; }
        blocks[w].at = arena + arena_n;
        blocks[w].room = room;
        arena_n += room;
    }
    memcpy(blocks[w].at, from, n);
    blocks[w].len = n;
    if (name[0] != '~') dirty_seq++;
    return 0;
}
