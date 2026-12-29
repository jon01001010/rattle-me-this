/* A module's footer (cas10), header (cas9) and data blocks. What a value or a block is, and what a change changes, is decided by the
 * proven crates footer and blocks. Here are only the tables that they work on, and the calls with C's texts.
 * A value or a block that a module writes is kept in memory, over what the text says, and save.c writes it into the module's file. */
#include "glue.h"

uint32_t dirty_seq;

#define SETS 96                   /* keys that can be set for one module: ROOM in the crate */
#define BLOCKS 256
#define ARENA (4u << 20)
static footer_Entry sets[MODS * SETS];
static uint64_t set_counts[MODS];
static blocks_Block blocks[BLOCKS];
static blocks_Store store;
static uint8_t arena[ARENA];

/* The arguments that every call has: the module's own text, and the tables. */
#define TEXT(m) REF(u8, (m)->text, (m)->text_len)
#define KEY(key) REF(u8, key, strlen(key))
#define WHO(m) ((uint64_t)((m) - mods))
#define FOOTER(m) TEXT(m), (m)->footer, REF(footer_Entry, sets, MODS * SETS), REF(usize, set_counts, MODS), WHO(m)
#define CHANGE(m) TEXT(m), (m)->footer, MUT(footer_Entry, sets, MODS * SETS), MUT(usize, set_counts, MODS), WHO(m)
#define HELD(m, name) TEXT(m), place_of(m, name), REF(blocks_Block, blocks, BLOCKS), (uint8_t*)&store, REF(u8, arena, ARENA), WHO(m), KEY(name)

static int texted(core_option_Option_of_usize n, char* to) {
    if (!n.tag) return -1;
    to[n.u.v1.f0] = 0;
    return (int)n.u.v1.f0;
}

/* A value is asked for far more often than it changes (the desktop asks about 80 times a second, and a footer has about 80 lines
 * to go through). NEos keeps each module's footer as a table of keys; here the answers of footer::read are remembered, until
 * anything about any footer or any module changes (dirty_seq). */
static struct remembered { uint32_t seq; uint16_t who; int16_t len; uint32_t cap; const uint8_t* text; char key[24]; char value[64]; } remembered[1024];

int footer_get(const struct module* m, const char* key, char* to, size_t max) {
    size_t kn = strlen(key);
    uint32_t h = (uint32_t)WHO(m) * 2654435761u;
    for (size_t i = 0; i < kn; i++) h = (h ^ (uint8_t)key[i]) * 16777619u;
    struct remembered* r = &remembered[(h >> 10) & 1023];
    if (kn < sizeof r->key && r->seq == dirty_seq + 1 && r->who == WHO(m) && r->text == m->text && memcmp(r->key, key, kn + 1) == 0
        && (r->len < 0 ? r->cap == max : (size_t)r->len + 1 < max)) {
        if (r->len < 0) return -1;
        memcpy(to, r->value, (size_t)r->len + 1);
        return r->len;
    }
    int n = texted(footer_read(FOOTER(m), KEY(key), MUT(u8, to, max - 1)), to);
    if (kn < sizeof r->key && n < (int)sizeof r->value && (n < 0 || (size_t)n + 1 < max)) {
        r->seq = dirty_seq + 1; r->who = (uint16_t)WHO(m); r->len = (int16_t)n; r->cap = (uint32_t)max; r->text = m->text;
        memcpy(r->key, key, kn + 1);
        if (n >= 0) memcpy(r->value, to, (size_t)n + 1);
    }
    return n;
}

int header_get(const struct module* m, const char* key, char* to, size_t max) {
    return texted(footer_header(TEXT(m), KEY(key), MUT(u8, to, max - 1)), to);
}

enum { DONE, NOTHING, TOO_LONG, FULL };
static int changed(footer_Did did) {
    if (did.tag == NOTHING || did.tag == TOO_LONG) return 0;
    if (did.tag == FULL) say("files: no room for another footer value\n");
    dirty_seq++;
    return did.tag == DONE;
}

/* May this key and value stand in a footer? A line of the file is `// KEY: VALUE`. A line break in either, or a blank or a colon in the
 * key, would make another file than the one meant, and `cas10` begins a footer. NEos's c10_ok; its values have at most 79 letters. */
static int may_stand(const char* key, const char* value) {
    if (!key[0] || strcmp(key, "cas10") == 0 || strcmp(key, "changed") == 0 || strlen(value) >= 80) return 0;
    for (; *key; key++) if ((uint8_t)*key <= ' ' || *key == ':') return 0;
    for (; *value; value++) if (*value == '\n' || *value == '\r') return 0;
    return 1;
}

void footer_set(const struct module* m, const char* key, const char* value) {
    if (may_stand(key, value) && changed(footer_change(CHANGE(m), KEY(key), KEY(value)))) mods[WHO(m)].footer_dirty = 1;
}

/* For save.c: value `i` that is kept for the module, if it was set and is no default. -1: there are no more. 0: a default. */
int footer_set_at(const struct module* m, size_t i, const char** key, size_t* key_len, const char** value, size_t* value_len) {
    if (i >= set_counts[WHO(m)]) return -1;
    const footer_Entry* e = &sets[WHO(m) * SETS + i];
    *key = (const char*)&e->f0; *key_len = e->f1; *value = (const char*)&e->f2; *value_len = e->f3;
    return !e->f4;
}
int footer_was_set(const struct module* m, const char* key, size_t len, size_t* which, const char** value, size_t* value_len) {
    const char* k;
    size_t n;
    for (size_t i = 0; footer_set_at(m, i, &k, &n, value, value_len) >= 0; i++)
        if (n == len && memcmp(k, key, len) == 0) { *which = i; return footer_set_at(m, i, &k, &n, value, value_len); }
    return 0;
}

/* A default: it is the value only while the module's own footer has no such key, and no module has set one. */
void footer_default(const struct module* m, const char* key, const char* value) { changed(footer_give_default(CHANGE(m), KEY(key), KEY(value))); }

/* The footer's keys, counted: those of the text in its order, then those that were added. NEos keeps them in the order of the
 * shared defaults instead. */
int footer_count(const struct module* m) {
    uint8_t none;
    return (int)footer_nth(FOOTER(m), ~0ull, MUT(u8, &none, 0)).u.v1.f0;
}

int footer_item(const struct module* m, int index, char* key, char* value, size_t max) {
    footer_Item item = footer_nth(FOOTER(m), (uint64_t)index, MUT(u8, key, 23));
    if (item.tag) return 0;
    key[item.u.v0.f0] = 0;
    footer_get(m, key, value, max);
    return 1;
}

footer_Grant footer_grant(const struct module* m) { return footer_grants(FOOTER(m)); }

/* Where a block is in its module's text, or that it isn't there: blocks_find walks the whole text, and a module that reads a file in
 * small parts asks for the same block thousands of times. A text never changes while its module is there, so an answer stays right, and
 * its address tells which text it is about. */
static struct place { const uint8_t* text; size_t len; char name[24]; core_option_Option_of_usize at; } places[256];
static core_option_Option_of_usize place_of(const struct module* m, const char* name) {
    size_t n = strlen(name);
    if (n >= sizeof places[0].name) return blocks_find(TEXT(m), KEY(name));
    uint32_t mix = (uint32_t)WHO(m) + 2166136261u;
    for (size_t i = 0; i < n; i++) mix = (mix ^ (uint8_t)name[i]) * 16777619u;
    struct place* p = &places[mix >> 24];
    if (p->text != m->text || p->len != m->text_len || strcmp(p->name, name) != 0) {
        p->at = blocks_find(TEXT(m), KEY(name));
        p->text = m->text;
        p->len = m->text_len;
        memcpy(p->name, name, n + 1);
    }
    return p->at;
}

long block_size(const struct module* m, const char* name) {
    core_option_Option_of_usize n = blocks_size(HELD(m, name));
    return n.tag ? (long)n.u.v1.f0 : -1;
}

long block_read(const struct module* m, const char* name, size_t offset, uint8_t* to, size_t max) {
    core_option_Option_of_usize n = blocks_read(HELD(m, name), offset, MUT(u8, to, max));
    return n.tag ? (long)n.u.v1.f0 : -1;
}

int block_write(const struct module* m, const char* name, const uint8_t* from, size_t n) {
    if (!blocks_write(MUT(blocks_Block, blocks, BLOCKS), (uint8_t*)&store, MUT(u8, arena, ARENA), WHO(m), KEY(name), REF(u8, from, n))) {
        if (name[0] && strlen(name) < 24) say("files: no room for a written block\n");
        return -1;
    }
    if (name[0] != '~') { dirty_seq++; mods[WHO(m)].text_dirty = 1; }
    return 0;
}

/* For save.c: block `i` of all that were written. -1: there are no more. 0: another module's. */
int block_at_place(const struct module* m, size_t i, const char** name, size_t* name_len, const uint8_t** at, size_t* n) {
    if (i >= store.f0) return -1;
    if (blocks[i].f0 != WHO(m)) return 0;
    *name = (const char*)&blocks[i].f1; *name_len = blocks[i].f2; *at = arena + blocks[i].f3; *n = blocks[i].f4;
    return 1;
}
const uint8_t* block_written(const struct module* m, const char* name, size_t len, size_t* which, size_t* n) {
    const char* has;
    size_t has_len;
    const uint8_t* at;
    for (int is; (is = block_at_place(m, *which, &has, &has_len, &at, n)) >= 0; ++*which)
        if (is && has_len == len && memcmp(has, name, len) == 0) return at;
    return NULL;
}

/* The module is taken out: the next one in its slot, or with its text's memory, starts with nothing of it. */
void files_forget(const struct module* m) {
    set_counts[WHO(m)] = 0;
    blocks_forget(MUT(blocks_Block, blocks, BLOCKS), (uint8_t*)&store, WHO(m));
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++) if (places[i].text == m->text) places[i].text = NULL;
}
