/* Writing to the SD card, as NEos's exo kernel does it: files are the module storage.nb's work, called by name, 4 KB a call
 * (NEos's fs/fat_call.c), and the kernel only writes the sectors that storage.nb hands it (host_block_write in services.c). storage.nb
 * keeps a journal, so a save that is cut off is finished at the next start or was never begun.
 *
 * A module is saved into its own .nb file (NEos's shell/shell_host.c, save_app and shell_cas10_flush): its code, its data blocks and
 * its footer. When only footer values changed, only the footer is written, in its place. The new file is the old text with the changed
 * parts put in; everything else is carried over byte for byte. NEos builds it anew from what it has read, so there a file that holds more
 * than is kept is refused. Here only a file whose footer is not at its end is.
 *
 * A save that fails is not forgotten: the module keeps its changes in memory, and why (`unsaved`). Nothing polls the card: they are
 * written when another module's save goes through, or when the person asks (host_save_again). Nothing in this file is proven. */
#include "glue.h"

#define PIECE 4096
#define FOOT_MOST 65536           /* the room for a footer */
#define FOOT_BLANKS 2000
#define LINE_PAD 40               /* a footer line is filled up to this, so that a longer value moves nothing behind it */
#define CHANGED_MOST 512

#define WHY_CARD "the card did not take it (out, full or not answering)"
#define WHY_MORE "its file holds more than is kept here, so it is left as it is"

/* ── Calls of storage.nb ────────────────────────────────────────────── */

static int storage(const char* fn, uint32_t* args, size_t n, const struct give* gives) {
    long f = function_named(name_id((const uint8_t*)fn, strlen(fn), 0));
    if (f < 0 || functions[f].f0 == 0 || shapes[f].f0 != n) return -1;
    struct ran ran = run_function(AS_KERNEL, f, args, n, gives);
    if (ran.how != RAN_DONE) { say("save: "); say(fn); say(" did not finish: "); say(ran_text(&ran)); say("\n"); return -1; }
    return ran.has_value ? (int)ran.value : -1;
}
#define TEXT_OF(t) {(t), NULL, strlen(t) + 1}

/* After the last piece: did it really go in? storage.nb keeps a save's pieces until it is asked something else. */
static int went_in(void) {
    uint32_t args[2] = {0, 9};
    card_changed();
    return storage("storage_info", args, 2, NULL) == 0;
}
static int file_put(const char* fn, const char* dir, const char* name, const uint8_t* from, size_t n) {
    static const uint8_t none;
    uint32_t args[5] = {0, 0, 0, 0, (uint32_t)n};
    struct give gives[5] = {{0}, TEXT_OF(dir), TEXT_OF(name), {n ? from : &none, NULL, n ? n : 1}, {0}};
    return storage(fn, args, 5, gives) == 0;
}
static int file_put_at(const char* dir, const char* name, size_t at, const uint8_t* from, size_t n) {
    for (size_t done = 0; done < n; ) {
        size_t k = n - done > PIECE ? PIECE : n - done;
        uint32_t args[6] = {0, 0, 0, (uint32_t)(at + done), 0, (uint32_t)k};
        struct give gives[6] = {{0}, TEXT_OF(dir), TEXT_OF(name), {0}, {from + done, NULL, k}, {0}};
        if (storage("storage_write_at", args, 6, gives) != 0) return 0;
        done += k;
    }
    return 1;
}
static int named(const char* fn, const char* dir, const char* name) {
    uint32_t args[3] = {0};
    struct give gives[3] = {{0}, TEXT_OF(dir), TEXT_OF(name)};
    return storage(fn, args, 3, gives);
}

/* 1: the bytes are at the file's end now. The file is made if there is none. */
int card_append(const char* dir, const char* name, const uint8_t* from, size_t n) {
    int ok = 1;
    size_t done = 0;
    do {
        size_t k = n - done > PIECE ? PIECE : n - done;
        ok = file_put("storage_append", dir, name, from + done, k);
        done += k;
    } while (ok && done < n);
    return went_in() && ok;
}
int card_delete(const char* dir, const char* name) {
    int ok = named("storage_delete", dir, name) == 0;
    return went_in() && ok;
}

/* ── A module's file, put together ──────────────────────────────────── */

/* The file being written, a piece at a time. */
static struct { const char *dir, *name; uint8_t piece[PIECE]; size_t n, written; int begun, ok; } out;
static void out_piece(void) {
    if (out.ok) out.ok = file_put(out.begun ? "storage_append" : "storage_write", out.dir, out.name, out.piece, out.n);
    out.begun = 1;
    out.written += out.n;
    out.n = 0;
}
static void emit(const void* from, size_t n) {
    const uint8_t* p = from;
    while (n && out.ok) {
        size_t k = PIECE - out.n < n ? PIECE - out.n : n;
        memcpy(out.piece + out.n, p, k);
        out.n += k; p += k; n -= k;
        if (out.n == PIECE) out_piece();
    }
}
static void emit_text(const char* t) { emit(t, strlen(t)); }

static size_t line_end(const uint8_t* t, size_t len, size_t at) { while (at < len && t[at] != '\n') at++; return at; }
static int begins(const uint8_t* t, size_t len, size_t at, const char* with) {
    size_t n = strlen(with);
    return at + n <= len && memcmp(t + at, with, n) == 0;
}

/* The block's lines. A 0 ends its text, as in NEos: a file with a 0 in it could not be read again there. */
static void emit_block(const char* name, size_t name_len, const uint8_t* t, size_t n) {
    emit_text("// data "); emit(name, name_len); emit_text("\n");
    for (size_t i = 0; i < n; i++) if (!t[i]) n = i;
    for (size_t at = 0;; ) {
        size_t end = line_end(t, n, at);
        emit_text("//| "); emit(t + at, end - at); emit_text("\n");
        if (end >= n) break;
        at = end + 1;
    }
    emit_text("// end "); emit(name, name_len); emit_text("\n");
}

/* The text up to its footer, with the blocks that were written in the place of the old ones, and new ones at the end. */
static void emit_body(const struct module* m) {
    const uint8_t* t = m->text;
    size_t len = m->footer, kept = 0;
    static uint8_t seen[256];
    memset(seen, 0, sizeof seen);
    for (size_t at = 0, end; at < len; at = end + 1) {
        end = line_end(t, len, at);
        if (!begins(t, len, at, "// data ")) continue;
        size_t name = at + 8, stop = end;
        while (stop > name && (t[stop - 1] == ' ' || t[stop - 1] == '\r')) stop--;
        size_t which = 0, n;
        const uint8_t* now = block_written(m, (const char*)t + name, stop - name, &which, &n);
        if (!now) continue;
        size_t after = end < len ? end + 1 : len;
        while (begins(t, len, after, "//|")) { after = line_end(t, len, after); if (after < len) after++; }
        if (begins(t, len, after, "// end ") && begins(t, len, after + 7, "") && after + 7 + (stop - name) <= len
            && memcmp(t + after + 7, t + name, stop - name) == 0) { after = line_end(t, len, after); if (after < len) after++; }
        emit(t + kept, at - kept);
        emit_block((const char*)t + name, stop - name, now, n);
        if (which < sizeof seen) seen[which] = 1;
        kept = after;
        end = after - 1;
    }
    emit(t + kept, len - kept);
    if (len && t[len - 1] != '\n') emit_text("\n");
    const char* name;
    size_t name_len, n;
    const uint8_t* now;
    int is_new = 0;
    for (size_t i = 0; block_at_place(m, i, &name, &name_len, &now, &n) >= 0; i++) {
        if (block_at_place(m, i, &name, &name_len, &now, &n) == 0 || seen[i] || name[0] == '~') continue;
        emit_text("\n");
        emit_block(name, name_len, now, n);
        is_new = 1;
    }
    if (is_new || m->footer == m->text_len) emit_text("\n");
}

struct line { char* to; size_t n; int ok; };
static void put_in(struct line* l, const void* from, size_t n) {
    if (l->n + n > FOOT_MOST) { l->ok = 0; return; }
    memcpy(l->to + l->n, from, n);
    l->n += n;
}
static void put_line(struct line* l, const char* key, size_t key_len, const char* value, size_t value_len) {
    size_t from = l->n;
    put_in(l, "// ", 3); put_in(l, key, key_len); put_in(l, ": ", 2); put_in(l, value, value_len);
    while (l->ok && l->n - from < LINE_PAD) put_in(l, " ", 1);
    put_in(l, "\n", 1);
}

static char changed[CHANGED_MOST];
static size_t changed_n;
static void note_changed(const char* a, const char* b, size_t bn) {
    size_t an = strlen(a);
    for (size_t at = 0; at < changed_n; at++) {
        size_t end = at;
        while (end < changed_n && changed[end] != ' ') end++;
        if (end - at == an + bn && memcmp(changed + at, a, an) == 0 && memcmp(changed + at + an, b, bn) == 0) return;
        at = end;
    }
    if (an + bn == 0 || changed_n + an + bn + 2 >= sizeof changed) return;
    if (changed_n) changed[changed_n++] = ' ';
    memcpy(changed + changed_n, a, an); changed_n += an;
    memcpy(changed + changed_n, b, bn); changed_n += bn;
}

/* The footer with the values that were set, and last what changed while the system ran: an update of NEos keeps those. A default that
 * the module was only given is not written. How long it is, or 0: there is no room. */
static size_t footer_text(const struct module* m, char* to) {
    struct line l = {to, 0, 1};
    const uint8_t* t = m->text;
    size_t len = m->text_len;
    static uint8_t seen[128];
    const char *key, *value;
    size_t kn, vn;
    memset(seen, 0, sizeof seen);
    changed_n = 0;
    int listed = 0;
    if (m->footer == len) put_in(&l, "// cas10: 1\n", 12);
    for (size_t at = m->footer, end; at < len; at = end + 1) {
        end = line_end(t, len, at);
        size_t k = at + 2, colon;
        while (k < end && t[k] == ' ') k++;
        for (colon = k; colon < end && t[colon] != ':'; colon++) {}
        int has_key = at > m->footer && begins(t, len, at, "//") && colon < end && colon > k;
        if (has_key && colon - k == 7 && memcmp(t + k, "changed", 7) == 0) {
            listed = 1;
            for (size_t i = colon + 1; i < end; i++) {
                size_t word = i;
                while (i < end && t[i] != ' ' && t[i] != '\r') i++;
                note_changed("", (const char*)t + word, i - word);
            }
            continue;
        }
        size_t which = 0;
        if (has_key && footer_was_set(m, (const char*)t + k, colon - k, &which, &value, &vn)) {
            if (which < sizeof seen) seen[which] = 1;
            put_line(&l, (const char*)t + k, colon - k, value, vn);
            continue;
        }
        put_in(&l, t + at, end - at);
        put_in(&l, "\n", 1);
    }
    if (!listed) note_changed("*", "", 0);         /* a file of before that line was thought of: all of it counts as changed */
    for (size_t i = 0; footer_set_at(m, i, &key, &kn, &value, &vn) >= 0; i++) {
        if (footer_set_at(m, i, &key, &kn, &value, &vn) == 0) continue;
        if (!seen[i]) put_line(&l, key, kn, value, vn);
        note_changed("", key, kn);
    }
    const uint8_t* now;
    for (size_t i = 0; block_at_place(m, i, &key, &kn, &now, &vn) >= 0; i++)
        if (block_at_place(m, i, &key, &kn, &now, &vn) > 0 && key[0] != '~') note_changed("block:", key, kn);
    put_line(&l, "changed", 7, changed, changed_n);
    return l.ok ? l.n : 0;
}

/* ── Saving ─────────────────────────────────────────────────────────── */

/* A file name of 8 letters for a module that has none yet. */
static void pick_file(struct module* m) {
    char base[9];
    size_t o = 0;
    for (; o < 8 && o < m->name_len; o++) {
        char c = m->name[o];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        base[o] = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : '_';
    }
    for (int i = 0; i < 100; i++) {
        size_t n = i && o > 5 ? 5 : o;
        memset(m->file, 0, sizeof m->file);
        memcpy(m->file, base, n);
        if (i) { m->file[n++] = '~'; if (i > 9) m->file[n++] = (char)('0' + i / 10); m->file[n++] = (char)('0' + i % 10); }
        memcpy(m->file + n, ".NB", 4);
        int taken = named("storage_exists", CARD_DIR, m->file) != 0;
        for (size_t k = 1; k < mods_n && !taken; k++) taken = &mods[k] != m && strcmp(mods[k].file, m->file) == 0;
        if (!taken) return;
    }
    m->file[0] = 0;
}

static void say_saved(const struct module* m, const char* what, uint64_t start) {
    say("[save] "); say_bytes((const uint8_t*)m->name, m->name_len); say(": "); say(what); say(m->file); say(", ");
    say_number(milliseconds() - start); say(" ms\n");
}

static char foot[FOOT_MOST];

/* Only the footer, over the old one. 1: saved, 0: not this way, -1: the card failed. */
static int save_footer(struct module* m, size_t n) {
    uint8_t there[9];
    size_t was = m->file_len - m->file_foot;
    if (m->file_foot >= m->file_len || named("storage_size", CARD_DIR, m->file) != (int)m->file_len
        || card_read(CARD_DIR, m->file, (uint32_t)m->file_foot, there, 9) != 9 || memcmp(there, "// cas10:", 9) != 0) return 0;
    if (n < was) {
        /* Filled up with blanks, which its reader drops, so that the file never gets shorter. */
        if (was > FOOT_MOST || was - n > FOOT_BLANKS) return 0;
        memset(foot + n - 1, ' ', was - n);
        n = was;
        foot[n - 1] = '\n';
    }
    int ok = file_put_at(CARD_DIR, m->file, m->file_foot, (const uint8_t*)foot, was);
    if (ok && n > was) ok = file_put("storage_append", CARD_DIR, m->file, (const uint8_t*)foot + was, n - was);
    if (!went_in() || !ok) return -1;
    m->file_len = m->file_foot + n;
    return 1;
}

/* A module into its file. NULL: saved, else why not. */
static const char* save_one(struct module* m, int footer_only) {
    uint64_t start = milliseconds();
    if (!card_stat(0)) return "there is no card";
    static const char writer[] = "storage_write";
    long f = function_named(name_id((const uint8_t*)writer, sizeof writer - 1, 0));
    if (f < 0 || functions[f].f0 == 0) return "the module storage.nb, which writes the card, is not loaded";
    if (m->footer < m->text_len) {
        /* Its last `// cas10:` has to begin a line, and only comments may follow. */
        if (m->footer && m->text[m->footer - 1] != '\n') return WHY_MORE;
        for (size_t at = m->footer, end; at < m->text_len; at = end + 1) {
            end = line_end(m->text, m->text_len, at);
            size_t i = at;
            while (i < end && (m->text[i] == ' ' || m->text[i] == '\r' || m->text[i] == '\t')) i++;
            if (i < end && !begins(m->text, m->text_len, at, "//")) return WHY_MORE;
        }
    }
    size_t n = footer_text(m, foot);
    if (!n) return "its footer is too long to save";
    if (footer_only && m->file[0]) {
        int did = save_footer(m, n);
        if (did < 0) return WHY_CARD;
        if (did > 0) { say_saved(m, "its footer is saved in ", start); return NULL; }
        n = footer_text(m, foot);
    }
    if (!m->file[0]) pick_file(m);
    if (!m->file[0]) return "no file name is free for it";
    out.dir = CARD_DIR; out.name = m->file; out.n = out.written = 0; out.begun = 0; out.ok = 1;
    emit_body(m);
    size_t at = out.written + out.n;
    emit(foot, n);
    if (out.ok && (out.n || !out.begun)) out_piece();
    if (!went_in() || !out.ok) return WHY_CARD;
    m->file_foot = at;
    m->file_len = out.written;
    say_saved(m, "saved in ", start);
    return NULL;
}

static int save_said(struct module* m, int footer_only) {
    const char* why = save_one(m, footer_only);
    if (why) { say("[save] "); say_bytes((const uint8_t*)m->name, m->name_len); say(": NOT SAVED: "); say(why); say("\n"); }
    if (!why != !m->unsaved) dirty_seq++;           /* the bar shows it, or no more */
    m->unsaved = why;
    return !why;
}

int saves_waiting(void) {
    int n = 0;
    for (size_t i = 1; i < mods_n; i++) n += mods[i].name && mods[i].unsaved && strcmp(mods[i].unsaved, WHY_MORE) != 0;
    return n;
}

/* Those that waited, once the card answers again. */
int saves_retry(void) {
    int wrote = 0;
    for (size_t i = 1; i < mods_n; i++)
        if (mods[i].name && mods[i].unsaved && strcmp(mods[i].unsaved, WHY_MORE) != 0) wrote += save_said(&mods[i], 0);
    return wrote;
}

int save_pending(void) {
    if (!card_stat(0)) return 0;
    for (size_t i = 1; i < mods_n; i++) if (mods[i].name && (mods[i].footer_dirty || mods[i].text_dirty)) return 1;
    return 0;
}

/* Changed modules into their own files, at most `most` of them. How many were written. The loop has one written at a time and looks
 * after the pointer and the keys between two. NEos's writes all of them at once. */
int save_changed(size_t most) {
    static int busy;
    int wrote = 0;
    if (busy || !card_stat(0)) return 0;
    busy = 1;
    for (size_t i = 1; i < mods_n && most; i++) {
        struct module* m = &mods[i];
        if (!m->name || !(m->footer_dirty || m->text_dirty)) continue;
        int footer_only = !m->text_dirty && !m->unsaved;
        m->footer_dirty = m->text_dirty = 0;
        if (!m->is_temp) { wrote += save_said(m, footer_only); most--; }
    }
    if (wrote && saves_waiting()) wrote += saves_retry();
    busy = 0;
    return wrote;
}
