#!/bin/bash
# Compares the kernel's crates as Rattle compiles them with the same crates through C, on x86-64 and on ARM64 in QEMU.
#   test.sh [FOLDER]    FOLDER holds more programs for the interpreter, in files named progs.*, as ../reference/modules.c writes them
# It needs rattle/build/rattle, gcc, gcc-aarch64-linux-gnu and qemu-user. Nothing here is a proof.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/..
t=$here/tests
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
flags=$(cat "$here/flags")

"$here/mir.sh" "$work/mir" text="$t/text.rt" words_lib="$t/words_lib.rt,words,text" \
    modules_lib="$t/modules_lib.rt,memory,steps,machine,text" crates_lib="$t/crates_lib.rt,gate,clamp,registry,memory,bridge,text" > /dev/null

# What Rattle's own compiler makes of the drivers, and of the reference driver that they were copied from.
"$t/native.sh" "$work/words.rattle" "$t/words_main.rt" words="$k/words/src/lib.rt" text="$t/text.rt" words_lib="$t/words_lib.rt,words,text"
"$t/native.sh" "$work/words.reference" "$k/reference/words.rt" words="$k/words/src/lib.rt"
machine=(memory="$k/memory/src/lib.rt" words="$k/words/src/lib.rt" steps="$k/steps/src/lib.rt,memory,words"
    machine="$k/machine/src/lib.rt,memory,words,steps")
"$t/native.sh" "$work/modules.rattle" "$t/modules_main.rt" "${machine[@]}" text="$t/text.rt" \
    modules_lib="$t/modules_lib.rt,memory,steps,machine,text"
"$t/native.sh" "$work/modules.reference" "$k/reference/modules.rt" "${machine[@]}"

tables=(gate="$k/gate/src/lib.rt" clamp="$k/clamp/src/lib.rt" registry="$k/registry/src/lib.rt,gate,clamp")
bridge=(memory="$k/memory/src/lib.rt" bridge="$k/bridge/src/lib.rt,memory")
"$t/native.sh" "$work/crates.rattle" "$t/crates_main.rt" "${tables[@]}" "${bridge[@]}" text="$t/text.rt" \
    crates_lib="$t/crates_lib.rt,gate,clamp,registry,memory,bridge,text"
"$t/native.sh" "$work/clamps.reference" "$k/reference/clamps.rt" clamp="$k/clamp/src/lib.rt"
"$t/native.sh" "$work/bridges.reference" "$k/reference/bridges.rt" "${bridge[@]}"
"$t/native.sh" "$work/tables.reference" "$k/reference/tables.rt" "${tables[@]}"

# The same through C.
for name in words modules crates; do
    roots="--root ${name}_lib::run"
    [ $name != crates ] || roots="--root crates_lib::clamps --root crates_lib::bridges --root crates_lib::tables"
    python3 "$here/mir2c.py" --out "$work/$name.c" $roots "$work"/mir/*.mir
    gcc $flags -I"$here" -I"$work" "$t/${name}_main.c" -o "$work/$name.x86" -lm
    gcc $flags -O0 -I"$here" -I"$work" "$t/${name}_main.c" -o "$work/$name.x86-O0" -lm
    aarch64-linux-gnu-gcc $flags -mcpu=cortex-a53 -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -static \
        -I"$here" -I"$work" "$t/${name}_main.c" -o "$work/$name.arm" -lm
    aarch64-linux-gnu-gcc $flags -mcpu=cortex-a53 -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -static \
        -DRT_NAN_AS_X86 -I"$here" -I"$work" "$t/${name}_main.c" -o "$work/$name.arm-nan" -lm
done
arm() { qemu-aarch64 -cpu cortex-a53 "$@"; }

# All nine crates, whole: every function of theirs has to translate, and both compilers have to take the C. Only some of it runs below.
python3 "$here/mir2c.py" --count --out "$work/crates.c" --root gate --root clamp --root registry --root memory --root bridge --root words \
    --root steps --root machine --root route "$work"/mir/*.mir > "$work/counts"
head -1 "$work/counts" | sed 's/^/all nine crates: /'
gcc $flags -I"$here" -c "$work/crates.c" -o "$work/crates.x86.o"
aarch64-linux-gnu-gcc $flags -mcpu=cortex-a53 -I"$here" -c "$work/crates.c" -o "$work/crates.arm.o"

"$work/words.rattle" > "$work/words.txt"
"$work/words.reference" | cmp - "$work/words.txt"
"$work/words.x86" | cmp - "$work/words.txt"
"$work/words.x86-O0" | cmp - "$work/words.txt"
arm "$work/words.arm" | cmp - "$work/words.txt"
arm "$work/words.arm-nan" | cmp - "$work/words.txt"
echo "words: $(wc -l < "$work/words.txt") lines, the same from Rattle, from C on x86-64 (-O2 and -O0) and from C on ARM64"

"$work/crates.rattle" > "$work/crates.txt"
{ "$work/clamps.reference"; "$work/bridges.reference"; "$work/tables.reference"; } | cmp - "$work/crates.txt"
"$work/crates.x86" | cmp - "$work/crates.txt"
"$work/crates.x86-O0" | cmp - "$work/crates.txt"
arm "$work/crates.arm" | cmp - "$work/crates.txt"
echo "clamps, bridge, registry and gate: $(wc -l < "$work/crates.txt") lines, the same from Rattle, from C on x86-64 (-O2 and -O0) and from C on ARM64"

runs=0 tapes=0 other=0
for tape in "$t/edges.tape" ${1:+"$1"/progs.*}; do
    python3 "$t/tape_ok.py" "$tape" || { echo "skipped, since it is cut short: $tape"; continue; }
    "$work/modules.rattle" "$tape" > "$work/modules.txt"
    "$work/modules.reference" "$tape" | cmp - "$work/modules.txt"
    "$work/modules.x86" "$tape" | cmp - "$work/modules.txt"
    arm "$work/modules.arm-nan" "$tape" | cmp - "$work/modules.txt"
    # ARM64 makes another NaN than x86-64 where MIR allows any, so its own output may differ in those runs. See rt.h.
    arm "$work/modules.arm" "$tape" > "$work/modules.arm.txt"
    other=$((other + $(diff "$work/modules.txt" "$work/modules.arm.txt" | grep -c '^>' || true)))
    runs=$((runs + $(wc -l < "$work/modules.txt"))) tapes=$((tapes + 1))
done
"$work/modules.x86-O0" "$t/edges.tape" | cmp - <("$work/modules.rattle" "$t/edges.tape")
echo "interpreter: $runs runs in $tapes files, the same from Rattle, from C on x86-64 and from C on ARM64 with x86-64's NaN"
echo "interpreter: with ARM64's own NaN, $other of those runs print something else"

# A wrong translation has to be noticed: here the remainder of two u32 becomes their quotient.
sed 's/rt_rem_u32(/rt_div_u32(/' "$work/words.c" > "$work/changed.c"
! cmp -s "$work/words.c" "$work/changed.c"
mkdir "$work/changed"
mv "$work/changed.c" "$work/changed/words.c"
gcc $flags -I"$here" -I"$work/changed" "$t/words_main.c" -o "$work/changed.x86" -lm
if "$work/changed.x86" 2> /dev/null | cmp -s - "$work/words.txt"; then echo "a wrong translation went unnoticed"; exit 1; fi
echo "a wrong translation: noticed"

# What the translator does not know has to stop it. The atomics of `core` are an example.
if python3 "$here/mir2c.py" --out "$work/no.c" --root core::sync "$work"/mir/core.mir 2> "$work/refusal"; then
    echo "the translator took what it should refuse"; exit 1
fi
grep -q '^mir2c: refused: ' "$work/refusal"
echo "refusal: $(head -c 150 "$work/refusal")"
echo PASS
