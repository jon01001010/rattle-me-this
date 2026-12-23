// Prints the first of the texts of ../../arm/tests/crates_lib.rt, which needs the core of the instructions only.
#include "hosted.h"
#include "crates.c"

int main(void)
{
    size_t most = 1024 * 1024;
    unsigned char *out = room(most, 1);
    uint64_t len = crates_lib_clamps(SLICE(core_slice_MutSlice_of_u8, out, most));
    return fwrite(out, 1, len, stdout) == len ? 0 : 1;
}
