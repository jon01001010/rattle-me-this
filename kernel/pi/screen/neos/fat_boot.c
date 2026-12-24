/* fat_boot.c — see fat_boot.h. Read only, one sector at a time (whole
 * sectors of a file straight into the caller's buffer). The mount follows
 * fat.c's mount_at / fat_mount step for step, so both find the same
 * volume. */
#include "fat_boot.h"
#include <string.h>

#ifndef SEC          /* 512 always; tests/cbmc/fatboot_read.c alone makes it small */
#define SEC 512
#endif

static uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t le32(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* Two sectors kept: one for directories, boot sectors and pieces of a
 * file, one for the FAT. Each says which sector of which device it holds,
 * so a listing's callback that reads a file does not spoil the listing. */
static uint8_t       g_sec[SEC], g_fat[SEC];
static pi_block_dev* g_sec_dev;
static uint32_t      g_sec_lba;
static pi_block_dev* g_fat_dev;
static uint32_t      g_fat_lba;

static const uint8_t* sec_get(pi_block_dev* dev, uint32_t lba) {
    if (g_sec_dev != dev || g_sec_lba != lba) {
        g_sec_dev = NULL;
        if (dev->read(dev->ctx, lba, 1, g_sec) != 0) return NULL;
        g_sec_dev = dev; g_sec_lba = lba;
    }
    return g_sec;
}

/* Where the last read got to: the file (its first cluster), and the
 * cluster holding its cluster-th cluster. A file read onward in pieces
 * starts from here, not from the chain's start. */
static pi_block_dev* g_cur_dev;
static uint32_t      g_cur_first, g_cur_index, g_cur_cluster;

/* ─── Mount ───────────────────────────────────────────────────────── */

static int is_fat_type(uint8_t t) {
    return t == 0x04 || t == 0x06 || t == 0x0B || t == 0x0C || t == 0x0E;
}

static int mount_at(fatb_fs* fs, uint32_t lba) {
    const uint8_t* b = sec_get(fs->dev, lba);
    if (!b || b[510] != 0x55 || b[511] != 0xAA || le16(b + 11) != SEC) return -1;
    uint32_t spc = b[13], rsvd = le16(b + 14), nfats = b[16];
    uint32_t root_ents = le16(b + 17);
    uint32_t total = le16(b + 19) ? le16(b + 19) : le32(b + 32);
    uint32_t fatsz = le16(b + 22) ? le16(b + 22) : le32(b + 36);
    if (spc == 0 || (spc & (spc - 1)) || nfats == 0 || rsvd == 0 || fatsz == 0) return -1;
    fs->spc = spc;
    fs->fat_lba = lba + rsvd;
    fs->root_sectors = (root_ents * 32 + SEC - 1) / SEC;
    fs->root_lba = fs->fat_lba + nfats * fatsz;
    fs->data_lba = fs->root_lba + fs->root_sectors;
    uint32_t used = fs->data_lba - lba;
    if (total <= used) return -1;
    fs->n_clusters = (total - used) / spc;
    fs->root_cluster = 0;
    if (fs->n_clusters < 4085) return -1;              /* FAT12: not read */
    if (fs->n_clusters < 65525) {
        fs->bits = 16;
        if (root_ents == 0) return -1;
    } else {
        fs->bits = 32;
        fs->root_cluster = le32(b + 44);
    }
    return 0;
}

/* A GPT behind a protective MBR entry: its first partition holding FAT. */
static int mount_gpt(fatb_fs* fs) {
    const uint8_t* h = sec_get(fs->dev, 1);
    if (!h || memcmp(h, "EFI PART", 8) != 0) return -1;
    uint32_t ent_lba = le32(h + 72), n = le32(h + 80), esz = le32(h + 84);
    if (esz < 128 || esz > SEC || (SEC % esz) || n > 256) return -1;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t* b = sec_get(fs->dev, ent_lba + i * esz / SEC);
        if (!b) return -1;
        const uint8_t* e = b + (i * esz) % SEC;
        int used = 0;
        for (int j = 0; j < 16; j++) used |= e[j];
        if (!used || le32(e + 36)) continue;           /* empty, or past 2 TB */
        if (mount_at(fs, le32(e + 32)) == 0) return 0;
    }
    return -1;
}

/* The words when nothing mounts: what sector 0 (or the first
 * partition's first sector) is. */
static const char* kind_of(const uint8_t* v) {
    if (!memcmp(v + 3, "EXFAT   ", 8)) return "exFAT: format it FAT32";
    if (!memcmp(v + 3, "NTFS    ", 8)) return "NTFS: format it FAT32";
    if (!memcmp(v + 54, "FAT12", 5)) return "FAT12: format it FAT32";
    if (!memcmp(v + 54, "FAT16", 5) || !memcmp(v + 82, "FAT32", 5))
        return "a FAT volume that could not be read";
    return NULL;
}

static const char* why_not(pi_block_dev* dev) {
    const uint8_t* b = sec_get(dev, 0);
    if (!b) return "no card (its first sector could not be read)";
    if (b[510] != 0x55 || b[511] != 0xAA) return "not formatted: format it FAT32";
    const char* k = kind_of(b);
    if (k) return k;
    uint32_t first = 0;
    for (int i = 0; i < 4; i++) {
        const uint8_t* e = b + 446 + i * 16;
        if (e[4] == 0xEE) return "GPT partitions, none FAT: format it FAT32 (MBR)";
        if (e[4] && !first) first = le32(e + 8);
    }
    if (!first) return "an empty partition table: format it FAT32";
    b = sec_get(dev, first);
    if (b && (k = kind_of(b)) != NULL) return k;
    return "no FAT partition: format it FAT32";
}

int fatb_mount(fatb_fs* fs, pi_block_dev* dev, const char** why) {
    memset(fs, 0, sizeof *fs);
    fs->dev = dev;
    g_sec_dev = g_fat_dev = g_cur_dev = NULL;   /* a card put back, or written */
    if (why) *why = "no card";
    if (!dev || !dev->read) return -1;
    const uint8_t* b = sec_get(dev, 0);
    if (b && b[510] == 0x55 && b[511] == 0xAA) {
        /* FAT-typed entries first, then any entry holding FAT, then GPT,
         * then the whole disk (as fat_mount). The entries are copied: a
         * mount attempt reuses the sector buffer. */
        uint8_t ents[64];
        memcpy(ents, b + 446, 64);
        for (int pass = 0; pass < 2; pass++)
            for (int i = 0; i < 4; i++) {
                const uint8_t* e = ents + i * 16;
                uint32_t lba = le32(e + 8);
                if (!lba || !e[4] || e[4] == 0xEE || e[4] == 0x05 || e[4] == 0x0F) continue;
                if ((pass == 0) != is_fat_type(e[4])) continue;
                if (mount_at(fs, lba) == 0) return 0;
            }
        for (int i = 0; i < 4; i++)
            if (ents[i * 16 + 4] == 0xEE && mount_gpt(fs) == 0) return 0;
        if (mount_at(fs, 0) == 0) return 0;
    }
    if (why) *why = why_not(dev);
    return -1;
}

/* ─── Clusters ────────────────────────────────────────────────────── */

static int valid(fatb_fs* fs, uint32_t c) { return c >= 2 && c < fs->n_clusters + 2; }

/* The next cluster of a chain; 0 at its end or on a read error. */
static uint32_t next_of(fatb_fs* fs, uint32_t c) {
    uint32_t off = c * (fs->bits == 16 ? 2 : 4), lba = fs->fat_lba + off / SEC;
    if (g_fat_dev != fs->dev || g_fat_lba != lba) {
        g_fat_dev = NULL;
        if (fs->dev->read(fs->dev->ctx, lba, 1, g_fat) != 0) return 0;
        g_fat_dev = fs->dev; g_fat_lba = lba;
    }
    uint32_t v = fs->bits == 16 ? le16(g_fat + off % SEC) : (le32(g_fat + off % SEC) & 0x0FFFFFFF);
    return valid(fs, v) ? v : 0;
}

static uint32_t cluster_lba(fatb_fs* fs, uint32_t c) { return fs->data_lba + (c - 2) * fs->spc; }

/* ─── Folders ─────────────────────────────────────────────────────── */

/* "terminal.nb" -> "TERMINAL" "NB " (fat.c's to_83). -1 if not 8.3. */
static int to_83(const char* name, uint8_t out[11]) {
    memset(out, ' ', 11);
    int i = 0, o = 0;
    for (; name[i] && name[i] != '.'; i++) {
        if (o >= 8) return -1;
        char c = name[i];
        out[o++] = (uint8_t)(c >= 'a' && c <= 'z' ? c - 32 : c);
    }
    if (o == 0) return -1;
    if (name[i] == '.')
        for (i++, o = 8; name[i]; i++) {
            if (o >= 11 || name[i] == '.') return -1;
            char c = name[i];
            out[o++] = (uint8_t)(c >= 'a' && c <= 'z' ? c - 32 : c);
        }
    return 0;
}

static int same_83(const uint8_t* e, const uint8_t* n) {
    for (int i = 0; i < 11; i++) {
        uint8_t c = e[i];
        if (c >= 'a' && c <= 'z') c = (uint8_t)(c - 32);
        if (c != n[i]) return 0;
    }
    return 1;
}

typedef struct {               /* what a folder walk found or gives back */
    const uint8_t* n83;        /* the name looked for, or NULL: list */
    fatb_list_cb   cb;
    void*          user;
    uint32_t       cluster, size;
    int            attr;
} walk_t;

/* Walk a folder (first 0: the FAT16 root). 0 found / listed to the end
 * or stopped by cb, 1 not found, -1 a read error or a looping chain. */
static int walk(fatb_fs* fs, uint32_t first, walk_t* w) {
    uint32_t c = first, s = 0, hops = 0;
    for (;;) {
        uint32_t lba;
        if (first == 0) {
            if (s >= fs->root_sectors) break;
            lba = fs->root_lba + s;
        } else {
            if (s >= fs->spc) {
                if (!(c = next_of(fs, c)) || ++hops > fs->n_clusters + 2) break;
                s = 0;
            }
            lba = cluster_lba(fs, c) + s;
        }
        s++;
        for (int i = 0; i < SEC / 32; i++) {
            const uint8_t* b = sec_get(fs->dev, lba);    /* again: cb may read */
            if (!b) return -1;
            const uint8_t* e = b + i * 32;
            if (e[0] == 0) return w->n83 ? 1 : 0;
            if (e[0] == 0xE5 || (e[11] & 0x0F) == 0x0F || (e[11] & 0x08)) continue;
            uint32_t ec = le16(e + 26) | (fs->bits == 32 ? (uint32_t)le16(e + 20) << 16 : 0);
            if (w->n83) {
                if (!same_83(e, w->n83)) continue;
                w->cluster = ec; w->size = le32(e + 28); w->attr = e[11];
                return 0;
            }
            if (e[0] == '.') continue;
            char name[13];
            int o = 0;
            for (int k = 0; k < 8 && e[k] != ' '; k++) name[o++] = (char)e[k];
            if (e[8] != ' ') {
                name[o++] = '.';
                for (int k = 8; k < 11 && e[k] != ' '; k++) name[o++] = (char)e[k];
            }
            name[o] = 0;
            if (w->cb(w->user, name, le32(e + 28), (e[11] & 0x10) != 0)) return 0;
        }
    }
    if (first != 0 && hops > fs->n_clusters + 2) return -1;
    return w->n83 ? 1 : 0;
}

/* "" -> the root; "MODULES" -> its first cluster. 0, or -1. */
static int folder(fatb_fs* fs, const char* dir, uint32_t* first) {
    *first = fs->bits == 32 ? fs->root_cluster : 0;
    if (!dir || !dir[0]) return 0;
    uint8_t n[11];
    walk_t w = { n, 0, 0, 0, 0, 0 };
    if (to_83(dir, n) != 0 || walk(fs, *first, &w) != 0 || !(w.attr & 0x10)) return -1;
    *first = w.cluster;
    return valid(fs, w.cluster) ? 0 : -1;
}

int fatb_list(fatb_fs* fs, const char* dir, fatb_list_cb cb, void* user) {
    uint32_t first;
    walk_t w = { 0, cb, user, 0, 0, 0 };
    if (!cb || folder(fs, dir, &first) != 0) return -1;
    return walk(fs, first, &w) < 0 ? -1 : 0;
}

/* ─── Files ───────────────────────────────────────────────────────── */

int fatb_read_at(fatb_fs* fs, const char* dir, const char* name, uint32_t off,
                 uint8_t* buf, uint32_t n, uint32_t* got, uint32_t* size) {
    uint32_t first;
    uint8_t n83[11];
    walk_t w = { n83, 0, 0, 0, 0, 0 };
    if (got) *got = 0;
    if (to_83(name, n83) != 0 || folder(fs, dir, &first) != 0) return -1;
    if (walk(fs, first, &w) != 0 || (w.attr & 0x10)) return -1;
    if (size) *size = w.size;
    if (off >= w.size || n == 0) return 0;
    if (n > w.size - off) n = w.size - off;
    uint32_t csize = fs->spc * SEC, want = off / csize, at = 0, c = w.cluster;
    if (g_cur_dev == fs->dev && g_cur_first == w.cluster && g_cur_index <= want) {
        at = g_cur_index; c = g_cur_cluster;
    }
    for (; at < want; at++)
        if (!valid(fs, c) || !(c = next_of(fs, c))) return -1;
    uint32_t pos = off % csize, done = 0;
    while (done < n) {
        if (!valid(fs, c)) return -1;
        g_cur_dev = fs->dev; g_cur_first = w.cluster; g_cur_index = at; g_cur_cluster = c;
        uint32_t lba = cluster_lba(fs, c) + pos / SEC, in = pos % SEC;
        if (in == 0 && n - done >= SEC) {           /* whole sectors straight in */
            uint32_t secs = (csize - pos) / SEC, whole = (n - done) / SEC;
            if (whole < secs) secs = whole;
            if (fs->dev->read(fs->dev->ctx, lba, secs, buf + done) != 0) return -1;
            done += secs * SEC; pos += secs * SEC;
        } else {
            const uint8_t* b = sec_get(fs->dev, lba);
            if (!b) return -1;
            uint32_t k = SEC - in;
            if (k > n - done) k = n - done;
            memcpy(buf + done, b + in, k);
            done += k; pos += k;
        }
        if (pos >= csize && done < n) {
            if (!(c = next_of(fs, c))) return -1;
            at++; pos = 0;
        }
    }
    if (got) *got = done;
    return 0;
}
