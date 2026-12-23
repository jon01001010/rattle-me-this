/* draw_shapes.c: what is drawn, as records for the raster (draw_shapes.h).
 *
 * Moved out of host_draw.c (kernelout step 3) with the same arithmetic:
 * where host_draw.c wrote a pixel, this writes a record, in the same
 * order, so the canvas comes out the same pixel for pixel (test_draw).
 * Single pixels next to each other on a row, in the same ink, become
 * one span: the same writes, fewer records. */
#include "draw_shapes.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "font_8x16.h"

#define DS_FACES 16
static uint8_t g_faces[DS_FACES][FONT_COUNT][FONT_CELL_H];
static uint8_t g_face_ok[DS_FACES];

/* ─── records ───────────────────────────────────────────────────────── */

static void flush(ds_state* s) {
    if (s->n_rec && s->out) s->out(s->out_user, s->rec, s->n_rec);
    s->n_rec = 0;
}

static int32_t* rec_new(ds_state* s, int type) {
    if (s->n_rec == DS_OUT_MAX) flush(s);
    int32_t* r = s->rec + s->n_rec * DS_REC;
    s->n_rec++;
    r[0] = type;                     /* the raster reads only a type's own words */
    return r;
}

static int32_t ink_of(uint8_t r, uint8_t g, uint8_t b, int a) {
    return (int32_t)((uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16 | (uint32_t)a << 24);
}
static int32_t fill_ink(const ds_state* s) {
    return ink_of(s->fill_r, s->fill_g, s->fill_b, s->fill_a);
}

static void emit_span(ds_state* s, int x, int y, int n, int32_t ink) {
    if (n <= 0) return;
    if (s->n_rec) {
        int32_t* l = s->rec + (s->n_rec - 1) * DS_REC;
        if (l[0] == DS_SPAN && l[2] == y && l[1] + l[3] == x && l[4] == ink) {
            l[3] += n;
            return;
        }
    }
    int32_t* r = rec_new(s, DS_SPAN);
    r[1] = x; r[2] = y; r[3] = n; r[4] = ink;
}

static void emit_area(ds_state* s, int x0, int y0, int x1, int y1, int32_t ink) {
    if (x1 <= x0 || y1 <= y0) return;
    if (y1 - y0 == 1) { emit_span(s, x0, y0, x1 - x0, ink); return; }
    int32_t* r = rec_new(s, DS_AREA);
    r[1] = x0; r[2] = y0; r[3] = x1; r[4] = y1; r[5] = ink;
}

static void emit_copy(ds_state* s, int x, int y, int n, uint32_t addr, int sx, int left, int sc) {
    if (n <= 0) return;
    int32_t* r = rec_new(s, DS_COPY);
    r[1] = x; r[2] = y; r[3] = n; r[4] = (int32_t)addr; r[5] = sx; r[6] = left; r[7] = sc;
}

/* ─── the polygon clip ──────────────────────────────────────────────── */

static int poly_has(const int* px, const int* py, int n, int x, int y) {
    int sign = 0;
    for (int i = 0; i < n; i++) {
        int j = i + 1 == n ? 0 : i + 1;
        int64_t c = (int64_t)(px[j] - px[i]) * (y - py[i]) - (int64_t)(py[j] - py[i]) * (x - px[i]);
        if (c == 0) continue;
        int sg = c > 0 ? 1 : -1;
        if (sign == 0) sign = sg;
        else if (sg != sign) return 0;
    }
    return 1;
}

static int64_t div_floor(int64_t a, int64_t b) {
    int64_t q = a / b;
    if (a % b != 0 && ((a < 0) != (b < 0))) q--;
    return q;
}
static int64_t div_ceil(int64_t a, int64_t b) { return -div_floor(-a, b); }
/* the same in 32 bits, b > 0 (no 64-bit division where the numbers are small) */
static int idiv_floor(int a, int b) { int q = a / b; if ((a % b) && (a < 0)) q--; return q; }
static int idiv_ceil(int a, int b) { return -idiv_floor(-a, b); }

/* The part of screen row y inside the polygon clip, as poly_has decides
 * it: two intervals [lo[t], hi[t]] (empty when hi < lo). */
static void poly_row_of(const int* px, const int* py, int n, int y, int64_t lo[2], int64_t hi[2]) {
    const int64_t INF = (int64_t)1 << 40;
    lo[0] = lo[1] = -INF;
    hi[0] = hi[1] = INF;
    /* small numbers (every corner and the row within 8192): the same
     * answers in 32 bits, no 64-bit division (in a module each one is a
     * call to i64.nb) */
    int small = y >= -8192 && y <= 8192;
    for (int i = 0; small && i < n; i++)
        if (px[i] < -8192 || px[i] > 8192 || py[i] < -8192 || py[i] > 8192) small = 0;
    if (small) {
        int l0 = -(1 << 30), l1 = -(1 << 30), h0 = 1 << 30, h1 = 1 << 30, e0 = 0, e1 = 0;
        for (int i = 0; i < n; i++) {
            int j = i + 1 == n ? 0 : i + 1;
            int dx = px[j] - px[i], B = py[j] - py[i];
            int A = dx * (y - py[i]) + B * px[i];
            if (B == 0) {
                if (A < 0) e0 = 1;
                if (A > 0) e1 = 1;
            } else if (B > 0) {
                int f = idiv_floor(A, B), c = idiv_ceil(A, B);
                if (f < h0) h0 = f;
                if (c > l1) l1 = c;
            } else {
                int f = idiv_floor(-A, -B), c = idiv_ceil(-A, -B);
                if (c > l0) l0 = c;
                if (f < h1) h1 = f;
            }
        }
        if (l0 > -(1 << 30)) lo[0] = l0;
        if (l1 > -(1 << 30)) lo[1] = l1;
        if (h0 < 1 << 30) hi[0] = h0;
        if (h1 < 1 << 30) hi[1] = h1;
        if (e0) hi[0] = -INF - 1;
        if (e1) hi[1] = -INF - 1;
        return;
    }
    for (int i = 0; i < n; i++) {
        int j = i + 1 == n ? 0 : i + 1;
        int64_t dx = px[j] - px[i], B = py[j] - py[i];
        int64_t A = dx * (y - py[i]) + B * px[i];
        if (B == 0) {
            if (A < 0) hi[0] = -INF - 1;
            if (A > 0) hi[1] = -INF - 1;
        } else if (B > 0) {
            int64_t f = div_floor(A, B), c = div_ceil(A, B);
            if (f < hi[0]) hi[0] = f;
            if (c > lo[1]) lo[1] = c;
        } else {
            int64_t f = div_floor(A, B), c = div_ceil(A, B);
            if (c > lo[0]) lo[0] = c;
            if (f < hi[1]) hi[1] = f;
        }
    }
}
static void poly_row(const ds_state* s, int y, int64_t lo[2], int64_t hi[2]) {
    poly_row_of(s->poly_x, s->poly_y, s->poly_n, y, lo, hi);
}

/* row y's part of the polygon inside [x0, x1 - 1], as at most two runs
 * (each pixel once); returns how many */
static int runs_of(const int* px, const int* py, int n, int y, int x0, int x1, int64_t a[2], int64_t b[2]) {
    int64_t lo[2], hi[2];
    poly_row_of(px, py, n, y, lo, hi);
    for (int t = 0; t < 2; t++) {
        if (lo[t] < x0) lo[t] = x0;
        if (hi[t] > x1 - 1) hi[t] = x1 - 1;
    }
    int e0 = hi[0] < lo[0], e1 = hi[1] < lo[1];
    if (!e0 && !e1 && lo[1] <= hi[0] + 1 && lo[0] <= hi[1] + 1) {
        if (lo[1] < lo[0]) lo[0] = lo[1];
        if (hi[1] > hi[0]) hi[0] = hi[1];
        e1 = 1;
    }
    int k = 0;
    if (!e0) { a[k] = lo[0]; b[k] = hi[0]; k++; }
    if (!e1) { a[k] = lo[1]; b[k] = hi[1]; k++; }
    return k;
}

static int poly_runs(const ds_state* s, int y, int x0, int x1, int64_t a[2], int64_t b[2]) {
    return runs_of(s->poly_x, s->poly_y, s->poly_n, y, x0, x1, a, b);
}

static int poly_has_rect(const ds_state* s, int x0, int y0, int x1, int y1) {
    int xs[2] = { x0, x1 - 1 }, ys[2] = { y0, y1 - 1 };
    int both = 3;
    for (int k = 0; k < 4 && both; k++) {
        int x = xs[k & 1], y = ys[k >> 1];
        int m = 3;
        for (int i = 0; i < s->poly_n; i++) {
            int j = i + 1 == s->poly_n ? 0 : i + 1;
            int64_t c = (int64_t)(s->poly_x[j] - s->poly_x[i]) * (y - s->poly_y[i]) -
                     (int64_t)(s->poly_y[j] - s->poly_y[i]) * (x - s->poly_x[i]);
            if (c < 0) m &= ~1;
            if (c > 0) m &= ~2;
        }
        both &= m;
    }
    return both != 0;
}

/* ─── pixels and areas ──────────────────────────────────────────────── */

static void put_pixel(ds_state* s, int x, int y) {
    x += s->org_x; y += s->org_y;
    if (x < s->clip_x0 || y < s->clip_y0 || x >= s->clip_x1 || y >= s->clip_y1) return;
    if (s->poly_n && !poly_has(s->poly_x, s->poly_y, s->poly_n, x, y)) return;
    emit_span(s, x, y, 1, fill_ink(s));
}

/* [x0,x1) x [y0,y1), already clipped, inside the polygon clip if any */
static void fill_area(ds_state* s, int x0, int y0, int x1, int y1, int32_t ink) {
    if (!s->poly_n || poly_has_rect(s, x0, y0, x1, y1)) {
        emit_area(s, x0, y0, x1, y1, ink);
        return;
    }
    for (int y = y0; y < y1; y++) {
        int64_t a[2], b[2];
        int k = poly_runs(s, y, x0, x1, a, b);
        for (int t = 0; t < k; t++) emit_span(s, (int)a[t], y, (int)(b[t] - a[t] + 1), ink);
    }
}

static void fill_rect(ds_state* s, int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    int x0 = x + s->org_x, y0 = y + s->org_y;
    int x1 = x0 + w, y1 = y0 + h;
    if (x0 < s->clip_x0) x0 = s->clip_x0;
    if (y0 < s->clip_y0) y0 = s->clip_y0;
    if (x1 > s->clip_x1) x1 = s->clip_x1;
    if (y1 > s->clip_y1) y1 = s->clip_y1;
    if (x0 >= x1 || y0 >= y1) return;
    fill_area(s, x0, y0, x1, y1, fill_ink(s));
}

/* lround, written out (the pipeline's maths library has no lround):
 * the whole part, then one more away from zero at a half or more; the
 * difference is exact for every value an int can hold */
static int round_away(double x) {
    double t = trunc(x);
    if (x - t >= 0.5) t += 1.0;
    else if (t - x >= 0.5) t -= 1.0;
    return (int)t;
}

/* ─── bounded work (see host_draw.c's history: any numbers may come) ── */
#define HD_STROKE_MAX 64
#define HD_COORD_MAX  (1 << 20)
#define HD_LINE_SLACK 4096

static void vis_box(const ds_state* s, int64_t* x0, int64_t* y0, int64_t* x1, int64_t* y1) {
    *x0 = (int64_t)s->clip_x0 - s->org_x;  *x1 = (int64_t)s->clip_x1 - 1 - s->org_x;
    *y0 = (int64_t)s->clip_y0 - s->org_y;  *y1 = (int64_t)s->clip_y1 - 1 - s->org_y;
}

static int clip_seg(double* x0, double* y0, double* x1, double* y1,
                    double bx0, double by0, double bx1, double by1) {
    double dx = *x1 - *x0, dy = *y1 - *y0, t0 = 0.0, t1 = 1.0;
    double p[4] = { -dx, dx, -dy, dy };
    double q[4] = { *x0 - bx0, bx1 - *x0, *y0 - by0, by1 - *y0 };
    for (int i = 0; i < 4; i++) {
        if (p[i] == 0.0) { if (q[i] < 0.0) return 0; continue; }
        double t = q[i] / p[i];
        if (p[i] < 0.0) { if (t > t1) return 0; if (t > t0) t0 = t; }
        else            { if (t < t0) return 0; if (t < t1) t1 = t; }
    }
    double nx0 = *x0 + t0 * dx, ny0 = *y0 + t0 * dy;
    double nx1 = *x0 + t1 * dx, ny1 = *y0 + t1 * dy;
    *x0 = nx0; *y0 = ny0; *x1 = nx1; *y1 = ny1;
    return 1;
}

/* a straight run of a line, n pixels from (x, y) along a row (kind 1,
 * step sx) or down a column (kind 2, step sy), as one rectangle */
static void line_run(ds_state* s, int x, int y, int n, int kind, int sx, int sy) {
    if (kind == 1) fill_rect(s, sx > 0 ? x : x - (n - 1), y, n, 1);
    else if (kind == 2) fill_rect(s, x, sy > 0 ? y : y - (n - 1), 1, n);
    else fill_rect(s, x, y, 1, 1);
}

static void stroke_line(ds_state* s, int x0, int y0, int x1, int y1) {
    {
        int64_t vx0, vy0, vx1, vy1;
        vis_box(s, &vx0, &vy0, &vx1, &vy1);
        int64_t bx0 = vx0 - HD_LINE_SLACK, by0 = vy0 - HD_LINE_SLACK;
        int64_t bx1 = vx1 + HD_LINE_SLACK, by1 = vy1 + HD_LINE_SLACK;
        if (x0 < bx0 || x0 > bx1 || y0 < by0 || y0 > by1 ||
            x1 < bx0 || x1 > bx1 || y1 < by0 || y1 > by1) {
            double a = x0, b = y0, c = x1, d = y1;
            if (!clip_seg(&a, &b, &c, &d, (double)bx0, (double)by0,
                          (double)bx1, (double)by1)) return;
            x0 = round_away(a); y0 = round_away(b); x1 = round_away(c); y1 = round_away(d);
        }
    }
    int dx = abs(x1 - x0), dy = -abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    uint8_t fr = s->fill_r, fg = s->fill_g, fb = s->fill_b;
    s->fill_r = s->stroke_r; s->fill_g = s->stroke_g; s->fill_b = s->stroke_b;
    int sw = s->stroke_w < 1 ? 1 : s->stroke_w;
    if (sw == 1 && !s->poly_n) {
        /* one pixel wide, no polygon clip: the same pixels, but each
         * straight run (along a row or down a column) goes out whole */
        int rx = x0, ry = y0, n = 1, kind = 0;   /* 0 one pixel, 1 along a row, 2 down a column */
        while (!(x0 == x1 && y0 == y1)) {
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
            if (kind != 2 && y0 == ry && x0 == rx + n * sx) { kind = 1; n++; continue; }
            if (kind != 1 && x0 == rx && y0 == ry + n * sy) { kind = 2; n++; continue; }
            line_run(s, rx, ry, n, kind, sx, sy);
            rx = x0; ry = y0; n = 1; kind = 0;
        }
        line_run(s, rx, ry, n, kind, sx, sy);
        s->fill_r = fr; s->fill_g = fg; s->fill_b = fb;
        return;
    }
    while (1) {
        int half = sw / 2;
        for (int oy = -half; oy <= half; oy++)
            for (int ox = -half; ox <= half; ox++)
                put_pixel(s, x0 + ox, y0 + oy);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
    s->fill_r = fr; s->fill_g = fg; s->fill_b = fb;
}

static void stroke_rect(ds_state* s, int x, int y, int w, int h) {
    if (w <= 0 || h <= 0) return;
    stroke_line(s, x,         y,         x + w - 1, y);
    stroke_line(s, x,         y + h - 1, x + w - 1, y + h - 1);
    stroke_line(s, x,         y,         x,         y + h - 1);
    stroke_line(s, x + w - 1, y,         x + w - 1, y + h - 1);
}

static void fill_circle(ds_state* s, int cx, int cy, int r) {
    if (r <= 0) return;
    if (r > HD_COORD_MAX) r = HD_COORD_MAX;
    int64_t vx0, vy0, vx1, vy1;
    vis_box(s, &vx0, &vy0, &vx1, &vy1);
    if (r <= 64 && cx > -(1 << 20) && cx < (1 << 20) && cy > -(1 << 20) && cy < (1 << 20)) {
        /* a small circle near the screen: the same rows in 32 bits (in
         * the draw module every 64-bit step costs more) */
        int lim = 1 << 22;
        int x0 = vx0 < -lim ? -lim : vx0 > lim ? lim : (int)vx0, x1 = vx1 < -lim ? -lim : vx1 > lim ? lim : (int)vx1;
        int y0 = vy0 < -lim ? -lim : vy0 > lim ? lim : (int)vy0, y1 = vy1 < -lim ? -lim : vy1 > lim ? lim : (int)vy1;
        int q2 = r * r, ya = -r, yb = r, n = r;
        if (ya < y0 - cy) ya = y0 - cy;
        if (yb > y1 - cy) yb = y1 - cy;
        for (int dy = ya; dy <= yb; dy++) {
            int d2 = dy * dy;
            while (n < r && (n + 1) * (n + 1) + d2 <= q2) n++;
            while (n > 0 && n * n + d2 > q2) n--;
            int xa = cx - n, xb = cx + n;
            if (xa < x0) xa = x0;
            if (xb > x1) xb = x1;
            if (xa > xb) continue;
            if (!s->poly_n) fill_rect(s, xa, cy + dy, xb - xa + 1, 1);
            else for (int x = xa; x <= xb; x++) put_pixel(s, x, cy + dy);
        }
        return;
    }
    int64_t r2 = (int64_t)r * r;
    int64_t dya = -(int64_t)r, dyb = r;
    if (dya < vy0 - cy) dya = vy0 - cy;
    if (dyb > vy1 - cy) dyb = vy1 - cy;
    int64_t m = -1;
    for (int64_t dy = dya; dy <= dyb; dy++) {
        int64_t dy2 = dy * dy;
        /* stepped from the row before where the edge is steep (a few
         * pixels a row); the square root where it is flat or at the first
         * row of a big circle (the two loops below make it exact either way) */
        if (r > 64 && (m < 0 || (dy < 0 ? -dy : dy) > 4 * m)) m = (int64_t)sqrt((double)(r2 - dy2));
        else if (m < 0) m = r;     /* a small circle: no square root at all */
        while (m < r && (m + 1) * (m + 1) + dy2 <= r2) m++;
        while (m > 0 && m * m + dy2 > r2) m--;
        int64_t xa = (int64_t)cx - m, xb = (int64_t)cx + m;
        if (xa < vx0) xa = vx0;
        if (xb > vx1) xb = vx1;
        if (xa > xb) continue;
        if (!s->poly_n) {
            fill_rect(s, (int)xa, (int)(cy + dy), (int)(xb - xa + 1), 1);
        } else {
            for (int64_t x = xa; x <= xb; x++) put_pixel(s, (int)x, (int)(cy + dy));
        }
    }
}

static void stroke_circle(ds_state* s, int cx, int cy, int r) {
    if (r <= 0 || r > HD_COORD_MAX) return;
    {
        int64_t vx0, vy0, vx1, vy1;
        vis_box(s, &vx0, &vy0, &vx1, &vy1);
        if ((int64_t)cx + r < vx0 || (int64_t)cx - r > vx1 ||
            (int64_t)cy + r < vy0 || (int64_t)cy - r > vy1) return;
    }
    uint8_t fr = s->fill_r, fg = s->fill_g, fb = s->fill_b;
    s->fill_r = s->stroke_r; s->fill_g = s->stroke_g; s->fill_b = s->stroke_b;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        put_pixel(s, cx + x, cy + y); put_pixel(s, cx - x, cy + y);
        put_pixel(s, cx + x, cy - y); put_pixel(s, cx - x, cy - y);
        put_pixel(s, cx + y, cy + x); put_pixel(s, cx - y, cy + x);
        put_pixel(s, cx + y, cy - x); put_pixel(s, cx - y, cy - x);
        y++;
        if (err < 0) err += 2*y + 1;
        else { x--; err += 2*(y - x) + 1; }
    }
    s->fill_r = fr; s->fill_g = fg; s->fill_b = fb;
}

static void fill_tri(ds_state* s, int x1, int y1, int x2, int y2, int x3, int y3) {
    int xmin = x1; if (x2 < xmin) xmin = x2; if (x3 < xmin) xmin = x3;
    int ymin = y1; if (y2 < ymin) ymin = y2; if (y3 < ymin) ymin = y3;
    int xmax = x1; if (x2 > xmax) xmax = x2; if (x3 > xmax) xmax = x3;
    int ymax = y1; if (y2 > ymax) ymax = y2; if (y3 > ymax) ymax = y3;
    if (xmin < 0) xmin = 0;
    if (ymin < 0) ymin = 0;
    if (xmax >= s->width)  xmax = s->width  - 1;
    if (ymax >= s->height) ymax = s->height - 1;
    #define EDGE(ax, ay, bx, by, px, py) \
        (((bx) - (ax)) * ((py) - (ay)) - ((by) - (ay)) * ((px) - (ax)))
    int small = !s->poly_n;
    int vx[3] = { x1, x2, x3 }, vy[3] = { y1, y2, y3 };
    for (int i = 0; i < 3; i++)
        if (vx[i] < -8192 || vx[i] > 8192 || vy[i] < -8192 || vy[i] > 8192) small = 0;
    /* the usual case: the triangle has an area, so its inside is where
     * all three edges have the area's sign (the other sign is empty);
     * each edge is A*x + B, B moving by a step a row: one division an
     * edge a row, one run */
    int D = EDGE(x1, y1, x2, y2, x3, y3);
    if (small && D != 0) {
        int A[3], B[3], dB[3];
        for (int e = 0; e < 3; e++) {
            int ax = vx[(e + 1) % 3], ay = vy[(e + 1) % 3], bx = vx[(e + 2) % 3], by = vy[(e + 2) % 3];
            A[e] = -(by - ay); B[e] = (bx - ax) * (ymin - ay) + (by - ay) * ax; dB[e] = bx - ax;
            if (D < 0) { A[e] = -A[e]; B[e] = -B[e]; dB[e] = -dB[e]; }
        }
        for (int y = ymin; y <= ymax; y++) {
            int lo = xmin, hi = xmax;
            for (int e = 0; e < 3; e++) {
                if (A[e] > 0) { int t = idiv_ceil(-B[e], A[e]); if (t > lo) lo = t; }
                else if (A[e] < 0) { int t = idiv_floor(B[e], -A[e]); if (t < hi) hi = t; }
                else if (B[e] < 0) hi = lo - 1;
                B[e] += dB[e];
            }
            if (lo <= hi) fill_rect(s, lo, y, hi - lo + 1, 1);
        }
        return;
    }
    for (int y = ymin; small && y <= ymax; y++) {
        /* each edge is a*x + b at this row: the pixels where all three are
         * >= 0 (or all <= 0) are one run, found by division, not by trying
         * every pixel (numbers this small cannot overflow) */
        int lo[2] = { xmin, xmin }, hi[2] = { xmax, xmax };
        for (int e = 0; e < 3; e++) {
            int ax = vx[(e + 1) % 3], ay = vy[(e + 1) % 3], bx = vx[(e + 2) % 3], by = vy[(e + 2) % 3];
            int a = -(by - ay), b = (bx - ax) * (y - ay) + (by - ay) * ax;
            for (int sg = 0; sg < 2; sg++) {
                int A = sg ? -a : a, B = sg ? -b : b;     /* A*x + B >= 0 */
                if (A > 0) { int t = idiv_ceil(-B, A); if (t > lo[sg]) lo[sg] = t; }
                else if (A < 0) { int t = idiv_floor(B, -A); if (t < hi[sg]) hi[sg] = t; }
                else if (B < 0) { lo[sg] = 1; hi[sg] = 0; }
            }
        }
        int k0 = lo[0] <= hi[0], k1 = lo[1] <= hi[1];
        if (k0 && k1 && (lo[1] > hi[0] + 1 || lo[0] > hi[1] + 1)) {   /* two runs apart: pixel by pixel */
            for (int x = xmin; x <= xmax; x++) {
                int w0 = EDGE(x2, y2, x3, y3, x, y), w1 = EDGE(x3, y3, x1, y1, x, y), w2 = EDGE(x1, y1, x2, y2, x, y);
                if ((w0 >= 0 && w1 >= 0 && w2 >= 0) || (w0 <= 0 && w1 <= 0 && w2 <= 0)) put_pixel(s, x, y);
            }
            continue;
        }
        int l = k0 ? lo[0] : lo[1], h = k0 ? hi[0] : hi[1];
        if (k0 && k1) { if (lo[1] < l) l = lo[1]; if (hi[1] > h) h = hi[1]; }
        if (k0 || k1) fill_rect(s, l, y, h - l + 1, 1);
    }
    for (int y = ymin; !small && y <= ymax; y++) {
        for (int x = xmin; x <= xmax; x++) {
            int w0 = EDGE(x2, y2, x3, y3, x, y);
            int w1 = EDGE(x3, y3, x1, y1, x, y);
            int w2 = EDGE(x1, y1, x2, y2, x, y);
            if ((w0 >= 0 && w1 >= 0 && w2 >= 0) ||
                (w0 <= 0 && w1 <= 0 && w2 <= 0))
                put_pixel(s, x, y);
        }
    }
    #undef EDGE
}

static void fill_rrect(ds_state* s, int x, int y, int w, int h, int r) {
    if (w <= 0 || h <= 0) return;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    if (r <= 0) { fill_rect(s, x, y, w, h); return; }
    fill_rect(s, x, y + r, w, h - 2 * r);
    fill_rect(s, x + r, y,         w - 2 * r, r);
    fill_rect(s, x + r, y + h - r, w - 2 * r, r);
    int64_t r2 = (int64_t)r * r;
    int64_t vx0, vy0, vx1, vy1;
    vis_box(s, &vx0, &vy0, &vx1, &vy1);
    int64_t ta = (int64_t)y + r - 1 - vy1, tb = (int64_t)y + r - 1 - vy0;
    int64_t ba = vy0 - ((int64_t)y + h - r), bb = vy1 - ((int64_t)y + h - r);
    int64_t la = (int64_t)x + r - 1 - vx1, lb = (int64_t)x + r - 1 - vx0;
    int64_t ra = vx0 - ((int64_t)x + w - r), rb = vx1 - ((int64_t)x + w - r);
    int64_t dy_lo = ta < ba ? ta : ba, dy_hi = tb > bb ? tb : bb;
    int64_t dx_lo = la < ra ? la : ra, dx_hi = lb > rb ? lb : rb;
    if (dy_lo < 0) dy_lo = 0;
    if (dy_hi > r) dy_hi = r;
    if (dx_lo < 0) dx_lo = 0;
    if (dx_hi > r) dx_hi = r;
    for (int64_t dy = dy_lo; dy <= dy_hi; dy++) {
        if (!((dy >= ta && dy <= tb) || (dy >= ba && dy <= bb))) continue;
        int64_t dy2 = dy * dy;
        for (int64_t dx = dx_lo; dx <= dx_hi; dx++) {
            if (!((dx >= la && dx <= lb) || (dx >= ra && dx <= rb))) continue;
            if (dx*dx + dy2 <= r2) {
                put_pixel(s, x + r - 1 - dx,         y + r - 1 - dy);
                put_pixel(s, x + w - r     + dx,     y + r - 1 - dy);
                put_pixel(s, x + r - 1 - dx,         y + h - r + dy);
                put_pixel(s, x + w - r     + dx,     y + h - r + dy);
            }
        }
    }
}

/* HSL -> RGB. h in [0,360), s/l in [0,100]. */
static double hsl_f(double n, int h, double L, double a) {
    double k = fmod(n + h / 30.0, 12.0);
    double t = k - 3.0;
    if (t > 9.0 - k) t = 9.0 - k;
    if (t > 1.0)     t = 1.0;
    if (t < -1.0)    t = -1.0;
    return L - a * t;
}
static uint8_t hsl_byte(double f) {
    int i = (int)(f * 255 + 0.5);
    if (i < 0) i = 0;
    if (i > 255) i = 255;
    return (uint8_t)i;
}
static void hsl_to_rgb(int h, int s_pct, int l_pct, uint8_t* r, uint8_t* g, uint8_t* b) {
    while (h < 0) h += 360;
    h %= 360;
    double S = s_pct / 100.0, L = l_pct / 100.0;
    double a = S * (L < 1.0 - L ? L : 1.0 - L);
    *r = hsl_byte(hsl_f(0, h, L, a));
    *g = hsl_byte(hsl_f(8, h, L, a));
    *b = hsl_byte(hsl_f(4, h, L, a));
}

/* ─── text ──────────────────────────────────────────────────────────── */

static void draw_glyph(ds_state* s, int x, int y, char c) {
    if (c < FONT_FIRST || c > FONT_LAST) return;
    const uint8_t* g = (s->face > 0 && s->face < DS_FACES && g_face_ok[s->face])
                       ? g_faces[s->face][(int)c - FONT_FIRST]
                       : font_8x16[(int)c - FONT_FIRST];
    int k = s->text_scale < 1 ? 1 : s->text_scale;
    for (int row = 0; row < FONT_CELL_H; row++) {
        uint8_t bits = g[row];
        if (!bits) continue;
        if (k == 1 && s->poly_n) {
            for (int col = 0; col < FONT_CELL_W; col++)
                if (bits & (0x80 >> col)) put_pixel(s, x + col, y + row);
            continue;
        }
        for (int col = 0; col < FONT_CELL_W; ) {
            if (!(bits & (0x80 >> col))) { col++; continue; }
            int run = 1;
            while (col + run < FONT_CELL_W && (bits & (0x80 >> (col + run)))) run++;
            fill_rect(s, x + col * k, y + row * k, run * k, k);
            col += run;
        }
    }
}

/* the value in decimal, as "%d" writes it */
static int dec(int value, char* buf) {
    char t[12];
    int n = 0, neg = value < 0;
    uint32_t v = neg ? 0u - (uint32_t)value : (uint32_t)value;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    int k = 0;
    if (neg) buf[k++] = '-';
    while (n) buf[k++] = t[--n];
    buf[k] = 0;
    return k;
}

static void draw_textnum(ds_state* s, int x, int y, int value) {
    char buf[16];
    dec(value, buf);
    int cw = FONT_CELL_W * (s->text_scale < 1 ? 1 : s->text_scale);
    for (int i = 0; buf[i]; i++) draw_glyph(s, x + i * cw, y, buf[i]);
}

static void draw_str(ds_state* s, int x, int y, uint32_t addr) {
    if (!s->mem) { put_pixel(s, x, y); return; }
    uint8_t buf[256];
    size_t got = 0;
    if (s->mem(s->mem_user, addr, buf, sizeof(buf) - 1, &got) != 0) return;
    if (got >= sizeof(buf)) got = sizeof(buf) - 1;
    buf[got] = 0;
    int cw = FONT_CELL_W * (s->text_scale < 1 ? 1 : s->text_scale);
    for (size_t i = 0; i < got; i++) {
        if (buf[i] == 0) break;
        draw_glyph(s, x + (int)i * cw, y, (char)buf[i]);
    }
}

/* ─── clip, limit, polygons ─────────────────────────────────────────── */

static void reset_clip(ds_state* s) {
    s->clip_x0 = s->lim_x0; s->clip_y0 = s->lim_y0;
    s->clip_x1 = s->lim_x1; s->clip_y1 = s->lim_y1;
}

static int make_poly(ds_state* s, int cx, int cy, int rx, int ry, int sides, int* px, int* py) {
    if (sides < 3) return 0;
    if (sides > DS_POLY_MAX) sides = DS_POLY_MAX;
    if (rx > HD_COORD_MAX) rx = HD_COORD_MAX;
    if (rx < -HD_COORD_MAX) rx = -HD_COORD_MAX;
    if (ry > HD_COORD_MAX) ry = HD_COORD_MAX;
    if (ry < -HD_COORD_MAX) ry = -HD_COORD_MAX;
    /* the sines and cosines of a number of sides are worked out once
     * (the same values each time: in a module each costs thousands of
     * instructions, and an oval asks 48) */
    static double pc[DS_POLY_MAX + 1][DS_POLY_MAX], ps[DS_POLY_MAX + 1][DS_POLY_MAX];
    static unsigned char have[DS_POLY_MAX + 1];
    if (!have[sides]) {
        double step = 6.283185307179586 / sides;
        double a0 = -1.5707963267948966 + ((sides & 1) ? 0.0 : step / 2.0);
        for (int i = 0; i < sides; i++) {
            double a = a0 + step * i;
            pc[sides][i] = cos(a);
            ps[sides][i] = sin(a);
        }
        have[sides] = 1;
    }
    /* the corners' offsets for the last few sizes (each is a few double
     * multiplies and roundings: in the module, calls to f64.nb; a program
     * draws the same ovals frame after frame) */
    enum { KEEP = 8 };
    static int k_sides[KEEP], k_rx[KEEP], k_ry[KEEP], k_next;
    static short k_dx[KEEP][DS_POLY_MAX], k_dy[KEEP][DS_POLY_MAX];
    int k = -1;
    for (int i = 0; i < KEEP; i++)
        if (k_sides[i] == sides && k_rx[i] == rx && k_ry[i] == ry) { k = i; break; }
    if (k < 0 && rx >= -32767 && rx <= 32767 && ry >= -32767 && ry <= 32767) {
        k = k_next; k_next = (k_next + 1) % KEEP;
        for (int i = 0; i < sides; i++) {
            k_dx[k][i] = (short)round_away(pc[sides][i] * rx);
            k_dy[k][i] = (short)round_away(ps[sides][i] * ry);
        }
        k_sides[k] = sides; k_rx[k] = rx; k_ry[k] = ry;
    }
    for (int i = 0; i < sides; i++) {
        px[i] = cx + s->org_x + (k >= 0 ? k_dx[k][i] : round_away(pc[sides][i] * rx));
        py[i] = cy + s->org_y + (k >= 0 ? k_dy[k][i] : round_away(ps[sides][i] * ry));
    }
    return sides;
}

static void draw_poly(ds_state* s, const int32_t* a) {
    int px[DS_POLY_MAX], py[DS_POLY_MAX];
    int n = make_poly(s, a[0], a[1], a[2], a[3], a[4], px, py);
    if (!n) return;
    int x0 = px[0], x1 = px[0], y0 = py[0], y1 = py[0];
    for (int i = 1; i < n; i++) {
        if (px[i] < x0) x0 = px[i];
        if (px[i] > x1) x1 = px[i];
        if (py[i] < y0) y0 = py[i];
        if (py[i] > y1) y1 = py[i];
    }
    int ox = s->org_x, oy = s->org_y;
    if (x0 < s->clip_x0) x0 = s->clip_x0;
    if (y0 < s->clip_y0) y0 = s->clip_y0;
    if (x1 > s->clip_x1 - 1) x1 = s->clip_x1 - 1;
    if (y1 > s->clip_y1 - 1) y1 = s->clip_y1 - 1;
    /* small numbers and an area: the inside is where every edge has the
     * area's sign (the sum of the edges at any point is twice the area,
     * so the other sign is empty): one division an edge a row, in 32
     * bits, the same pixels as runs_of */
    int small = y0 >= -8192 && y1 <= 8192;
    int64_t D = 0;
    for (int i = 0; i < n; i++) {
        int j = i + 1 == n ? 0 : i + 1;
        if (px[i] < -8192 || px[i] > 8192 || py[i] < -8192 || py[i] > 8192) small = 0;
        D += (int64_t)px[i] * py[j] - (int64_t)py[i] * px[j];
    }
    if (small && D != 0) {
        for (int y = y0; y <= y1; y++) {
            int lo = x0, hi = x1, empty = 0;
            for (int i = 0; i < n && !empty; i++) {
                int j = i + 1 == n ? 0 : i + 1;
                int dx = px[j] - px[i], B = py[j] - py[i];
                int A = dx * (y - py[i]) + B * px[i];
                /* a division only where the edge narrows the run (a
                 * multiply says so: floor(A/B) < hi when A < hi*B, B > 0) */
                if (B == 0) { if (D > 0 ? A < 0 : A > 0) empty = 1; continue; }
                if (B < 0) { A = -A; B = -B; if (D > 0) { if (A > lo * B) lo = idiv_ceil(A, B); }
                                             else if (A < hi * B) hi = idiv_floor(A, B); }
                else if (D > 0) { if (A < hi * B) hi = idiv_floor(A, B); }
                else if (A > lo * B) lo = idiv_ceil(A, B);
                if (lo > hi) empty = 1;
            }
            if (!empty && lo <= hi) fill_rect(s, lo - ox, y - oy, hi - lo + 1, 1);
        }
        return;
    }
    /* a run a row (the pixels poly_has takes, found by division), not a
     * pixel at a time */
    for (int y = y0; y <= y1; y++) {
        int64_t ra[2], rb[2];
        int k = runs_of(px, py, n, y, x0, x1 + 1, ra, rb);
        for (int t = 0; t < k; t++)
            fill_rect(s, (int)ra[t] - ox, y - oy, (int)(rb[t] - ra[t] + 1), 1);
    }
}

/* ─── pictures and the rects list ───────────────────────────────────── */

#define HD_PIXELS_MAX_W 1024
#define HD_RECTS_MAX    4096

static void draw_pixels(ds_state* s, const int32_t* a) {
    int w = a[1], h = a[2], sc = a[5] < 1 ? 1 : a[5];
    if (w <= 0 || h <= 0 || w > HD_PIXELS_MAX_W || h > 4096 || sc > 64) return;
    if (!s->mem) return;
    int x0 = a[3] + s->org_x, y0 = a[4] + s->org_y;
    int cx0 = x0 < s->clip_x0 ? s->clip_x0 : x0;
    int cy0 = y0 < s->clip_y0 ? s->clip_y0 : y0;
    int cx1 = x0 + w * sc > s->clip_x1 ? s->clip_x1 : x0 + w * sc;
    int cy1 = y0 + h * sc > s->clip_y1 ? s->clip_y1 : y0 + h * sc;
    if (cx0 >= cx1 || cy0 >= cy1) return;
    for (int yy = cy0; yy < cy1; yy++) {
        int sy = (yy - y0) / sc;
        uint32_t row = (uint32_t)a[0] + (uint32_t)sy * (uint32_t)w * 4u;
        if (!s->poly_n) {
            emit_copy(s, cx0, yy, cx1 - cx0, row, (cx0 - x0) / sc, sc - (cx0 - x0) % sc, sc);
            continue;
        }
        int64_t ra[2], rb[2];
        int k = poly_runs(s, yy, cx0, cx1, ra, rb);
        for (int t = 0; t < k; t++) {
            int off = (int)ra[t] - x0;
            emit_copy(s, (int)ra[t], yy, (int)(rb[t] - ra[t] + 1), row, off / sc, sc - off % sc, sc);
        }
    }
}

static void draw_rects(ds_state* s, const int32_t* a) {
    int n = a[1];
    if (n <= 0 || n > HD_RECTS_MAX || !s->mem) return;
    static int32_t buf[512 * 5];
    uint32_t addr = (uint32_t)a[0];
    while (n > 0) {
        int k = n > 512 ? 512 : n;
        size_t got = 0;
        if (s->mem(s->mem_user, addr, (uint8_t*)buf, (size_t)k * 20, &got) != 0) return;
        if (got != (size_t)k * 20) {
            /* the memory ends inside: the whole groups of 64 before it */
            k = (int)(got / (64 * 20)) * 64;
            n = k;
        }
        for (int i = 0; i < k; i++) {
            const int32_t* v = buf + i * 5;
            s->fill_r = (uint8_t)(v[4] >> 16);
            s->fill_g = (uint8_t)(v[4] >> 8);
            s->fill_b = (uint8_t)v[4];
            fill_rect(s, v[0], v[1], v[2], v[3]);
        }
        addr += (uint32_t)k * 20u;
        n -= k;
    }
}

static void font_define(ds_state* s, const int32_t* a) {
    int n = a[0];
    if (n < 1 || n >= DS_FACES || !s->mem) return;
    static uint8_t buf[FONT_COUNT * FONT_CELL_H];
    size_t got = 0;
    if (s->mem(s->mem_user, (uint32_t)a[1], buf, sizeof(buf), &got) != 0 ||
        got != sizeof(buf)) return;
    memcpy(g_faces[n], buf, sizeof(buf));
    g_face_ok[n] = 1;
}

/* ─── the calls ─────────────────────────────────────────────────────── */

void ds_init(ds_state* s, int w, int h) {
    ds_mem_fn mem = s->mem; void* mu = s->mem_user;
    ds_out_fn out = s->out; void* ou = s->out_user;
    memset(s, 0, sizeof *s);
    s->mem = mem; s->mem_user = mu; s->out = out; s->out_user = ou;
    s->fill_r = s->fill_g = s->fill_b = 255;
    s->fill_a = 255;
    s->stroke_w = 1;
    s->font_sz = 12;
    s->width = w; s->height = h;
    s->clip_x1 = s->lim_x1 = w;
    s->clip_y1 = s->lim_y1 = h;
}

void ds_resize(ds_state* s, int w, int h) { s->width = w; s->height = h; }

int ds_call(ds_state* s, int op, const int32_t* a, int n, int32_t* result) {
    if (op < 0 || op >= DS_OPS) return -1;
    if (op == DS_WIDTH)  { if (result) *result = s->width;  return 0; }
    if (op == DS_HEIGHT) { if (result) *result = s->height; return 0; }
    if (n != ds_op_args(op)) return -1;
    switch (op) {
    case DS_CLEAR: {
        int x0 = s->clip_x0 < 0 ? 0 : s->clip_x0, y0 = s->clip_y0 < 0 ? 0 : s->clip_y0;
        int x1 = s->clip_x1 > s->width ? s->width : s->clip_x1;
        int y1 = s->clip_y1 > s->height ? s->height : s->clip_y1;
        emit_area(s, x0, y0, x1, y1, ink_of((uint8_t)a[0], (uint8_t)a[1], (uint8_t)a[2], 255));
        break;
    }
    case DS_FILL: s->fill_r = (uint8_t)a[0]; s->fill_g = (uint8_t)a[1]; s->fill_b = (uint8_t)a[2]; break;
    case DS_ALPHA: {
        int v = a[0];
        if (v < 0) v = 0;
        if (v > 255) v = 255;
        s->fill_a = (uint8_t)v;
        break;
    }
    case DS_HSL: hsl_to_rgb(a[0], a[1], a[2], &s->fill_r, &s->fill_g, &s->fill_b); break;
    case DS_STROKE_COLOR: s->stroke_r = (uint8_t)a[0]; s->stroke_g = (uint8_t)a[1]; s->stroke_b = (uint8_t)a[2]; break;
    case DS_STROKE: {
        int w = a[0]; if (w < 1) w = 1;
        if (w > HD_STROKE_MAX) w = HD_STROKE_MAX;
        s->stroke_w = w;
        break;
    }
    case DS_RECT: fill_rect(s, a[0], a[1], a[2], a[3]); break;
    case DS_RECT_STROKE: stroke_rect(s, a[0], a[1], a[2], a[3]); break;
    case DS_RRECT: fill_rrect(s, a[0], a[1], a[2], a[3], a[4]); break;
    case DS_CIRCLE: fill_circle(s, a[0], a[1], a[2]); break;
    case DS_CIRCLE_STROKE: stroke_circle(s, a[0], a[1], a[2]); break;
    case DS_LINE: stroke_line(s, a[0], a[1], a[2], a[3]); break;
    case DS_TRI: fill_tri(s, a[0], a[1], a[2], a[3], a[4], a[5]); break;
    case DS_PIXEL: put_pixel(s, a[0], a[1]); break;
    case DS_TEXT: draw_textnum(s, a[0], a[1], a[3]); break;
    case DS_TEXTNUM: draw_textnum(s, a[0], a[1], a[2]); break;
    case DS_STR: draw_str(s, a[0], a[1], (uint32_t)a[2]); break;
    case DS_FONT: {
        int sz = a[0];
        if (sz < 4) sz = 4;
        if (sz > 256) sz = 256;
        s->font_sz = sz;
        break;
    }
    case DS_CAMERA: break;
    case DS_CLIP: {
        if (a[2] <= 0 || a[3] <= 0) { reset_clip(s); break; }
        int x0 = a[0], y0 = a[1], x1 = a[0] + a[2], y1 = a[1] + a[3];
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x0 < s->lim_x0) x0 = s->lim_x0;
        if (y0 < s->lim_y0) y0 = s->lim_y0;
        if (x1 > s->lim_x1) x1 = s->lim_x1;
        if (y1 > s->lim_y1) y1 = s->lim_y1;
        if (x1 < x0) x1 = x0;
        if (y1 < y0) y1 = y0;
        s->clip_x0 = x0; s->clip_y0 = y0; s->clip_x1 = x1; s->clip_y1 = y1;
        break;
    }
    case DS_LIMIT:
        s->lim_x0 = 0; s->lim_y0 = 0; s->lim_x1 = s->width; s->lim_y1 = s->height;
        if (a[2] > 0 && a[3] > 0) {
            int x0 = a[0], y0 = a[1], x1 = a[0] + a[2], y1 = a[1] + a[3];
            if (x0 > s->lim_x0) s->lim_x0 = x0;
            if (y0 > s->lim_y0) s->lim_y0 = y0;
            if (x1 < s->lim_x1) s->lim_x1 = x1;
            if (y1 < s->lim_y1) s->lim_y1 = y1;
            if (s->lim_x1 < s->lim_x0) s->lim_x1 = s->lim_x0;
            if (s->lim_y1 < s->lim_y0) s->lim_y1 = s->lim_y0;
        }
        reset_clip(s);
        break;
    case DS_POLY: draw_poly(s, a); break;
    case DS_CLIP_POLY: s->poly_n = make_poly(s, a[0], a[1], a[2], a[3], a[4], s->poly_x, s->poly_y); break;
    case DS_FACE: s->face = a[0]; break;
    case DS_FONT_DEFINE: font_define(s, a); break;
    case DS_TEXT_SCALE: s->text_scale = a[0] < 1 ? 1 : (a[0] > 8 ? 8 : a[0]); break;
    case DS_PIXELS: draw_pixels(s, a); break;
    case DS_RECTS: draw_rects(s, a); break;
    case DS_ORIGIN: s->org_x = a[0]; s->org_y = a[1]; break;
    case DS_PRESENT_OP: rec_new(s, DS_PRESENT); break;
    }
    flush(s);
    return 0;
}
