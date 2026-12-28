#!/bin/bash
# Compares the words of the 64-bit words of `words` with NEos's interpreter (neos_cases.inc), as C for this machine and, if the tools are there, as ARM64
# under qemu-aarch64. A folder for the work is the first argument.
set -e
here=$(cd "$(dirname "$0")" && pwd); k=$here/../..; out=${1:?a folder for the work}
mkdir -p "$out"
"$k/arm/mir.sh" "$out/mir" words="$k/words/src/lib.rt" > /dev/null
python3 "$k/arm/mir2c.py" --out "$out/words64.c" --header "$out/words64.h" --root words::pair --root words::takes --root words::gives_one "$out/mir/words.mir" "$out/mir/core.mir"
flags=(-O2 -ffp-contract=off -fno-strict-aliasing -w -I"$k/arm" -I"$out" -I"$here")
cc "${flags[@]}" "$here/compare.c" "$out/words64.c" -lm -o "$out/compare"
echo -n "this machine: "; "$out/compare" "${2:-200000}"
if command -v aarch64-linux-gnu-gcc > /dev/null && command -v qemu-aarch64 > /dev/null; then
    aarch64-linux-gnu-gcc "${flags[@]}" -mcpu=cortex-a53 -static "$here/compare.c" "$out/words64.c" -lm -o "$out/compare64"
    echo -n "ARM64: "; qemu-aarch64 "$out/compare64" "${2:-200000}"
fi
