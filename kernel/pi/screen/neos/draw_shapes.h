/* draw_shapes.h: what is drawn, as plain C with no kernel in it.
 *
 * Kernelout step 3. Everything above the pixels lives here: the drawing
 * state (colours, stroke, font, origin, clip, the limit, the polygon
 * clip), lines, circles, triangles, rounded rectangles, polygons, text
 * and font faces, the rects list, pictures' clipping. Its only output is
 * a list of records, 8 words each, that the raster runs (host_draw.c in
 * the kernel: the canvas, a span fill, a row copy, what changed):
 *
 *   DS_SPAN  x y n rgba         n pixels from (x, y) in the ink
 *   DS_AREA  x0 y0 x1 y1 rgba   every pixel of [x0,x1) x [y0,y1)
 *   DS_COPY  x y n addr sx left sc
 *            n pixels from (x, y) taken from a picture row at addr in
 *            the caller's memory (4 bytes a pixel, r g b a), from source
 *            column sx, each source pixel `sc` wide, the first one
 *            `left` more; alpha 0 leaves, between blends
 *   DS_PRESENT                  the frame is ready
 *
 * rgba = r | g << 8 | b << 16 | a << 24 (a 255: written, else blended).
 * Coordinates are the screen's, already clipped to the clip rectangle
 * and polygon; the raster still checks them against the canvas.
 *
 * The same text is the C of the old kernel (called straight) and, put
 * through tools/pipeline, the draw module on kernel8-exo.img: so it
 * keeps to what the pipeline takes and holds no pointer to the canvas. */
#ifndef NEOS_DRAW_SHAPES_H
#define NEOS_DRAW_SHAPES_H

#include <stddef.h>
#include <stdint.h>

#define DS_REC     8           /* words a record */
#define DS_SPAN    1
#define DS_AREA    2
#define DS_COPY    3
#define DS_PRESENT 4

/* The calls, in the order of their host_draw_* names (ds_op_name). */
enum {
    DS_CLEAR, DS_FILL, DS_ALPHA, DS_HSL, DS_STROKE_COLOR, DS_STROKE,
    DS_RECT, DS_RECT_STROKE, DS_RRECT, DS_CIRCLE, DS_CIRCLE_STROKE,
    DS_LINE, DS_TRI, DS_PIXEL, DS_TEXT, DS_TEXTNUM, DS_STR, DS_FONT,
    DS_CAMERA, DS_CLIP, DS_LIMIT, DS_POLY, DS_CLIP_POLY, DS_FACE,
    DS_FONT_DEFINE, DS_TEXT_SCALE, DS_PIXELS, DS_RECTS, DS_ORIGIN,
    DS_PRESENT_OP, DS_WIDTH, DS_HEIGHT,
    DS_OPS
};

/* Read caller memory: 0 and *got bytes, or -1. */
typedef int (*ds_mem_fn)(void* user, uint32_t addr, uint8_t* buf, size_t max, size_t* got);
/* Take n records (the list is reused after the call). */
typedef void (*ds_out_fn)(void* user, const int32_t* recs, int n);

#define DS_POLY_MAX 24
#define DS_OUT_MAX  128         /* records kept before they are handed on */

typedef struct ds_state {
    int      width, height;     /* the canvas */
    uint8_t  fill_r, fill_g, fill_b, fill_a;
    uint8_t  stroke_r, stroke_g, stroke_b;
    int      stroke_w;
    int      font_sz;
    int      org_x, org_y;
    int      clip_x0, clip_y0, clip_x1, clip_y1;
    int      lim_x0, lim_y0, lim_x1, lim_y1;
    int      poly_n;
    int      poly_x[DS_POLY_MAX], poly_y[DS_POLY_MAX];
    int      text_scale;
    int      face;
    /* where reads and records go */
    ds_mem_fn mem;  void* mem_user;
    ds_out_fn out;  void* out_user;
    int32_t  rec[DS_OUT_MAX * DS_REC];
    int      n_rec;
} ds_state;

/* A fresh state for a w x h canvas (white fill, black stroke, clip and
 * limit the whole canvas). */
void ds_init(ds_state* s, int w, int h);
/* The canvas changed size (the clip and the limit stay as they were). */
void ds_resize(ds_state* s, int w, int h);
/* Run one call with its arguments; *result for width and height.
 * 0, or -1 when the argument count is wrong. Records are handed on
 * before it returns. */
int ds_call(ds_state* s, int op, const int32_t* a, int n_args, int32_t* result);
/* "host_draw_rect" ... for op; NULL past the end. (Here, not in
 * draw_shapes.c: the exo kernel registers the names without the shapes.) */
static inline const char* ds_op_name(int op) {
    static const char* const names[DS_OPS] = {
        "host_draw_clear", "host_draw_fill", "host_draw_alpha", "host_draw_hsl",
        "host_draw_stroke_color", "host_draw_stroke", "host_draw_rect",
        "host_draw_rect_stroke", "host_draw_rrect", "host_draw_circle",
        "host_draw_circle_stroke", "host_draw_line", "host_draw_tri",
        "host_draw_pixel", "host_draw_text", "host_draw_textnum", "host_draw_str",
        "host_draw_font", "host_draw_camera", "host_draw_clip", "host_draw_limit",
        "host_draw_poly", "host_draw_clip_poly", "host_draw_face",
        "host_draw_font_define", "host_draw_text_scale", "host_draw_pixels",
        "host_draw_rects", "host_draw_origin", "host_draw_present",
        "host_draw_width", "host_draw_height",
    };
    return op >= 0 && op < DS_OPS ? names[op] : 0;
}
/* How many arguments op takes; -1 past the end. */
static inline int ds_op_args(int op) {
    static const unsigned char n[DS_OPS] = {
        3, 3, 1, 3, 3, 1, 4, 4, 5, 3, 3, 4, 6, 2, 4, 3, 3, 1, 2, 4, 4,
        5, 5, 1, 2, 1, 6, 2, 2, 0, 0, 0,
    };
    return op >= 0 && op < DS_OPS ? n[op] : -1;
}

#endif
