// Runs modules_lib.rt as translated to C, on the programs in the file that it is given, and prints its text.
// modules.c is made by mir2c.py with --root modules_lib::run. The arrays have the lengths that modules_main.rt gives them.
#include "hosted.h"
#include "modules.c"

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    size_t n;
    unsigned char *input = whole(argv[1], &n);
    size_t most = 16 * 1024 * 1024;
    unsigned char *out = room(most, 1);
    uint64_t len = modules_lib_run(
        SLICE(core_slice_RefSlice_of_u8, input, n),
        SLICE(core_slice_MutSlice_of_u8, out, most),
        SLICE(core_slice_MutSlice_of_memory_Frame, room(2048, sizeof(memory_Frame)), 2048),
        SLICE(core_slice_MutSlice_of_u8, room(2048, 4096), 2048 * 4096),
        SLICE(core_slice_MutSlice_of_u32, room(1024, 4), 1024),
        SLICE(core_slice_MutSlice_of_u32, room(65536, 4), 65536),
        SLICE(core_slice_MutSlice_of_steps_Area, room(256 * 32, sizeof(steps_Area)), 256 * 32),
        SLICE(core_slice_MutSlice_of_machine_Running, room(256, sizeof(machine_Running)), 256),
        SLICE(core_slice_MutSlice_of_core_option_Option_of_usize, room(16384, sizeof(core_option_Option_of_usize)), 16384),
        SLICE(core_slice_MutSlice_of_u32, room(n, 4), n),
        SLICE(core_slice_MutSlice_of_u32, room(n, 4), n),
        SLICE(core_slice_MutSlice_of_modules_lib_Part, room(n, sizeof(modules_lib_Part)), n),
        SLICE(core_slice_MutSlice_of_machine_Host, room(n, sizeof(machine_Host)), n),
        SLICE(core_slice_MutSlice_of_u8, room(n, 1), n),
        SLICE(core_slice_MutSlice_of_u32, room(n, 4), n),
        SLICE(core_slice_MutSlice_of_u32, room(n, 4), n),
        SLICE(core_slice_MutSlice_of_machine_Func, room(n, sizeof(machine_Func)), n));
    return fwrite(out, 1, len, stdout) == len ? 0 : 1;
}
