/* The MMU and the caches, on: NEos's arch/arm64/mmu.c without its memory walls and its other cores. One table covers 4 GB, each
 * address at itself:
 *   0x00000000-0x3EFFFFFF  RAM, cached
 *   0x3F000000-0x3FFFFFFF  peripherals, device memory
 *   0x40000000-0x7FFFFFFF  the timers and interrupts of the cores, device memory
 * mmu_uncache() turns a range (the framebuffer, which the screen's hardware reads behind our back) into uncached memory, and
 * cache_flush() writes a range out before the firmware or a controller reads it, and drops it before they have written it.
 * build.sh leaves this out with MMU=0. Nothing here is proven. QEMU has no caches to get wrong; a real Pi 3B+ has started with it. */
#include <stddef.h>
#include <stdint.h>
#include "base.h"

#define BLOCK      0x1ull
#define TABLE      0x3ull
#define AF         (1ull << 10)
#define SH_INNER   (3ull << 8)
#define ATTR(n)    ((uint64_t)(n) << 2)
#define UXN        (1ull << 54)
#define PXN        (1ull << 53)
#define NORMAL     (BLOCK | ATTR(0) | SH_INNER | AF | UXN)
#define DEVICE     (BLOCK | ATTR(1) | AF | UXN | PXN)
#define UNCACHED   (BLOCK | ATTR(2) | SH_INNER | AF | UXN | PXN)

/* Not in .bss, which start.S zeroes after it has called mmu_start. */
static uint64_t l1[512] __attribute__((aligned(4096), section(".data.tables")));
static uint64_t l2[512] __attribute__((aligned(4096), section(".data.tables")));
static int g_on;

static void tlb_flush(void) {
    __asm__ volatile("dsb ishst\n tlbi vmalle1is\n dsb ish\n isb");
}

/* Throw away whatever the firmware left in the data caches. */
static void dcache_invalidate_all(void) {
    uint64_t clidr;
    __asm__ volatile("mrs %0, clidr_el1" : "=r"(clidr));
    for (int level = 0; level < 7; level++) {
        unsigned type = (clidr >> (level * 3)) & 7;
        if (type < 2) continue;                    /* no data cache here */
        uint64_t ccsidr;
        __asm__ volatile("msr csselr_el1, %0\n isb" : : "r"((uint64_t)(level << 1)));
        __asm__ volatile("mrs %0, ccsidr_el1" : "=r"(ccsidr));
        unsigned line  = (ccsidr & 7) + 4;
        unsigned ways  = ((ccsidr >> 3) & 0x3ff) + 1;
        unsigned sets  = ((ccsidr >> 13) & 0x7fff) + 1;
        unsigned wshift = ways > 1 ? (unsigned)__builtin_clz(ways - 1) : 32;
        for (unsigned w = 0; w < ways; w++)
            for (unsigned s = 0; s < sets; s++) {
                uint64_t v = ((uint64_t)s << line) | (uint64_t)(level << 1);
                if (wshift < 32) v |= (uint64_t)w << wshift;
                __asm__ volatile("dc isw, %0" : : "r"(v));
            }
    }
    __asm__ volatile("dsb ish\n isb");
}

void mmu_start(void) {
    uint64_t el, sctlr;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    if (((el >> 2) & 3) != 1) return;              /* only set up for EL1 */
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    if (sctlr & 1) { g_on = 1; return; }
    for (int i = 0; i < 512; i++) {
        uint64_t addr = (uint64_t)i << 21;
        l2[i] = addr | (i < 504 ? NORMAL : DEVICE);
        l1[i] = 0;
    }
    l1[0] = (uint64_t)(uintptr_t)l2 | TABLE;
    l1[1] = 0x40000000ull | DEVICE;
    /* attr0 normal write-back, attr1 device, attr2 normal uncached */
    __asm__ volatile("msr mair_el1, %0" : : "r"((uint64_t)0x4400ff));
    /* 4 GB, 4 KB pages, cached table walks, upper half off, 36-bit PA */
    __asm__ volatile("msr tcr_el1, %0" : : "r"((uint64_t)0x100803520ull));
    __asm__ volatile("msr ttbr0_el1, %0\n isb" : : "r"((uint64_t)(uintptr_t)l1));
    tlb_flush();
    __asm__ volatile("ic iallu\n dsb ish\n isb");
    dcache_invalidate_all();
    sctlr |= (1u << 0) | (1u << 2) | (1u << 12);    /* MMU, D-cache, I-cache */
    __asm__ volatile("msr sctlr_el1, %0\n isb" : : "r"(sctlr));
    g_on = 1;
}

int mmu_is_on(void) { return g_on; }

void cache_flush(const void* addr, size_t size) {
    if (!g_on) return;
    uintptr_t a = (uintptr_t)addr & ~63ul, end = (uintptr_t)addr + size;
    for (; a < end; a += 64) __asm__ volatile("dc civac, %0" : : "r"(a));
    __asm__ volatile("dsb sy");
}

void mmu_uncache(const void* addr, size_t size) {
    if (!g_on || !size) return;
    uintptr_t first = (uintptr_t)addr >> 21, last = ((uintptr_t)addr + size - 1) >> 21;
    if (last >= 504) return;
    cache_flush((const void*)(first << 21), (last - first + 1) << 21);
    for (uintptr_t i = first; i <= last; i++)
        if ((l2[i] & 3) == BLOCK) l2[i] = ((uint64_t)i << 21) | UNCACHED;
    tlb_flush();
}
