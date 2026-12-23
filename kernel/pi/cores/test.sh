#!/bin/bash
# Boots the image on four cores in QEMU's Pi 3B and compares what it sends down the serial line with expected.txt. Then it boots
# three images that have to be noticed: one whose translated C was changed, one whose writers leave the lock out, and one that is
# made to fault. Last, the same queue runs between threads of this computer, and of ARM64 in qemu-aarch64.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/../..
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# boot NAME LAST-LINE: runs it until that line, or for 60 seconds. The mini UART is QEMU's second one.
boot() {
    timeout 60 qemu-system-aarch64 -M raspi3b -smp 4 -kernel "$work/$1/kernel8.img" -display none -monitor none \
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
cmp "$here/expected.txt" "$work/good/text"
echo "== good: the serial line has exactly the expected text"; cat "$work/good/text"

# A translation in which a full ring takes one more entry, where the proven source says 512.
CHANGE='/^core_option_Option_of_u32 queue_put(.*)$/,/^}/ s/l6 >= ((uint32_t)512ull)/l6 >= ((uint32_t)513ull)/' "$here/build.sh" "$work/changed"
! cmp -s "$work/good/kernel.c" "$work/changed/kernel.c"
boot changed '^FAIL'
grep -q '^WRONG: a ring takes 512 entries' "$work/changed/text"
echo "== changed: noticed"; grep -n 'WRONG\|FAIL' "$work/changed/text"

# The glue without its lock: three cores are the writer at once, which the proof doesn't cover. The proven code is unchanged.
# Which entries are lost differs from run to run. Now and then the counters end up so far apart that the writers wait for ever, so
# no `PASS` within 20 seconds counts as noticed too.
"$here/build.sh" "$work/unlocked" -DTEST_NO_LOCK
timeout 20 qemu-system-aarch64 -M raspi3b -smp 4 -kernel "$work/unlocked/kernel8.img" -display none -monitor none \
    -serial null -serial "file:$work/unlocked/log" 2> /dev/null &
machine=$!
until grep -q '^FAIL\|^PASS' "$work/unlocked/log" 2>/dev/null || ! kill -0 $machine 2>/dev/null; do sleep 0.1; done
kill $machine 2>/dev/null || true; wait $machine 2>/dev/null || true
tr -d '\r' < "$work/unlocked/log" > "$work/unlocked/text"
grep -q '^Core 1 puts and core 2 takes, without a lock: 100000 taken, 0 out of order' "$work/unlocked/text"
! grep -q '^PASS' "$work/unlocked/text"
echo "== unlocked: noticed"; grep -n 'WITHOUT\|WRONG\|FAIL' "$work/unlocked/text" || echo "it never ended"

"$here/build.sh" "$work/fault" -DTEST_FAULT
boot fault '^FAULT'
echo "== fault: the translated code stopped"; tail -2 "$work/fault/text"

"$k/queue/stress.sh"
echo PASS
