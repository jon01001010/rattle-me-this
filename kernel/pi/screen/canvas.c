/* The canvas: NEos's drawing state and shapes (neos/draw_shapes.c, unchanged) and the raster under them. The raster is the one in
 * NEos's host/host_draw.c: `ink_span`, `copy_row` and `raster_run` are copied from there, with the kernel's bookkeeping taken out.
 * The canvas is 4 bytes a pixel, red first, and what changed is copied to the framebuffer as NEos's kernel_main.c does. Nothing here
 * is proven. */
#include "canvas.h"
#include "base.h"
#include "neos/host_draw_blend.h"

#ifndef CANVAS_W
#define CANVAS_W 1280
#define CANVAS_H 800
#endif

static uint8_t pixels[CANVAS_W * CANVAS_H * 4] __attribute__((aligned(16)));
static ds_state shapes;
static struct fb* screen;
static canvas_read read_memory;
static int W, H;
static int dirty_x0, dirty_y0, dirty_x1, dirty_y1;

typedef uint32_t hd_px __attribute__((may_alias, aligned(1)));

static inline void mark_dirty(int x0, int y0, int x1, int y1) {
    if (x1 <= x0 || y1 <= y0) return;
    if (dirty_x1 <= dirty_x0) { dirty_x0 = x0; dirty_y0 = y0; dirty_x1 = x1; dirty_y1 = y1; return; }
    if (x0 < dirty_x0) dirty_x0 = x0;
    if (y0 < dirty_y0) dirty_y0 = y0;
    if (x1 > dirty_x1) dirty_x1 = x1;
    if (y1 > dirty_y1) dirty_y1 = y1;
}

/* n pixels from p on in ink rgba (r | g << 8 | b << 16 | a << 24) */
static inline void ink_span(hd_px* p, int n, uint32_t ink) {
    uint32_t a = ink >> 24;
    int i = 0;
    if (a == 255) {
        for (; i < n; i++) p[i] = ink;
    } else {
        uint32_t rb = (ink & 0x00ff00ffu) * a, g = ((ink >> 8) & 0xffu) * a, ia = 255 - a;
        for (; i < n; i++) p[i] = hd_blend(p[i], rb, g, ia);
    }
}

/* One picture row: n pixels from (x, y), the source row at addr in the caller's memory, from column sx, `left` screen pixels of
 * it, then a new column every sc. */
#define HD_COPY_MAX 1024
static void copy_row(int x, int y, int n, uint32_t addr, int sx, int left, int sc) {
    if (!read_memory || sc < 1 || sc > 64 || left < 1 || left > sc || sx < 0) return;
    int cols = n <= left ? 1 : 1 + (n - left + sc - 1) / sc;
    if (cols > HD_COPY_MAX) return;
    static uint8_t row[HD_COPY_MAX * 4];
    size_t got = 0;
    if (read_memory(NULL, addr + (uint32_t)sx * 4u, row, (size_t)cols * 4, &got) != 0 || got != (size_t)cols * 4) return;
    const uint8_t* q = row;
    int x1 = x + n;
    if (x1 > x) mark_dirty(x < 0 ? 0 : x, y, x1 > W ? W : x1, y + 1);
    for (int xx = x; xx < x1; xx++) {
        const uint8_t* c = q;
        if (--left == 0) { q += 4; left = sc; }
        if (xx < 0 || xx >= W) continue;
        uint32_t a = c[3];
        if (a == 0) continue;
        hd_px* p = (hd_px*)pixels + ((size_t)y * (size_t)W + (size_t)xx);
        if (a == 255) *p = (uint32_t)c[0] | (uint32_t)c[1] << 8 | (uint32_t)c[2] << 16 | 0xff000000u;
        else *p = hd_blend(*p, ((uint32_t)c[0] | (uint32_t)c[2] << 16) * a, (uint32_t)c[1] * a, 255 - a);
    }
}

/* Runs records (draw_shapes.h) on the canvas. Every coordinate is checked here. */
static void raster_run(void* user, const int32_t* r, int n) {
    (void)user;
    for (int i = 0; i < n; i++, r += DS_REC) {
        switch (r[0]) {
        case DS_SPAN: {
            int x = r[1], y = r[2], k = r[3];
            if (y < 0 || y >= H || k <= 0) break;
            int64_t x1 = (int64_t)x + k;
            if (x < 0) x = 0;
            if (x1 > W) x1 = W;
            if (x >= x1) break;
            mark_dirty(x, y, (int)x1, y + 1);
            ink_span((hd_px*)pixels + ((size_t)y * (size_t)W + (size_t)x), (int)(x1 - x), (uint32_t)r[4]);
            break;
        }
        case DS_AREA: {
            int x0 = r[1] < 0 ? 0 : r[1], y0 = r[2] < 0 ? 0 : r[2];
            int x1 = r[3] > W ? W : r[3], y1 = r[4] > H ? H : r[4];
            if (x0 >= x1 || y0 >= y1) break;
            mark_dirty(x0, y0, x1, y1);
            hd_px* row = (hd_px*)pixels + ((size_t)y0 * (size_t)W + (size_t)x0);
            for (int y = y0; y < y1; y++, row += W) ink_span(row, x1 - x0, (uint32_t)r[5]);
            break;
        }
        case DS_COPY:
            if (r[2] >= 0 && r[2] < H && r[3] > 0 && r[3] <= 1 << 16) copy_row(r[1], r[2], r[3], (uint32_t)r[4], r[5], r[6], r[7]);
            break;
        case DS_PRESENT:
            canvas_show();
            break;
        }
    }
}

void canvas_start(struct fb* fb, canvas_read read) {
    screen = fb;
    read_memory = read;
    W = fb->width > CANVAS_W ? CANVAS_W : fb->width;
    H = fb->height > CANVAS_H ? CANVAS_H : fb->height;
    ds_init(&shapes, W, H);
    shapes.mem = read;
    shapes.out = raster_run;
    /* NEos's canvas starts as zeros, which is black with no alpha. The screen shows it as black. */
    dirty_x0 = dirty_y0 = 0; dirty_x1 = W; dirty_y1 = H;
    canvas_show();
}

int canvas_call(int op, const int32_t* args, int n, int32_t* result) {
    return ds_call(&shapes, op, args, n, result);
}

void canvas_show(void) {
    if (dirty_x1 <= dirty_x0) return;
    for (int y = dirty_y0; y < dirty_y1; y++) {
        const uint8_t* from = pixels + ((size_t)y * (size_t)W + (size_t)dirty_x0) * 4;
        uint8_t* to = screen->pixels + (size_t)y * (size_t)screen->pitch + (size_t)dirty_x0 * 4;
        memcpy(to, from, (size_t)(dirty_x1 - dirty_x0) * 4);
    }
    dirty_x0 = dirty_x1 = dirty_y0 = dirty_y1 = 0;
}

void canvas_all(void) { dirty_x0 = dirty_y0 = 0; dirty_x1 = W; dirty_y1 = H; }

uint64_t canvas_varied(void) {
    const hd_px* p = (const hd_px*)pixels;
    uint64_t count = 0;
    for (size_t i = 0; i < (size_t)W * (size_t)H; i++) if ((p[i] & 0xffffffu) != (p[0] & 0xffffffu)) count++;
    return count;
}

/* FNV-1a over red, green and blue of each pixel, row by row. shot.py works out the same from the picture. */
uint32_t canvas_sum(void) {
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < (size_t)W * (size_t)H; i++)
        for (int c = 0; c < 3; c++) sum = (sum ^ pixels[i * 4 + (size_t)c]) * 16777619u;
    return sum;
}

const uint8_t* canvas_pixels(void) { return pixels; }
void canvas_origin(int* x, int* y) { *x = shapes.org_x; *y = shapes.org_y; }
int canvas_width(void) { return W; }
int canvas_height(void) { return H; }
