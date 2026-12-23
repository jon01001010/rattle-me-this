// Runs more_lib.rt as compiled to ARM64, and prints its text. more.c is the header that compile.py makes, by another name.
#include "hosted.h"
#include "more.c"

static uint8_t out[65536];

int main(void)
{
    uint64_t len = more_lib_run((core_slice_MutSlice_of_u8){out, sizeof out});
    return fwrite(out, 1, len, stdout) == len ? 0 : 1;
}
