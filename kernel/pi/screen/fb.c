/* The Pi's screen: the VideoCore mailbox and the framebuffer it gives. The requests are those of NEos's drivers/rpi/pi_mailbox.c and
 * pi_fb.c, with the same tags in the same order. Nothing here is proven. */
#include <stddef.h>
#include <stdint.h>
#include "fb.h"
#include "base.h"

#define MBOX(offset) (*(volatile uint32_t*)(uintptr_t)(0x3f00b880u + (offset)))
#define MBOX_READ MBOX(0x00)
#define MBOX_STATUS MBOX(0x18)
#define MBOX_WRITE MBOX(0x20)
#define MBOX_FULL (1u << 31)
#define MBOX_EMPTY (1u << 30)
#define PROPERTY 8u

/* 0: the firmware took the request. -1: it never had room, -2: it never answered, -3: it answered on other channels only,
 * -4: it answered, and refused. */
static int mbox_ask(volatile uint32_t* buffer) {
    uint32_t message = (((uint32_t)(uintptr_t)buffer & 0x3fffffffu) | 0x40000000u) | PROPERTY;
    uint32_t spin, buffer_size = buffer[0];
    for (spin = 0; spin < 10000000u && (MBOX_STATUS & MBOX_FULL); spin++) {}
    if (spin == 10000000u) return -1;
    cache_flush((const void*)(uintptr_t)buffer, buffer[0]);      /* the firmware reads the request in memory, and writes its answer there */
    __asm__ volatile("dmb sy" ::: "memory");
    MBOX_WRITE = message;
    for (int tries = 0; tries < 100; tries++) {
        for (spin = 0; spin < 10000000u && (MBOX_STATUS & MBOX_EMPTY); spin++) {}
        if (spin == 10000000u) return -2;
        __asm__ volatile("dmb sy" ::: "memory");
        if ((MBOX_READ & 15u) == PROPERTY) {
            /* The processor may have fetched the old bytes again on its own while the firmware wrote. Nothing else lives in the
             * buffer's cache lines, so dropping them loses nothing. */
            cache_flush((const void*)(uintptr_t)buffer, buffer_size);
            return buffer[1] == 0x80000000u ? 0 : -4;
        }
    }
    return -3;
}

/* NEos's card drivers keep their requests in buffers that share a cache line with other data. Here every request goes through a buffer
 * of its own lines. */
int mbox_call(volatile uint32_t* buffer) {
    static volatile uint32_t __attribute__((aligned(64))) own[80];
    uint32_t words = buffer[0] / 4;
    if (((uintptr_t)buffer & 63) == 0 || words > 80) return mbox_ask(buffer);
    for (uint32_t i = 0; i < words; i++) own[i] = buffer[i];
    int answer = mbox_ask(own);
    for (uint32_t i = 0; i < words; i++) buffer[i] = own[i];
    return answer;
}

/* The processor at its full clock, as NEos's mbox_arm_full_speed: unless asked, the firmware may leave a Pi 3 at its lowest. The rate
 * in Hz, 0 if the firmware did not answer. */
uint32_t arm_full_speed(void) {
    static volatile uint32_t __attribute__((aligned(64))) m[16];
    m[0] = 8 * 4; m[1] = 0;
    m[2] = 0x00030004; m[3] = 8; m[4] = 0; m[5] = 3; m[6] = 0; m[7] = 0;
    if (mbox_call(m) != 0 || m[6] == 0) return 0;
    uint32_t most = m[6];
    m[0] = 9 * 4; m[1] = 0;
    m[2] = 0x00038002; m[3] = 12; m[4] = 0; m[5] = 3; m[6] = most; m[7] = 0; m[8] = 0;
    return mbox_call(m) != 0 ? 0 : m[6];
}

int fb_start(struct fb* fb, int width, int height) {
    static volatile uint32_t __attribute__((aligned(64))) m[48];
    int i = 0;
    m[i++] = 0;
    m[i++] = 0;
    m[i++] = 0x00048003; m[i++] = 8; m[i++] = 0; m[i++] = (uint32_t)width; m[i++] = (uint32_t)height; /* the size sent to the screen */
    m[i++] = 0x00048004; m[i++] = 8; m[i++] = 0; m[i++] = (uint32_t)width; m[i++] = (uint32_t)height; /* the size in memory */
    m[i++] = 0x00048005; m[i++] = 4; m[i++] = 0; m[i++] = 32;                                          /* bits a pixel */
    m[i++] = 0x00048006; m[i++] = 4; m[i++] = 0; m[i++] = 1;                                           /* red first */
    int allocated = i;
    m[i++] = 0x00040001; m[i++] = 8; m[i++] = 0; m[i++] = 16; m[i++] = 0;                              /* the memory */
    int pitch = i;
    m[i++] = 0x00040008; m[i++] = 4; m[i++] = 0; m[i++] = 0;                                           /* bytes a row */
    m[i++] = 0;
    m[0] = (uint32_t)(i * 4);
    int answer = mbox_call(m);
    if (answer != 0) return answer;
    uint32_t address = m[allocated + 3], size = m[allocated + 4];
    if (!address || !size) return -5;
    fb->pixels = (uint8_t*)(uintptr_t)(address & 0x3fffffffu);
    fb->width = (int)m[5];
    fb->height = (int)m[6];
    fb->pitch = m[pitch + 3] ? (int)m[pitch + 3] : fb->width * 4;
    fb->size = size;
    mmu_uncache(fb->pixels, size);
    return 0;
}
