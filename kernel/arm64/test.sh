#!/bin/bash
# Compares the kernel's crates, compiled straight to ARM64, with Rattle's own build for x86-64 and with the route through C on ARM64.
#   test.sh             some minutes: the encoder, the comparisons on ../arm/tests, the Pi image of ../pi/loop, and faults to notice
#   test.sh FOLDER      the interpreter also runs on every FOLDER/progs.* that ../reference/modules.c wrote
#   test.sh --screen    instead: the four images of ../pi/screen, of which the one with USB gets its clicks and keys at a third of the pace
# It needs rattle/build/rattle and antt, gcc-aarch64-linux-gnu, qemu-user and qemu-system-aarch64. Nothing here is a proof.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/..
t=$k/arm/tests
work=$(mktemp -d)
machine=
trap '[ -z "$machine" ] || kill "$machine" 2> /dev/null || true; rm -rf "$work"' EXIT
fail() { echo "FAIL: $1"; exit 1; }
# Both are kept between the parts, since they take a while to make.
export ANTT_CACHE_DIR=${ANTT_CACHE_DIR:-$work/cache} LISTING=${LISTING:-$work/listing}
tool=${CROSS:-aarch64-linux-gnu-}
flags="$(cat "$k/arm/flags") -mcpu=cortex-a53 -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -static"

# A copy of the compiler, for a change to it.
copy() {
    mkdir -p "$1"
    cp -r "$here/src" "$1/src"
    sed "s|\"\.\./\.\./|\"$k/../|" "$here/antt-project.json" > "$1/antt-project.json"
}

if [ "${1:-}" = --screen ]; then
    screen=$k/pi/screen
    # drive.py waits a fixed time after each click and key of QEMU's USB mouse and keyboard. Here it waits three times as long.
    # Twice would do, but then the last picture is taken just as the bar's clock turns to the next minute.
    sed '/elif word == "qkey"/,$ { /^ *time\.sleep(0\.2/ s/time\.sleep(/time.sleep(3 * (/; /3 \* (/ s/$/)/; /m\.ask("mouse_/ s/time\.sleep(/time.sleep(3 * / }' \
        "$screen/drive.py" > "$work/drive.py"
    [ "$(diff "$screen/drive.py" "$work/drive.py" | grep -c '^>')" = 7 ] || fail "drive.py isn't as this script expects"
    chmod +x "$work/drive.py"
    sed "s|^here=.*|here='$screen'|; s|\"\$here/drive.py\"|'$work/drive.py'|" "$screen/test.sh" > "$work/screen.sh"
    mkdir "$work/images"
    WORK=$work/images ROUTE=direct bash "$work/screen.sh"
    exit
fi

echo "== the encoder"
"$here/forms.py" check "$work/checks"

echo "== the compiler, and C"
text=text="$t/text.rt"
nine=gate,clamp,registry,memory,bridge
words=("$text" words_lib="$t/words_lib.rt,words,text")
more=("$text" more_lib="$here/tests/more_lib.rt,text")
crates=("$text" crates_lib="$t/crates_lib.rt,$nine,text")
modules=("$text" modules_lib="$t/modules_lib.rt,memory,steps,machine,text")
compile() { python3 "$here/compile.py" "$@"; }
run() { qemu-aarch64 -cpu cortex-a53 "$@"; }
# link NAME MAIN CRATES: a program whose main includes CRATES.c, which here is the header of the compiler.
link() {
    mkdir -p "$work/$1/inc"
    echo '#include "direct.h"' > "$work/$1/inc/$3.c"
    "${tool}gcc" $flags -I"$work/$1/inc" -I"$work/$1" -I"$k/arm" -I"$t" "$2" "$here/direct.S" "$work/$1/image.S" -o "$work/$1.direct"
}
compile "$work/words" words_lib::run -- "${words[@]}"
compile "$work/crates" crates_lib::clamps crates_lib::bridges crates_lib::tables -- "${crates[@]}"
compile "$work/modules" modules_lib::run -- "${modules[@]}"
copy "$work/core"
sed -i 's/^pieces = .*/pieces = []/; /^from Arm64\.Float32/d' "$work/core/src/Pieces.antt"
grep -q '^pieces = \[\]$' "$work/core/src/Pieces.antt" || fail "src/Pieces.antt isn't as this script expects"
ARM64_COMPILER=$work/core compile "$work/clamps" crates_lib::clamps -- "${crates[@]}"
ARM64_COMPILER=$work/core compile "$work/more" more_lib::run -- "${more[@]}"
link more "$here/tests/more_main.c" more
link words "$t/words_main.c" words
link crates "$t/crates_main.c" crates
link modules "$t/modules_main.c" modules
link clamps "$here/tests/clamps_main.c" crates
for name in words crates modules; do
    roots="--root ${name}_lib::run"
    [ $name != crates ] || roots="--root crates_lib::clamps --root crates_lib::bridges --root crates_lib::tables"
    mkdir "$work/$name/c"
    python3 "$k/arm/mir2c.py" --out "$work/$name/c/$name.c" $roots "$work/$name"/mir/*.mir > /dev/null
    "${tool}gcc" $flags -I"$k/arm" -I"$work/$name/c" "$t/${name}_main.c" -o "$work/$name.c"
done
below=(memory="$k/memory/src/lib.rt" words="$k/words/src/lib.rt")
"$t/native.sh" "$work/words.rattle" "$t/words_main.rt" "${below[1]}" "${words[@]}"
"$t/native.sh" "$work/modules.rattle" "$t/modules_main.rt" "${below[@]}" steps="$k/steps/src/lib.rt,memory,words" \
    machine="$k/machine/src/lib.rt,memory,words,steps" "${modules[@]}"
"$t/native.sh" "$work/crates.rattle" "$t/crates_main.rt" gate="$k/gate/src/lib.rt" clamp="$k/clamp/src/lib.rt" \
    registry="$k/registry/src/lib.rt,gate,clamp" "${below[0]}" bridge="$k/bridge/src/lib.rt,memory" "${crates[@]}"
"$t/native.sh" "$work/more.rattle" "$here/tests/more_main.rt" "${more[@]}"
"$t/native.sh" "$work/clamps.rattle" "$k/reference/clamps.rt" clamp="$k/clamp/src/lib.rt"

echo "== what they print"
"$work/clamps.rattle" > "$work/clamps.txt"
run "$work/clamps.direct" | cmp - "$work/clamps.txt"
echo "clamp, with the core alone: $(wc -l < "$work/clamps.txt") lines, the same"
"$work/more.rattle" > "$work/more.txt"
run "$work/more.direct" | cmp - "$work/more.txt"
echo "what the kernel doesn't use, with the core alone: $(wc -l < "$work/more.txt") lines, the same"
for name in words crates; do
    "$work/$name.rattle" > "$work/$name.txt"
    start=$(date +%s%N); run "$work/$name.c" > "$work/$name.c.txt"
    middle=$(date +%s%N); run "$work/$name.direct" > "$work/$name.direct.txt"
    end=$(date +%s%N)
    cmp "$work/$name.txt" "$work/$name.c.txt"
    cmp "$work/$name.txt" "$work/$name.direct.txt"
    echo "$name: $(wc -l < "$work/$name.txt") lines, the same; $(((middle - start) / 1000000)) ms through C, $(((end - middle) / 1000000)) ms direct"
done
runs=0 tapes=0 other=0 slow=0 fast=0
for tape in "$t/edges.tape" ${1:+"$1"/progs.*}; do
    python3 "$t/tape_ok.py" "$tape" || { echo "skipped, since it is cut short: $tape"; continue; }
    "$work/modules.rattle" "$tape" > "$work/modules.txt"
    start=$(date +%s%N); run "$work/modules.c" "$tape" > "$work/modules.c.txt"
    middle=$(date +%s%N); run "$work/modules.direct" "$tape" > "$work/modules.direct.txt"
    end=$(date +%s%N)
    fast=$((fast + middle - start)) slow=$((slow + end - middle))
    # ARM64 makes another NaN than x86-64, and MIR allows both: ../arm/README.md. So what counts is that C on ARM64 prints the same.
    cmp "$work/modules.c.txt" "$work/modules.direct.txt"
    other=$((other + $(diff "$work/modules.txt" "$work/modules.direct.txt" | grep -c '^>' || true)))
    runs=$((runs + $(wc -l < "$work/modules.txt"))) tapes=$((tapes + 1))
    [ "$tapes" != 1 ] || [ "$other" = 0 ] || fail "edges.tape has no such NaN, and yet the answers differ"
done
echo "interpreter: $runs runs in $tapes files, all as through C on ARM64; $other differ from x86-64, by their NaN; $((fast / 1000000)) ms through C, $((slow / 1000000)) ms direct"

echo "== faults, which have to be noticed"
copy "$work/fault"
sed -i '/^on_registers remainder/ s/, Apply Sub X0 X0 X2 \]/ ]/' "$work/fault/src/Core/Words.antt"
! cmp -s "$here/src/Core/Words.antt" "$work/fault/src/Core/Words.antt" || fail "src/Core/Words.antt isn't as this script expects"
ARM64_COMPILER=$work/fault compile "$work/wrong" words_lib::run -- "${words[@]}" > /dev/null
link wrong "$t/words_main.c" words
if run "$work/wrong.direct" 2> /dev/null | cmp -s - "$work/words.txt"; then fail "a wrong translation went unnoticed"; fi
echo "a remainder without its last step: noticed"
sed -i 's/0x1E20_3800/0x1E20_2800/' "$work/fault/src/Float32/Instructions.antt"
if ARM64_COMPILER=$work/fault "$here/forms.py" check "$work/checks" > "$work/log" 2>&1; then fail "a wrong encoding went unnoticed"; fi
echo "a wrong encoding: $(grep -m 1 ' in the assembler' "$work/log")"
refuse() {
    if "$@" 2> "$work/log" > /dev/null; then fail "the compiler took what it should refuse"; fi
    grep -A 1 -m 1 'has what' "$work/log" | cut -c 1-150
}
ARM64_COMPILER=$work/core refuse compile "$work/no" words_lib::run -- "${words[@]}"
refuse compile "$work/no" core::sync

echo "== the image for the Pi, of ../pi/loop"
# boot NAME: runs it until its last line, or for 60 seconds, and compares what it said.
boot() {
    local start=$(date +%s%N)
    timeout 60 qemu-system-aarch64 -M raspi3b -kernel "$work/$1/kernel8.img" -display none -monitor none \
        -serial null -serial "file:$work/$1/log" 2> /dev/null &
    machine=$!
    until grep -q '^PASS\|^FAIL\|^FAULT\|^EXCEPTION' "$work/$1/log" 2> /dev/null; do
        kill -0 $machine 2> /dev/null || fail "$1: the image never came to its end"
        sleep 0.1
    done
    echo "$1: $(((($(date +%s%N) - start)) / 1000000)) ms until its last line, $(stat -c %s "$work/$1/kernel8.img") bytes"
    kill $machine; wait $machine 2> /dev/null || true
    machine=
    tr -d '\r' < "$work/$1/log" > "$work/$1/text"
    { printf '\nBooted at EL1\n'; cat "$k/pi/loop/expected.txt"; echo PASS; } | cmp - "$work/$1/text"
}
"$k/pi/loop/build.sh" "$work/loop.c"
boot loop.c
ROUTE=direct "$k/pi/loop/build.sh" "$work/loop"
boot loop
echo "the serial line has exactly the text of expected.txt"
# The same with SCTLR_EL1.A set, so that the processor faults at any address that isn't a multiple of what it loads or stores.
sed 's/0x30d00800/0x30d00802/' "$k/pi/rattle/start.S" > "$work/start.S"
! cmp -s "$k/pi/rattle/start.S" "$work/start.S" || fail "start.S isn't as this script expects"
sed "s|^here=.*|here='$k/pi/loop'|; s|\"\$here/../rattle/start.S\"|'$work/start.S'|" "$k/pi/loop/build.sh" > "$work/strict.sh"
ROUTE=direct bash "$work/strict.sh" "$work/strict" > /dev/null
boot strict
echo "and so when the processor checks every address"
"$here/forms.py" count "$work/loop/direct" > "$work/forms"
grep -v '^ ' "$work/forms"
echo PASS
