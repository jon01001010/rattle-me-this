#!/bin/bash
# Builds FOLDER/kernel8.img from the proven crates, the glue in this folder, and the modules that SCRIPT names:
#     build.sh FOLDER [SCRIPT] [COMPILER OPTION]...
# SCRIPT is scripts/NAME.txt (default: scripts/desktop.txt). Each `module PATH` line of it names a .nb file in this folder. The file's
# (Only the tests do that. The kernel is scripts/card.txt, which names none: it reads the modules from the SD card.) The file's
# text goes into the image as it is, and beside it the NBW1 bytes that NEos's own parser and bytecode maker (tool/) make of it here.
# With ROUTE=direct, the crates go to ARM64 without C, by ../../arm64. Its README.md says what differs.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/../..
arm=$k/arm
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
script=${1:-$here/scripts/desktop.txt}
[ $# -gt 0 ] && shift
tool=${CROSS:-aarch64-linux-gnu-}
width=${SCREEN_W:-1024}
height=${SCREEN_H:-768}
route=${ROUTE:-c}
[ "$route" = c ] || [ "$route" = direct ] || { echo "build.sh: ROUTE is c or direct" >&2; exit 1; }

# NEos's parser and bytecode maker, unchanged, for this computer.
if [ ! -x "$out/nbw" ] || [ "$here/tool/nbw.c" -nt "$out/nbw" ]; then
    ${HOSTCC:-gcc} -O1 -w -I"$here/tool" -o "$out/nbw" "$here/tool/nbw.c" "$here/tool/nb_parse.c" "$here/tool/nb_emit_bytecode.c"
fi

# The modules, in the script's order.
mkdir -p "$out/built"
{
    echo '.section .rodata'
    echo '.global carried, carried_count, script, script_end'
    n=0
    table=
    while read -r word path _; do
        [ "$word" = module ] || continue
        name=$(basename "$path" .nb)
        "$out/nbw" "$here/$path" "$out/built/$name.nbw"
        echo ".balign 8"
        echo "path$n: .asciz \"$path\""
        echo "text$n: .incbin \"$here/$path\""
        echo "text_end$n: .byte 0"
        echo "built$n: .incbin \"$out/built/$name.nbw\""
        echo "built_end$n:"
        table+=".quad path$n, text$n, text_end$n, built$n, built_end$n"$'\n'
        n=$((n + 1))
    done < "$script"
    echo ".balign 8"
    echo "carried:"
    echo "$table"
    echo "carried_count: .quad $n"
    echo "script: .incbin \"$script\""
    echo "script_end: .byte 0"
} > "$out/modules.S"

crates=(call="$k/call/src/lib.rt,clamp,gate,machine,registry,route"
    whole="$k/whole/src/lib.rt,bridge,call,clamp,gate,machine,memory,registry,route,steps" built="$k/built/src/lib.rt,machine"
    load="$k/load/src/lib.rt,bridge,built,clamp,gate,machine,memory,registry,route,steps,whole"
    hardware="$k/hardware/src/lib.rt" footer="$k/footer/src/lib.rt,hardware" blocks="$k/blocks/src/lib.rt,footer,hardware" input="$k/input/src/lib.rt"
    literal="$k/literal/src/lib.rt" parse="$k/parse/src/lib.rt,literal" native="$k/native/src/lib.rt,machine,words")
roots=(whole::start whole::turn whole::resume
    whole::call_in whole::give_up gate::index
    memory::write load::find load::name_of load::begin_names load::begin load::add
    load::offer_all load::name_calls load::link load::place_data
    hardware::is_given hardware::write hardware::wait hardware::firmware hardware::area_for
    hardware::may_move hardware::take hardware::first
    footer::read footer::header footer::change footer::give_default footer::nth footer::grants
    blocks::find blocks::size blocks::read blocks::write blocks::forget
    parse::build load::load_new load::take_out
    native::entry native::compile whole::fall memory::grow steps::reals words::pair
    input::is_full input::put input::take input::step input::follow input::report)
if [ "$route" = direct ]; then
    python3 "$k/arm64/compile.py" "$out/direct" "${roots[@]}" -- "${crates[@]}"
    echo '#include "direct.h"' > "$out/kernel.h"
else
    "$arm/mir.sh" "$out/mir" "${crates[@]}" > /dev/null
    named=()
    for root in "${roots[@]}"; do named+=(--root "$root"); done
    # The interpreter is only called by proven code, so it goes without the checks that the proofs make needless: a third of its time.
    # The crates that this folder's C calls keep theirs.
    # `memory` is written twice, with and without: the interpreter's loads and stores call the one without. (../../arm/README.md)
    python3 "$arm/mir2c.py" --out "$out/kernel.c" --header "$out/kernel.h" --proven machine,steps,words --twice memory --inline machine::act,machine::step,machine::stay,machine::after_work,machine::after_push,machine::after_second,machine::after_get,machine::after_mark,whole::turn,whole::resume,steps::load,steps::store,memory::write,memory::write_byte,memory::read_byte,memory::is_inside,memory::hold_all --wide steps::Trap "${named[@]}" "$out"/mir/*.mir
fi

# The translated crates are compiled with the flags of ../loop/build.sh. The glue and NEos's drawing code are plain C.
common=(-std=gnu11 -O2 -mcpu=cortex-a53 -mstrict-align -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419
    -ffp-contract=off -fno-math-errno -fno-strict-aliasing -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie
    -DSCREEN_W="$width" -DSCREEN_H="$height" -DMMU_ON="${MMU:-1}" -I"$arm" -I"$out" -I"$here")
together=
if [ "$route" = direct ]; then
    common+=(-I"$out/direct")
    # Rattle keeps the variant of these enums among a field's unused values, so they have no `tag` for the glue to read.
    sed -e 's/\badded\.tag\b/load_Added_tag(\&added)/g' -e 's/\bjoined\.tag\b/load_Joined_tag(\&joined)/g' \
        -e 's/\bjoined\.u\.v1\.f0\.tag\b/load_Added_tag(\&joined.u.v1.f0)/g' "$here/load.c" > "$out/direct/load.c"
    sed 's/\bbegan\.tag\b/whole_Began_tag(\&began)/g' "$here/run.c" > "$out/direct/run.c"
    glue=$out/direct
    code=("$k/arm64/direct.S" "$out/direct/image.S")
else
    strict=(-Wall -Wextra -Wno-unused -Wno-unused-parameter -Wno-type-limits -Werror=conversion -Werror=sign-conversion
        -Werror=int-conversion -Werror=incompatible-pointer-types)
    # The time of a module's step is made here. The translated C is full of copies of what doesn't change: clang takes them out, gcc
    # leaves most of them in, and its interpreter needs about twice as many instructions a step. gcc still checks the types.
    if command -v clang > /dev/null; then
        "${tool}gcc" "${common[@]}" "${strict[@]}" -fsyntax-only "$out/kernel.c"
        # (The processor's fault 843419 is mended by the linker, for every object: see the last gcc below.)
        # run.c is compiled together with the crates: it asks for turn after turn, and the compiler then sees through both.
        "${tool}gcc" "${common[@]}" -Wall -Wextra -Wno-unused-parameter -Wno-type-limits "$@" -fsyntax-only "$here/run.c"
        printf '#include "kernel.c"\n#include "run.c"\n' > "$out/together.c"
        clang --target=aarch64-linux-gnu "${common[@]/-mfix-cortex-a53-843419/-O3}" "$@" -w -c "$out/together.c" -o "$out/kernel.o"
        together=1
    else
        echo "build.sh: no clang: modules will run at about half the speed, and USB on a real Pi may be too slow" >&2
        "${tool}gcc" "${common[@]}" "${strict[@]}" -O3 -c "$out/kernel.c" -o "$out/kernel.o"
    fi
    code=("$out/kernel.o")
    glue=$here
fi
run=("$glue/run.c")
[ -z "$together" ] || run=()
"${tool}gcc" "${common[@]}" -w -I"$here/libc" -I"$here/neos" -c "$here/neos/draw_shapes.c" -o "$out/draw_shapes.o"
neos=()
for f in pi_sdhost pi_emmc pi_block fat_boot; do
    "${tool}gcc" "${common[@]}" -w -I"$here/libc" -I"$here/neos" -c "$here/neos/$f.c" -o "$out/$f.o"
    neos+=("$out/$f.o")
done
"${tool}gcc" "${common[@]}" -Wall -Wextra -Wno-unused-parameter -Wno-type-limits -nostdlib -static -Wl,--build-id=none,--no-warn-rwx-segments \
    -Wl,-T,"$here/../link.ld" "$@" "$here/start.S" "$out/modules.S" "$here/base.c" "$here/boot.c" "$here/mmu.c" "$here/fb.c" "$here/libm.c" "$here/canvas.c" \
    "$here/files.c" "$here/save.c" "$here/card.c" "$glue/load.c" "${run[@]}" "$here/services.c" "$here/source.c" "$here/input.c" "$here/usb.c" "$here/meter.c" "$here/loop.c" "$here/main.c" "${code[@]}" "$out/draw_shapes.o" "${neos[@]}" -lgcc \
    -o "$out/kernel8.elf"
"${tool}objcopy" -O binary "$out/kernel8.elf" "$out/kernel8.img"
