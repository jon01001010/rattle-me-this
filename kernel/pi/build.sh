#!/bin/bash
# Builds FOLDER/kernel8.img: build.sh FOLDER [COMPILER OPTION]...
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
tool=${CROSS:-aarch64-linux-gnu-}
# With the MMU off, all memory is Device memory, where an unaligned access faults.
"${tool}gcc" -std=c11 -O2 -Wall -Wextra -Wno-unused-function -mcpu=cortex-a53 -mgeneral-regs-only -mstrict-align -mno-outline-atomics \
    -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -no-pie \
    -nostdlib -static -Wl,--build-id=none,--no-warn-rwx-segments -Wl,-T,"$here/link.ld" "$@" -I"$here" -I"$here/../reference" \
    -Wa,-I"$here/../reference" "$here/start.S" "$here/main.c" \
    -x c <(sed 's/^int main(void)/int answers_main(void)/' "$here/../reference/answers.c") -o "$out/kernel8.elf"
"${tool}objcopy" -O binary "$out/kernel8.elf" "$out/kernel8.img"
