// Runs words_lib.rt as translated to C, and prints its text. words.c is made by mir2c.py with --root words_lib::run.
#include "hosted.h"
#include "words.c"

static uint8_t out[65536];

int main(void)
{
    uint64_t len = words_lib_run((core_slice_MutSlice_of_u8){out, sizeof out});
    return fwrite(out, 1, len, stdout) == len ? 0 : 1;
}
