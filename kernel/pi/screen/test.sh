#!/bin/bash
# Boots two images in QEMU's Pi 3B and checks what they show:
#   gfx      NEos's gfx_demo module draws. Its picture is always the same, so its sum is checked against the one kept here.
#   desktop  NEos's desktop with its windows. The clock moves, so no sum is kept: the modules' calls must all finish, the picture
#            must have much in it, and the screen must show exactly what the modules drew.
# In both, the sum that the image prints of its canvas must be the sum of the screenshot.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
work=${WORK:-$(mktemp -d)}
gfx_sum=04f4b57d
fail() { echo "FAIL: $1"; exit 1; }

run() {
    "$here/build.sh" "$work/$1" "$here/scripts/$1.txt"
    "$here/shot.py" "$work/$1/kernel8.img" "$work/$1.png" --until "SCRIPT DONE" --timeout 240 --log "$work/$1.log" > "$work/$1.shot" \
        || fail "$1: the serial line never said SCRIPT DONE (see $work/$1.log)"
    tr -d "\r" < "$work/$1.log" > "$work/$1.txt"
    log=$work/$1.txt
    if grep -q "DID NOT FINISH\|LOAD REFUSED\|did not finish\|^EXCEPTION\|^FAULT\|^ABORT" "$log"; then fail "$1: a call did not finish (see $log)"; fi
    printed=$(sed -n 's/^picture: .* sum \([0-9a-f]*\)$/\1/p' "$log")
    seen=$(sed -n 's/^screenshot: .* sum \([0-9a-f]*\)$/\1/p' "$work/$1.shot")
    [ -n "$printed" ] && [ "$printed" = "$seen" ] || fail "$1: the image drew sum '$printed', the screenshot has sum '$seen'"
    varied=$(sed -n 's/^screenshot: \([0-9]*\) pixels.*/\1/p' "$work/$1.shot")
}

run gfx
grep -q "^call paint: done" "$work/gfx.txt" || fail "gfx: paint did not finish"
[ "$printed" = "$gfx_sum" ] || fail "gfx: the picture's sum is $printed, and $gfx_sum is expected"
echo "PASS gfx: paint finished, the picture is the expected one ($printed)"

run desktop
[ "$(grep -c "^call desktop_pump: done" "$work/desktop.txt")" = 4 ] || fail "desktop: desktop_pump did not finish four times"
[ "$varied" -gt 100000 ] || fail "desktop: the picture is nearly blank ($varied pixels differ from the first)"
grep -q "^  host_draw_str " "$work/desktop.txt" || fail "desktop: no module drew any text"
echo "PASS desktop: every call finished, the screen shows what the modules drew (sum $printed, $varied pixels differ from the first)"
echo "PASS"
