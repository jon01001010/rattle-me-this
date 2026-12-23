#!/bin/bash
# Builds FOLDER/kernel8.img from the proven crates and tied.rt: build.sh FOLDER [COMPILER OPTION]...
# With CHANGE set, that sed script is run over the translated C first, which test.sh uses to plant a fault.
# With ROUTE=direct, the crates go to ARM64 without C, by ../../arm64. Its README.md says what differs. CHANGE is then not used.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/../..
arm=$k/arm
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
tool=${CROSS:-aarch64-linux-gnu-}
route=${ROUTE:-c}
[ "$route" = c ] || [ "$route" = direct ] || { echo "build.sh: ROUTE is c or direct" >&2; exit 1; }

crates=(call="$k/call/src/lib.rt,clamp,gate,machine,registry,route"
    whole="$k/whole/src/lib.rt,bridge,call,clamp,gate,machine,memory,registry,route,steps" text="$arm/tests/text.rt"
    tied="$here/tied.rt,bridge,gate,clamp,registry,memory,steps,machine,route,whole,text")
if [ "$route" = direct ]; then
    python3 "$k/arm64/compile.py" "$out/direct" tied::run -- "${crates[@]}"
    echo '#include "direct.h"' > "$out/kernel.h"
    code=(-I"$out/direct" "$k/arm64/direct.S" "$out/direct/image.S")
else
    "$arm/mir.sh" "$out/mir" "${crates[@]}" > /dev/null
    python3 "$arm/mir2c.py" --out "$out/kernel.c" --header "$out/kernel.h" --root tied::run "$out"/mir/*.mir
    [ -z "${CHANGE:-}" ] || sed -i "$CHANGE" "$out/kernel.c"
    code=("$out/kernel.c")
fi

# The flags are those of ../rattle/build.sh, and so is the startup code. It takes expected.txt from this folder.
"${tool}gcc" -std=gnu11 -O2 -Wall -Wextra -Wno-unused -Wno-unused-parameter -Wno-type-limits -Werror=conversion -Werror=sign-conversion -Werror=int-conversion \
    -Werror=incompatible-pointer-types -mcpu=cortex-a53 -mstrict-align \
    -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -ffp-contract=off -fno-math-errno -fno-strict-aliasing \
    -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie -nostdlib -static \
    -Wl,--build-id=none,--no-warn-rwx-segments -Wl,-T,"$here/../link.ld" "$@" -I"$arm" -I"$out" \
    -Wa,-I"$here" "$here/../rattle/start.S" "$here/main.c" "${code[@]}" -lgcc -o "$out/kernel8.elf"
"${tool}objcopy" -O binary "$out/kernel8.elf" "$out/kernel8.img"
