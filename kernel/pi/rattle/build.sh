#!/bin/bash
# Builds FOLDER/kernel8.img from the proven crates and demo.rt: build.sh FOLDER [COMPILER OPTION]...
# With CHANGE set, that sed script is run over the translated C first, which test.sh uses to plant a fault.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
arm=$here/../../arm
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
tool=${CROSS:-aarch64-linux-gnu-}

"$arm/mir.sh" "$out/mir" text="$arm/tests/text.rt" demo="$here/demo.rt,gate,clamp,registry,memory,steps,machine,route,text" > /dev/null
python3 "$arm/mir2c.py" --out "$out/kernel.c" --header "$out/kernel.h" --root demo::run "$out"/mir/*.mir
[ -z "${CHANGE:-}" ] || sed -i "$CHANGE" "$out/kernel.c"

# With the MMU off, all memory is Device memory, where an unaligned access faults. The f32 words need the floating-point registers.
"${tool}gcc" -std=gnu11 -O2 -Wall -Wextra -Wno-unused -Wno-unused-parameter -Wno-type-limits -Werror=conversion -Werror=sign-conversion -Werror=int-conversion \
    -Werror=incompatible-pointer-types -mcpu=cortex-a53 -mstrict-align \
    -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -ffp-contract=off -fno-math-errno -fno-strict-aliasing \
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie -nostdlib -static \
    -Wl,--build-id=none,--no-warn-rwx-segments -Wl,-T,"$here/../link.ld" "$@" -I"$arm" -I"$out" \
    -Wa,-I"$here" "$here/start.S" "$here/main.c" "$out/kernel.c" -lgcc -o "$out/kernel8.elf"
"${tool}objcopy" -O binary "$out/kernel8.elf" "$out/kernel8.img"
