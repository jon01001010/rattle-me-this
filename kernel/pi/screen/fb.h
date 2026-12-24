#ifndef SCREEN_FB_H
#define SCREEN_FB_H
#include <stdint.h>
struct fb { uint8_t* pixels; int width, height, pitch; uint32_t size; };
/* Asks the firmware for a screen of this size, 32 bits a pixel, red in the lowest byte. 0, or what went wrong. */
int fb_start(struct fb* fb, int width, int height);
/* One request to the firmware through the mailbox. 0: it took the request. */
int mbox_call(volatile uint32_t* buffer);   /* the buffer has its 64-byte cache lines to itself */
uint32_t arm_full_speed(void);
#endif
