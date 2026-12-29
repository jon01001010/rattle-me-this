/* The canvas: what the kernel does of drawing, as NEos's exo kernel does it (host/host_draw.c, NEOS_DRAW_MODULE). The modules' drawing
 * calls are queued as they come, a string, a picture, a list or a letter's shape copied with them. Before a picture is shown, the module
 * that offers `draw_run` (draw.nb) is called once: it reads the queue (host_drawq_ops, host_drawq_blob), puts the look's colours and
 * the smooth letters on, and hands back records (host_draw_records), which are filled in here. `ink_span`, `copy_row` and `raster_run`
 * are copied from NEos's file. An image that has no draw.nb draws the queue with NEos's shapes in C (neos/draw_shapes.c), in the
 * modules' own colours, as NEos's kernel8.img does; NEos's exo kernel draws nothing then.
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
#define OPS 16384
#define OP_CALL 128
static struct op { int32_t op, n, a[6]; } ops[OPS];
static uint8_t blob[16u << 20] __attribute__((aligned(16)));    /* the largest picture that a call may hand over */
static int ops_n, is_busy, org_x, org_y;
static size_t blob_n;
struct canvas_did canvas_did;
extern uint64_t steps_taken;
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

static int blob_read(void* user, uint32_t addr, uint8_t* buf, size_t max, size_t* got) {
    (void)user;
    if (addr >= blob_n) { if (got) *got = 0; return -1; }
    size_t n = blob_n - addr < max ? blob_n - addr : max;
    memcpy(buf, blob + addr, n);
    if (got) *got = n;
    return 0;
}

/* One picture row: n pixels from (x, y), the source row at addr in the queue's blob, from column sx, `left` screen pixels of
 * it, then a new column every sc. */
#define HD_COPY_MAX 1024
static void copy_row(int x, int y, int n, uint32_t addr, int sx, int left, int sc) {
    if (sc < 1 || sc > 64 || left < 1 || left > sc || sx < 0) return;
    int cols = n <= left ? 1 : 1 + (n - left + sc - 1) / sc;
    if (cols > HD_COPY_MAX) return;
    static uint8_t row[HD_COPY_MAX * 4];
    size_t got = 0;
    if (blob_read(NULL, addr + (uint32_t)sx * 4u, row, (size_t)cols * 4, &got) != 0 || got != (size_t)cols * 4) return;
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

static void to_screen(void);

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
            to_screen();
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
    shapes.mem = blob_read;
    shapes.out = raster_run;
    /* NEos's canvas starts as zeros, which is black with no alpha. The screen shows it as black. */
    dirty_x0 = dirty_y0 = 0; dirty_x1 = W; dirty_y1 = H;
    canvas_show();
}

/* The queue, drawn. */
static void flush(void) {
    if (is_busy || !ops_n) return;
    is_busy = 1;
    uint64_t start = microseconds(), steps = steps_taken;
#ifdef DRAW_IN_C
    int is_drawn = -1;
#else
    int is_drawn = canvas_module(W, H, ops_n);
#endif
    if (is_drawn < 0)
        for (int i = 0; i < ops_n; i++) { int32_t none; ds_call(&shapes, ops[i].op, ops[i].a, ops[i].n, &none); }
    uint64_t took = microseconds() - start;
    canvas_did.pictures++; canvas_did.calls += (uint64_t)ops_n; canvas_did.us += took; canvas_did.steps += steps_taken - steps;
    if (took > canvas_did.most_us) canvas_did.most_us = took;
    ops_n = 0; blob_n = 0;
    is_busy = 0;
}

int canvas_call(int op, const int32_t* args, int n, int32_t* result) {
    if (n != ds_op_args(op)) return -1;
    if (op == DS_WIDTH || op == DS_HEIGHT) { *result = op == DS_WIDTH ? W : H; return 0; }
    if (op == DS_ORIGIN) { org_x = args[0]; org_y = args[1]; }
    int arg = -1;
    size_t len = 0;
    if (op == DS_STR) { arg = 2; len = 255; }
    else if (op == DS_FONT_DEFINE) { arg = 1; len = 95 * 16; }
    else if (op == DS_RECTS) {
        if (args[1] <= 0 || args[1] > 4096) return 0;
        arg = 0; len = (size_t)args[1] * 20;
    } else if (op == DS_PIXELS) {
        if (args[1] <= 0 || args[2] <= 0 || args[1] > 1024 || args[2] > 4096) return 0;
        arg = 0; len = (size_t)args[1] * (size_t)args[2] * 4;
    }
    if (ops_n == OPS || len > sizeof blob - blob_n) flush();
    if (ops_n == OPS || len > sizeof blob - blob_n) return 0;      /* only what draw.nb itself draws while it draws */
    struct op* o = &ops[ops_n];
    o->op = op; o->n = n;
    for (int i = 0; i < 6; i++) o->a[i] = i < n ? args[i] : 0;
    if (arg >= 0) {
        size_t got = 0;
        if (read_memory(NULL, (uint32_t)args[arg], blob + blob_n, len, &got) != 0 || !got) return 0;
        o->a[arg] = (int32_t)blob_n;
        blob_n += (got + 3) & ~(size_t)3;
        if (blob_n > sizeof blob) blob_n = sizeof blob;
    }
    ops_n++;
    return 0;
}

const void* canvas_ops(int i, int* n) {
    if (i < 0 || i >= ops_n) { *n = 0; return ops; }
    if (*n > ops_n - i) *n = ops_n - i;
    if (*n > OP_CALL) *n = OP_CALL;
    return &ops[i];
}

const uint8_t* canvas_blob(uint32_t addr, size_t* n) {
    if (addr >= blob_n) { *n = 0; return blob; }
    if (*n > blob_n - addr) *n = blob_n - addr;
    return blob + addr;
}

void canvas_records(const int32_t* records, int n) { raster_run(NULL, records, n); }

void canvas_show(void) { flush(); to_screen(); }

static void to_screen(void) {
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
void canvas_origin(int* x, int* y) { *x = org_x; *y = org_y; }
int canvas_width(void) { return W; }
int canvas_height(void) { return H; }
