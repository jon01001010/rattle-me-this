#!/bin/bash
# Boots the image in QEMU's Pi 3B and compares what it sends down the serial line with expected.txt. Then it boots two images that have to
# be noticed: one whose translated C was changed, and one that is made to fault.
# expected.txt itself is checked first: it has to be what demo.rt prints when Rattle's own compiler builds it for this computer.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/../..
t=$k/arm/tests
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

"$t/native.sh" "$work/demo" "$here/demo_main.rt" gate="$k/gate/src/lib.rt" clamp="$k/clamp/src/lib.rt" \
    registry="$k/registry/src/lib.rt,gate,clamp" memory="$k/memory/src/lib.rt" words="$k/words/src/lib.rt" \
    steps="$k/steps/src/lib.rt,memory,words" machine="$k/machine/src/lib.rt,memory,words,steps" route="$k/route/src/lib.rt,gate,clamp,registry" \
    text="$t/text.rt" demo="$here/demo.rt,gate,clamp,registry,memory,steps,machine,route,text"
"$work/demo" | cmp - "$here/expected.txt"
echo "== expected.txt is what Rattle's own build of demo.rt prints"

# boot NAME LAST-LINE: runs it until that line, or for 20 seconds. The mini UART is QEMU's second one.
boot() {
    timeout 20 qemu-system-aarch64 -M raspi3b -kernel "$work/$1/kernel8.img" -display none -monitor none \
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

# A translation in which anybody can do what only the person may: `trust` no longer looks at who asks.
CHANGE='/^static uint8_t route_trust(.*)$/,/^}/ s/l5 = (uint8_t)!l3;/l5 = 0;/' "$here/build.sh" "$work/changed"
! cmp -s "$work/good/kernel.c" "$work/changed/kernel.c"
boot changed '^FAIL'
grep -q '^a module trusts asks: yes$' "$work/changed/text"
echo "== changed: noticed"; grep -n 'trusts\|FAIL' "$work/changed/text"

"$here/build.sh" "$work/fault" -DTEST_FAULT
boot fault '^FAULT'
echo "== fault: the translated code stopped"; tail -2 "$work/fault/text"
echo PASS
