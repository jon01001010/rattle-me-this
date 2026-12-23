// Runs crates_lib.rt as translated to C, and prints its three texts one after the other.
// crates.c is made by mir2c.py with --root crates_lib::clamps --root crates_lib::bridges --root crates_lib::tables.
#include "hosted.h"
#include "crates.c"

int main(void)
{
    size_t most = 1024 * 1024;
    unsigned char *out = room(most, 1);
    core_slice_MutSlice_of_u8 text = SLICE(core_slice_MutSlice_of_u8, out, most);
    uint64_t len = crates_lib_clamps(text);
    if (fwrite(out, 1, len, stdout) != len) return 1;
    len = crates_lib_bridges(text, SLICE(core_slice_MutSlice_of_u8, room(32, 4096), 32 * 4096));
    if (fwrite(out, 1, len, stdout) != len) return 1;
    len = crates_lib_tables(text, SLICE(core_slice_MutSlice_of_registry_Module, room(1000, sizeof(registry_Module)), 1000),
        SLICE(core_slice_MutSlice_of_gate_Place, room(1000, sizeof(gate_Place)), 1000),
        SLICE(core_slice_MutSlice_of_gate_Function, room(7000, sizeof(gate_Function)), 7000),
        SLICE(core_slice_MutSlice_of_usize, room(1000, 8), 1000));
    return fwrite(out, 1, len, stdout) == len ? 0 : 1;
}
