#!/bin/bash
# Boots the image in QEMU's Pi 3B and compares what it sends down the serial line with expected.txt. Then it boots two images that have to
# be noticed: one whose translated C was changed, and one that is made to fault.
# expected.txt itself is checked first: it has to be what tied.rt prints when Rattle's own compiler builds it for this computer, and the
# same as ../../reference/whole.txt, which the loop's own run test prints.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/../..
t=$k/arm/tests
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

"$t/native.sh" "$work/tied" "$here/tied_main.rt" gate="$k/gate/src/lib.rt" clamp="$k/clamp/src/lib.rt" \
    registry="$k/registry/src/lib.rt,gate,clamp" memory="$k/memory/src/lib.rt" bridge="$k/bridge/src/lib.rt,memory" \
    words="$k/words/src/lib.rt" \
    steps="$k/steps/src/lib.rt,memory,words" machine="$k/machine/src/lib.rt,memory,words,steps" route="$k/route/src/lib.rt,gate,clamp,registry" \
    call="$k/call/src/lib.rt,clamp,gate,machine,registry,route" \
    whole="$k/whole/src/lib.rt,bridge,call,clamp,gate,machine,memory,registry,route,steps" text="$t/text.rt" \
    tied="$here/tied.rt,bridge,gate,clamp,registry,memory,steps,machine,route,whole,text"
"$work/tied" | cmp - "$here/expected.txt"
cmp "$here/expected.txt" "$k/reference/whole.txt"
echo "== expected.txt is what Rattle's own build of tied.rt prints, and what the loop's run test prints"

# boot NAME LAST-LINE: runs it until that line, or for 30 seconds. The mini UART is QEMU's second one.
boot() {
    timeout 30 qemu-system-aarch64 -M raspi3b -kernel "$work/$1/kernel8.img" -display none -monitor none \
        -serial null -serial "file:$work/$1/log" 2> /dev/null &
    local machine=$!
    until grep -q "$2" "$work/$1/log" 2>/dev/null; do
        kill -0 $machine 2>/dev/null || { echo "$1: never printed $2"; cat "$work/$1/log"; exit 1; }
        sleep 0.1
    done
    kill $machine; wait $machine 2>/dev/null || true
    tr -d '\r' < "$work/$1/log" > "$work/$1/text"
}

"$here/build.sh" "$work/good"
boot good '^PASS'
{ printf '\nBooted at EL1\n'; cat "$here/expected.txt"; echo PASS; } | cmp - "$work/good/text"
echo "== good: the serial line has exactly the expected text"; cat "$work/good/text"

# A translation in which calls may nest only 20 deep, where the proven source says 32.
CHANGE='/^static uint8_t clamp_enter(.*)$/,/^}/ s/l3 < ((uint32_t)32ull)/l3 < ((uint32_t)20ull)/' "$here/build.sh" "$work/changed"
! cmp -s "$work/good/kernel.c" "$work/changed/kernel.c"
boot changed '^FAIL'
grep -q '^A and B call each other without end: Stopped TooDeep, at most 21 activations' "$work/changed/text"
echo "== changed: noticed"; grep -n 'without end\|FAIL' "$work/changed/text"

"$here/build.sh" "$work/fault" -DTEST_FAULT
boot fault '^FAULT'
echo "== fault: the translated code stopped"; tail -2 "$work/fault/text"
echo PASS
