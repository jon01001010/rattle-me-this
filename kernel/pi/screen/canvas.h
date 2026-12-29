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
/* What drawing took. DRAW_IN_C: an image for comparing, which draws with NEos's C though it has draw.nb. */
extern struct canvas_did { uint64_t pictures, calls, us, most_us, steps; } canvas_did;
/* Hands n queued calls to the module that draws, and waits. -1: there is none. (services.c) */
int canvas_module(int w, int h, int n);
/* For that module: at most *n queued calls from the i-th on, 8 words each; at most *n bytes of what came with them; its records. */
const void* canvas_ops(int i, int* n);
const uint8_t* canvas_blob(uint32_t addr, size_t* n);
void canvas_records(const int32_t* records, int n);
/* Draws what is queued, and copies what was drawn since the last call to the screen. */
void canvas_show(void);
void canvas_all(void);      /* the next canvas_show shows all of it */
/* How many pixels of the canvas are not the colour of its first pixel. */
uint64_t canvas_varied(void);
uint32_t canvas_sum(void);
/* The canvas itself, 4 bytes a pixel, red first, canvas_width() pixels a row: for putting back what the pointer covered. */
const uint8_t* canvas_pixels(void);
/* Where the window being drawn starts (host_draw_origin), for host_pointer 5 and 6. */
void canvas_origin(int* x, int* y);
int canvas_width(void);
int canvas_height(void);
#endif
