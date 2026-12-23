#!/bin/bash
# Builds FOLDER/kernel8.img from the proven queue and main.c: build.sh FOLDER [COMPILER OPTION]...
# With CHANGE set, that sed script is run over the translated C first, which test.sh uses to plant a fault.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/../..
arm=$k/arm
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
tool=${CROSS:-aarch64-linux-gnu-}

"$arm/mir.sh" "$out/mir" queue="$k/queue/src/lib.rt" > /dev/null
python3 "$arm/mir2c.py" --out "$out/kernel.c" --header "$out/kernel.h" --root queue::put --root queue::take --root queue::count \
    "$out"/mir/*.mir
[ -z "${CHANGE:-}" ] || sed -i "$CHANGE" "$out/kernel.c"

# The flags are those of ../rattle/build.sh. The startup code is this folder's, since it also starts cores 1 to 3.
"${tool}gcc" -std=gnu11 -O2 -Wall -Wextra -Wno-unused -Wno-unused-parameter -Wno-type-limits -Werror=conversion -Werror=sign-conversion -Werror=int-conversion \
    -Werror=incompatible-pointer-types -mcpu=cortex-a53 -mstrict-align \
    -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -ffp-contract=off -fno-math-errno -fno-strict-aliasing \
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie -nostdlib -static \
    -Wl,--build-id=none,--no-warn-rwx-segments -Wl,-T,"$here/../link.ld" "$@" -I"$arm" -I"$out" \
    "$here/start.S" "$here/main.c" "$out/kernel.c" -lgcc -o "$out/kernel8.elf"
"${tool}objcopy" -O binary "$out/kernel8.elf" "$out/kernel8.img"
