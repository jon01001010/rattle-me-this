/* The canvas that modules draw on, and its way to the screen. */
#ifndef SCREEN_CANVAS_H
#define SCREEN_CANVAS_H
#include <stddef.h>
#include <stdint.h>
#include "fb.h"
#include "neos/draw_shapes.h"

/* Reads a module's memory for the drawing calls that take an address. */
typedef int (*canvas_read)(void* user, uint32_t addr, uint8_t* buf, size_t max, size_t* got);

void canvas_start(struct fb* fb, canvas_read read);
/* One host_draw_* call, by its place in draw_shapes.h's list. 0, or -1 if the count of numbers is wrong. */
int canvas_call(int op, const int32_t* args, int n, int32_t* result);
/* Copies what was drawn since the last call to the screen. */
void canvas_show(void);
/* How many pixels of the canvas are not the colour of its first pixel. */
uint64_t canvas_varied(void);
uint32_t canvas_sum(void);
int canvas_width(void);
int canvas_height(void);
#endif
