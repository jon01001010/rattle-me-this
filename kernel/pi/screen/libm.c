/* The five functions of <math.h> that NEos's draw_shapes.c calls. NEos links newlib's. These are short stand-ins, and nothing
 * proves or measures that they round as newlib's do: `sqrt` is the processor's own instruction, and exact. `sin` and `cos` are
 * series, good to about 1e-12, which draw_shapes.c uses only for the corners of polygons and ovals. A corner that lies within
 * that of half a pixel could land one pixel off from NEos's. */
#include "libc/math.h"

double sqrt(double x) { return __builtin_sqrt(x); }

double floor(double x) {
    if (x != x || x > 9007199254740992.0 || x < -9007199254740992.0) return x;
    long long whole = (long long)x;
    double back = (double)whole;
    return back > x ? back - 1.0 : back;
}

long lround(double x) {
    return x < 0 ? -(long)(-x + 0.5) : (long)(x + 0.5);
}

/* The sine of x, for x from -pi/4 to pi/4, and the cosine. */
static double sin_small(double x) {
    double x2 = x * x, term = x, sum = x;
    for (int k = 1; k <= 9; k++) { term = -term * x2 / (double)((2 * k) * (2 * k + 1)); sum += term; }
    return sum;
}

static double cos_small(double x) {
    double x2 = x * x, term = 1.0, sum = 1.0;
    for (int k = 1; k <= 9; k++) { term = -term * x2 / (double)((2 * k - 1) * (2 * k)); sum += term; }
    return sum;
}

/* x as a quarter turn `q` and the rest, which is from -pi/4 to pi/4. */
static double reduce(double x, int* q) {
    const double half_pi = 1.5707963267948966;
    double turns = floor(x / half_pi + 0.5);
    *q = (int)((long long)turns & 3);
    return x - turns * half_pi;
}

double sin(double x) {
    int q;
    double r = reduce(x, &q);
    return q == 0 ? sin_small(r) : q == 1 ? cos_small(r) : q == 2 ? -sin_small(r) : -cos_small(r);
}

double cos(double x) {
    int q;
    double r = reduce(x, &q);
    return q == 0 ? cos_small(r) : q == 1 ? -sin_small(r) : q == 2 ? -cos_small(r) : sin_small(r);
}

/* What is left of x after whole steps of y, with the sign of x. draw_shapes.c asks it for a hue, which is small. */
double fmod(double x, double y) {
    if (y == 0 || x != x || y != y) return 0.0 / 0.0;
    double steps = x / y;
    if (steps > 9007199254740992.0 || steps < -9007199254740992.0) return 0;
    double whole = (double)(long long)steps;
    return x - whole * y;
}

/* x without what is after the point. */
double trunc(double x) {
    if (x != x || x > 9007199254740992.0 || x < -9007199254740992.0) return x;
    return (double)(long long)x;
}
