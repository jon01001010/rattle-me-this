#!/bin/bash
# Boots the kernel in QEMU's Pi 3B, then two broken ones, which have to be noticed.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# boot NAME LAST-LINE: runs it until that line, or for 20 seconds. The mini UART is QEMU's second one.
boot() {
    timeout 20 qemu-system-aarch64 -M raspi3b -kernel "$work/$1/kernel8.img" -display none -monitor none \
        -serial null -serial "file:$work/$1/log" &
    local machine=$!
    until grep -q "$2" "$work/$1/log" 2>/dev/null; do
        kill -0 $machine 2>/dev/null || { echo "$1: never printed $2"; cat "$work/$1/log"; exit 1; }
        sleep 0.1
    done
    kill $machine; wait $machine 2>/dev/null || true
    echo "== $1: as expected"; tr -d '\r' < "$work/$1/log"
}

"$here/build.sh" "$work/good"
boot good '^PASS'

"$here/build.sh" "$work/fault" -DTEST_FAULT
boot fault '^EXCEPTION 4: ESR f2000007'

# A gate that lets the system reach every domain.
mkdir "$work/changed"
sed 's/if (d == sys) return fdom == sys;/if (d == sys) return 1;/' "$here/../reference/gate_core.h" > "$work/changed/gate_core.h"
! cmp -s "$here/../reference/gate_core.h" "$work/changed/gate_core.h"
"$here/build.sh" "$work/bad-gate" -I"$work/changed"
boot bad-gate '^FAIL'
