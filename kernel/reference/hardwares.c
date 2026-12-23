/* Answers of NEos's hardware check for 150,000 calls of 600 made-up driver modules. hardwares.rt prints ours for the same calls, and
 * hardwares.py compares the two: they have to be equal, except where NEos leaves something to the driver.
 *
 * hw_listed, hw_nums, hw_dma_reg and hw_addr_ok are copied unchanged from NEos's shell/shell_host.c (commit f85b4a5e, 2026-12-23), and
 * the five functions after them are the decisions of its hs_mmio_write, hs_mmio_wait, hs_dma_open, hs_dma_move and hs_fw_prop. The
 * footers are text, as in NEos. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define CAS10_VAL 80
typedef struct { const char* key; const char* val; } c10_ent;
struct hw_kept { int idx, n, set; char val[CAS10_VAL]; uint32_t v[40]; };
typedef struct {
    const char* name;
    c10_ent c10[4];
    int n_c10;
    uint8_t* dma;
    uint32_t dma_len;
    struct hw_kept* hw;
} app_t;
static const char* cas10_get(const app_t* a, const char* key) {
    for (int i = 0; i < a->n_c10; i++) if (!strcmp(a->c10[i].key, key)) return a->c10[i].val;
    return NULL;
}
#define HW_BUS(p) ((uint32_t)(uintptr_t)(p))

/* ---- from shell/shell_host.c, unchanged ---- */
static int hw_listed(app_t* a, const char* key, uint32_t v, int ranges) {
    const char* p = a ? cas10_get(a, key) : NULL;
    while (p && *p) {
        char* e;
        unsigned long lo = strtoul(p, &e, 16);
        if (e == p) break;
        p = e;
        if (!ranges) {
            if (lo == v) return 1;
            continue;
        }
        unsigned long hi = strtoul(p, &e, 16);
        if (e == p) break;
        p = e;
        if (v >= lo && (unsigned long)v + 4 <= hi) return 1;
    }
    return 0;
}

static const uint32_t* hw_nums(app_t* a, int slot, const char* key, int* n) {
    *n = 0;
    if (!a) return NULL;
    if (!a->hw && (a->hw = calloc(2, sizeof *a->hw)) == NULL) return NULL;
    int i = a->hw[slot].idx;
    if (i < 0 || i >= a->n_c10 || strcmp(a->c10[i].key, key) != 0) {
        for (i = 0; i < a->n_c10; i++)
            if (!strcmp(a->c10[i].key, key)) break;
        a->hw[slot].set = 0;
        if (i == a->n_c10) { a->hw[slot].idx = 0; return NULL; }
        a->hw[slot].idx = i;
    }
    const char* p = a->c10[i].val;
    if (!a->hw[slot].set || strcmp(a->hw[slot].val, p) != 0) {
        int c = 0;
        a->hw[slot].set = strlen(p) < sizeof a->hw[slot].val;
        if (a->hw[slot].set) strcpy(a->hw[slot].val, p);
        while (*p && c < 40) {
            char* e;
            unsigned long x = strtoul(p, &e, 16);
            if (e == p) break;
            p = e;
            a->hw[slot].v[c++] = x > 0xFFFFFFFFul ? 0xFFFFFFFFu : (uint32_t)x;
        }
        a->hw[slot].n = c;
    }
    *n = a->hw[slot].n;
    return a->hw[slot].v;
}

static int hw_dma_reg(app_t* a, uint32_t addr) {
    int n;
    const uint32_t* v = hw_nums(a, 1, "dma_regs", &n);
    for (int i = 0; i + 2 < n; i += 3) {
        uint32_t first = v[i], step = v[i + 1], count = v[i + 2];
        if (step && addr >= first && (addr - first) % step == 0 && (addr - first) / step < count) return 1;
    }
    return 0;
}

static int hw_addr_ok(app_t* a, uint32_t addr) {
    if ((addr & 3) != 0 || addr < 0x3F000000u || addr >= 0x40100000u) return 0;
    int n;
    const uint32_t* v = hw_nums(a, 0, "mmio", &n);
    for (int i = 0; i + 1 < n; i += 2)
        if (addr >= v[i] && (uint64_t)addr + 4 <= v[i + 1]) return 1;
    return 0;
}

/* ---- the decisions of the host functions ---- */
/* hs_mmio_write: 1 and the value that goes into the register, or 0 */
static int neos_write(app_t* a, uint32_t addr, uint32_t v, uint32_t* out) {
    if (hw_addr_ok(a, addr)) {
        if (hw_dma_reg(a, addr)) {
            if (!a->dma || v >= a->dma_len) return 0;
            v = HW_BUS(a->dma + v);
        }
        *out = v;
        return 1;
    }
    return 0;
}
/* hs_mmio_wait: the time that it waits at most, or -1 */
static int64_t neos_wait(app_t* a, uint32_t addr, uint32_t us) {
    if (hw_addr_ok(a, addr)) {
        if (us > 10000) us = 10000;
        return us;
    }
    return -1;
}
/* hs_dma_open, for a module without an area. `raw` stands for what calloc gave. */
#define DMA_MOST (1u << 20)
static int neos_open(app_t* a, uint32_t want, uint8_t* raw) {
    const char* most = a ? cas10_get(a, "dma") : NULL;
    if (want && want <= DMA_MOST && most && want <= strtoul(most, NULL, 10)) {
        a->dma = raw;
        a->dma_len = want;
        return 1;
    }
    return 0;
}
/* hs_dma_move */
static int neos_move(app_t* a, uint32_t addr, uint32_t n) {
    return a && a->dma && n && addr < a->dma_len && n <= a->dma_len - addr;
}
/* hs_fw_prop */
static int neos_firmware(app_t* a, uint32_t tag, int words) {
    return !(words < 1 || words > 32 || !hw_listed(a, "fw_tags", tag, 0));
}

/* ---- the calls, as in hardwares.rt ---- */
static uint64_t seed = 1;
static uint32_t r(uint32_t n) { seed = (seed * 1103515245u + 12345u) % 2147483648u; return (uint32_t)(seed >> 8) % n; }

static uint32_t starts[3], firsts[2], steps[2];
static uint32_t nr, nt;
static uint32_t pair_addr(uint32_t k) { return k < 8 ? 0x3F980514u + 0x20 * k : 0x3F980914u + 0x20 * (k - 8); }
static uint32_t pair_len(uint32_t k) { return pair_addr(k) - 4; }

static uint32_t an_address(void) {
    static const uint32_t edge[6] = { 0x3EFFFFFCu, 0x3F000000u, 0x400FFFFCu, 0x40100000u, 0, 0xFFFFFFFCu };
    uint32_t a = r(10);
    if (a < 3) return pair_addr(r(16));
    if (a < 5) return pair_len(r(16));
    if (a == 5) { uint32_t k = r(16); return pair_addr(k) + 1 + r(3); }
    if (a == 6) { if (nr > 0) { uint32_t i = r(nr); return (uint32_t)(((uint64_t)starts[i] + 4 * r(20)) % 4294967296u); } return 0x3F980000u + 4 * r(64); }
    if (a == 7) return 0x3F980000u + 4 * r(1024);
    if (a == 8) return edge[r(6)];
    if (nt > 0) { uint32_t i = r(nt); return (uint32_t)(((uint64_t)firsts[i] + (uint64_t)steps[i] * r(20)) % 4294967296u); }
    return pair_addr(r(16)) + 4;
}

int main(void) {
    static const uint32_t bases[8] = { 0x3F980000u, 0x3F980000u, 0x3F980500u, 0x3F200000u, 0x3EFFFFF0u, 0x400FFFC0u, 0x3F980900u, 0x3F980500u };
    static const uint32_t sizes[6] = { 0x10000, 0x1000, 0x400, 0x40, 0x10, 3 };
    static const uint32_t named[4] = { 0x3F980514u, 0x3F980510u, 0x3F980914u, 0x3F980534u };
    static const uint32_t stepped[5] = { 0x20, 0x20, 4, 0, 8 };
    static const int64_t mosts[8] = { -1, 0, 4096, 65536, 262144, 1048576, 2000000, 1048576 };
    static const uint32_t wants[8] = { 65536, 262144, 4096, 1048576, 0, 1, 1048577, 300000 };
    static const uint32_t pool[6] = { 0x28001, 0x38041, 0x30041, 0x48003, 0x30002, 0 };
    static const uint32_t waits[5] = { 0, 9999, 10000, 10001, 4000000000u };
    static const uint32_t counts[6] = { 0, 1, 2, 32, 33, 4294967295u };
    for (uint32_t m = 0; m < 600; m++) {
        app_t app; memset(&app, 0, sizeof app); app.name = "driver";
        char mmio[CAS10_VAL] = "", regs[CAS10_VAL] = "", tags[CAS10_VAL] = "", dma[CAS10_VAL] = "";
        nr = r(4);
        for (uint32_t i = 0; i < nr; i++) {
            uint32_t b = r(8), off = 4 * r(16), bent = r(8) == 0 ? 1 + r(3) : 0, size = sizes[r(6)];
            starts[i] = bases[b] + (b == 0 ? 0 : off) + bent;
            sprintf(mmio + strlen(mmio), "%X %X ", (unsigned)starts[i], (unsigned)(starts[i] + size));
        }
        nt = r(3);
        for (uint32_t i = 0; i < nt; i++) {
            uint32_t f = r(5), any = 0x3F980000u + 4 * r(768), count;
            firsts[i] = f < 4 ? named[f] : any;
            steps[i] = stepped[r(5)];
            count = r(18);
            sprintf(regs + strlen(regs), "%X %X %X ", (unsigned)firsts[i], (unsigned)steps[i], (unsigned)count);
        }
        int64_t most = mosts[r(8)];
        uint32_t want = wants[r(8)];
        uint32_t nf = r(4);
        for (uint32_t i = 0; i < nf; i++) sprintf(tags + strlen(tags), "%08X ", (unsigned)pool[r(6)]);
        if (nr) { app.c10[app.n_c10].key = "mmio"; app.c10[app.n_c10++].val = mmio; }
        if (nt) { app.c10[app.n_c10].key = "dma_regs"; app.c10[app.n_c10++].val = regs; }
        if (nf) { app.c10[app.n_c10].key = "fw_tags"; app.c10[app.n_c10++].val = tags; }
        if (most >= 0) { sprintf(dma, "%lld", (long long)most); app.c10[app.n_c10].key = "dma"; app.c10[app.n_c10++].val = dma; }
        uint32_t base = 0x02000000u + (m % 8) * 0x200000u;
        int have = neos_open(&app, want, (uint8_t*)(uintptr_t)base);
        printf("O %u %lld %u %d\n", m, (long long)most, want, have);
        uint32_t len = app.dma_len;
        for (uint32_t c = 0; c < 250; c++) {
            uint32_t what = r(100);
            if (what < 60) {
                uint32_t addr = an_address(), kind = r(8), v, out = 0;
                if (kind == 0) v = r(len + 2);
                else if (kind == 1) v = (uint32_t)(((uint64_t)len + 4294967295u - r(4096)) % 4294967296u);
                else if (kind == 2) v = 4096 * r(300);
                else if (kind == 3) v = 0x7FFFF;
                else if (kind == 4) v = 0x80000 + r(4096);
                else if (kind == 5) v = r(0x80000);
                else if (kind == 6) { uint32_t e = r(4); v = e == 0 ? 0 : e == 1 ? 1 : e == 2 ? len : 4294967295u; }
                else v = 512 * (1 + r(64));
                if (neos_write(&app, addr, v, &out)) printf("W %u %u G %u | %d\n", addr, v, out, hw_dma_reg(&app, addr));
                else printf("W %u %u N | %d\n", addr, v, hw_dma_reg(&app, addr));
            } else if (what < 70) {
                uint32_t addr = an_address();
                printf("R %u %d\n", addr, hw_addr_ok(&app, addr));
            } else if (what < 75) {
                uint32_t addr = an_address(), us = waits[r(5)];
                printf("T %u %u %lld\n", addr, us, (long long)neos_wait(&app, addr, us));
            } else if (what < 85) {
                uint32_t tag = pool[r(6)], words = counts[r(6)];
                printf("F %u %u %d\n", tag, words, neos_firmware(&app, tag, (int)words));
            } else {
                uint32_t k = r(4), at, n, j;
                if (k == 0) at = r(len + 2);
                else if (k == 1) at = (uint32_t)(((uint64_t)len + 4294967295u - r(100)) % 4294967296u);
                else if (k == 2) at = 0;
                else at = 4294967280u;
                j = r(5);
                if (j == 0) n = 0;
                else if (j == 1) n = 1;
                else if (j == 2) n = r(len + 2);
                else if (j == 3) n = 4096;
                else n = 4294967295u;
                printf("M %u %u %d\n", at, n, neos_move(&app, at, n));
            }
        }
        free(app.hw);
    }
    return 0;
}
