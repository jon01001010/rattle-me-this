#!/bin/bash
# Builds FOLDER/kernel8.img from the proven crates, the glue in this folder, and the modules that SCRIPT names:
#     build.sh FOLDER [SCRIPT] [COMPILER OPTION]...
# SCRIPT is scripts/NAME.txt (default: scripts/desktop.txt). Each `module PATH` line of it names a .nb file in this folder. The file's
# text goes into the image as it is, and beside it the NBW1 bytes that NEos's own parser and bytecode maker (tool/) make of it here.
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

"$arm/mir.sh" "$out/mir" call="$k/call/src/lib.rt,clamp,gate,machine,registry,route" \
    whole="$k/whole/src/lib.rt,bridge,call,clamp,gate,machine,memory,registry,route,steps" built="$k/built/src/lib.rt,machine" \
    load="$k/load/src/lib.rt,bridge,built,clamp,gate,machine,memory,registry,route,steps,whole" \
    hardware="$k/hardware/src/lib.rt" footer="$k/footer/src/lib.rt,hardware" blocks="$k/blocks/src/lib.rt,footer,hardware" input="$k/input/src/lib.rt" > /dev/null
python3 "$arm/mir2c.py" --out "$out/kernel.c" --header "$out/kernel.h" --root whole::start --root whole::turn --root whole::resume \
    --root whole::call_in --root whole::give_up --root gate::index \
    --root memory::write --root load::find --root load::name_of --root load::begin_names --root load::begin --root load::add \
    --root load::offer_all --root load::name_calls --root load::link --root load::place_data \
    --root hardware::is_given --root hardware::write --root hardware::wait --root hardware::firmware --root hardware::area_for \
    --root hardware::may_move --root hardware::take --root hardware::first \
    --root footer::read --root footer::header --root footer::change --root footer::give_default --root footer::nth --root footer::grants \
    --root blocks::find --root blocks::size --root blocks::read --root blocks::write \
    --root input::is_full --root input::put --root input::take --root input::step --root input::follow --root input::report "$out"/mir/*.mir

# The translated crates are compiled with the flags of ../loop/build.sh. The glue and NEos's drawing code are plain C.
common=(-std=gnu11 -O2 -mcpu=cortex-a53 -mstrict-align -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419
    -ffp-contract=off -fno-math-errno -fno-strict-aliasing -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie
    -DSCREEN_W="$width" -DSCREEN_H="$height" -DMMU_ON="${MMU:-1}" -I"$arm" -I"$out" -I"$here")
"${tool}gcc" "${common[@]}" -Wall -Wextra -Wno-unused -Wno-unused-parameter -Wno-type-limits -Werror=conversion -Werror=sign-conversion \
    -Werror=int-conversion -Werror=incompatible-pointer-types -c "$out/kernel.c" -o "$out/kernel.o"
"${tool}gcc" "${common[@]}" -w -I"$here/libc" -I"$here/neos" -c "$here/neos/draw_shapes.c" -o "$out/draw_shapes.o"
"${tool}gcc" "${common[@]}" -Wall -Wextra -Wno-unused-parameter -Wno-type-limits -nostdlib -static -Wl,--build-id=none,--no-warn-rwx-segments \
    -Wl,-T,"$here/../link.ld" "$@" "$here/start.S" "$out/modules.S" "$here/base.c" "$here/mmu.c" "$here/fb.c" "$here/libm.c" "$here/canvas.c" \
    "$here/files.c" "$here/load.c" "$here/run.c" "$here/services.c" "$here/input.c" "$here/usb.c" "$here/loop.c" "$here/main.c" "$out/kernel.o" "$out/draw_shapes.o" -lgcc \
    -o "$out/kernel8.elf"
"${tool}objcopy" -O binary "$out/kernel8.elf" "$out/kernel8.img"
