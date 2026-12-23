/* What NEos's draw_shapes.c asks of <math.h>. The functions are in ../libm.c, and are not NEos's: see there. */
#ifndef SCREEN_MATH_H
#define SCREEN_MATH_H
double sqrt(double x);
double floor(double x);
long lround(double x);
double sin(double x);
double cos(double x);
double trunc(double x);
double fmod(double x, double y);
#endif
