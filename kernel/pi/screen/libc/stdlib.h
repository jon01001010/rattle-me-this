/* What NEos's draw_shapes.c asks of <stdlib.h>. */
#ifndef SCREEN_STDLIB_H
#define SCREEN_STDLIB_H
static inline int abs(int value) { return value < 0 ? -value : value; }
#endif
