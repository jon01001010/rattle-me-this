/* What NEos's files ask of <string.h>. The functions are in ../base.c, and strstr in ../card.c. */
#ifndef SCREEN_STRING_H
#define SCREEN_STRING_H
#include "../base.h"
char* strstr(const char* in, const char* what);
#endif
