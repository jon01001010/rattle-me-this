#!/bin/bash
# Compares the queue with NEos's own on one core, and then runs it between threads: the Rattle source through C, on this computer and
# on ARM64 in qemu-aarch64. Nothing here is a proof.
# It needs rattle/build/rattle, python3, gcc, aarch64-linux-gnu-gcc and qemu-aarch64.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
arm=$here/../arm
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
flags=$(cat "$arm/flags")

# NEos's qpush and qpop, copied unchanged into ../reference/queues.c, against Rattle's own build of this crate.
cc -O2 "$here/../reference/queues.c" -o "$work/queues.neos"
"$arm/tests/native.sh" "$work/queues.rattle" "$here/../reference/queues.rt" queue="$here/src/lib.rt"
"$work/queues.neos" > "$work/queues.txt"
"$work/queues.rattle" | cmp - "$work/queues.txt"
echo "== one core, the same as NEos's qpush and qpop: $(tail -1 "$work/queues.txt")"

"$arm/mir.sh" "$work/mir" queue="$here/src/lib.rt" > /dev/null
python3 "$arm/mir2c.py" --out "$work/queue.c" --root queue::put --root queue::take --root queue::count "$work"/mir/*.mir
gcc $flags -pthread -I"$arm" -I"$work" "$here/stress.c" -o "$work/stress.x86"
aarch64-linux-gnu-gcc $flags -mcpu=cortex-a53 -mno-outline-atomics -mfix-cortex-a53-835769 -mfix-cortex-a53-843419 -static -pthread \
    -I"$arm" -I"$work" "$here/stress.c" -o "$work/stress.arm"
echo "== threads on x86-64"; "$work/stress.x86" 5000000
echo "== threads on ARM64, in qemu-aarch64"; qemu-aarch64 -cpu cortex-a53 "$work/stress.arm" 500000

# The same under gcc's thread sanitizer, if it is installed: it reports any two accesses that the loads and stores don't order.
if gcc $flags -fsanitize=thread -pthread -I"$arm" -I"$work" "$here/stress.c" -o "$work/stress.tsan" 2> /dev/null; then
    echo "== threads on x86-64, under the thread sanitizer"; "$work/stress.tsan" 200000
else
    echo "== no thread sanitizer here: skipped"
fi

# A translation in which a full ring takes one more entry has to be noticed.
mkdir "$work/changed"
sed '/^core_option_Option_of_u32 queue_put(.*)$/,/^}/ s/l6 >= ((uint32_t)512ull)/l6 >= ((uint32_t)513ull)/' "$work/queue.c" > "$work/changed/queue.c"
! cmp -s "$work/queue.c" "$work/changed/queue.c"
gcc $flags -pthread -I"$arm" -I"$work/changed" "$here/stress.c" -o "$work/stress.changed"
if "$work/stress.changed" 5000000 > "$work/changed.txt" 2> /dev/null; then echo "the changed one passed"; exit 1; fi
echo "== changed: noticed"; grep WRONG "$work/changed.txt"
echo "PASS (threads)"
