#!/bin/bash
# Boots four images in QEMU's Pi 3B and checks what they show:
#   gfx      NEos's gfx_demo module draws. Its picture is always the same, so its sum is checked against the one kept here.
#   desktop  NEos's desktop with its windows. The clock moves, so no sum is kept: the modules' calls must all finish, the picture
#            must have much in it, and the screen must show exactly what the modules drew.
#   live     The same desktop, pumped in a loop as NEos's kernel pumps it, and driven over the serial line (scripts/tour.steps): the
#            clock moves on, the pointer shows and moves, a click gives the focus, a drag moves a window, an icon opens its
#            window, typed lines are answered by the terminal module, the wheel scrolls.
#   usb      The same with NEos's USB driver module and QEMU's USB keyboard and mouse (scripts/usb.steps): the module finds both
#            through the Pi's controller, no register is refused, a click gives the focus, a typed line is answered.
# In all, the sum that the image prints of what it shows must be the sum of the last screenshot.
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
# Builds scripts/$1.txt, drives it with scripts/$2.steps, and checks what is the same for both driven images.
drive() {
    "$here/build.sh" "$work/$1" "$here/scripts/$1.txt"
    "$here/drive.py" "$work/$1/kernel8.img" "$here/scripts/$2.steps" --log "$work/$1.log" --shots "$work/$1.shots" ${3:-} > "$work/$1.shot" \
        || fail "$1: a step did not finish (see $work/$1.shot and $work/$1.log)"
    tr -d "\r" < "$work/$1.log" > "$work/$1.txt"
    log=$work/$1.txt
    if grep -q "DID NOT FINISH\|LOAD REFUSED\|did not finish\|^EXCEPTION\|^FAULT\|^ABORT\|not understood" "$log"; then fail "$1: a call did not finish (see $log)"; fi
    grep -q "^SCRIPT DONE" "$log" || fail "$1: the image did not come to its end"
    printed=$(sed -n 's/^screen: sum \([0-9a-f]*\),.*/\1/p' "$log")
    seen=$(tail -1 "$work/$1.shot" | sed -n 's/^shot .* sum \([0-9a-f]*\)$/\1/p')
    [ -n "$printed" ] && [ "$printed" = "$seen" ] || fail "$1: the image's screen has sum '$printed', the last screenshot has sum '$seen'"
}
# check FOLDER PYTHON MESSAGE: the Python has `shot(name)`, a picture of the folder, and a few questions about pictures.
check() {
    python3 - "$1" <<EOF || fail "$3"
import sys
from PIL import Image
def shot(name): return Image.open(sys.argv[1] + "/" + name + ".png").convert("RGB")
def differ(a, b, box): return shot(a).crop(box).tobytes() != shot(b).crop(box).tobytes()
def white(name, x, y): return shot(name).getpixel((x, y)) == (255, 255, 255)
def blue(name, x, y):
    r, g, b = shot(name).getpixel((x, y))
    return b > r + 60
$2
EOF
}
# after LINE: the line after the first line that is LINE.
after() { grep -A1 -m1 -x -- "$1" "$log" | tail -1; }

drive live tour
shots=$work/live.shots
clock_box="(757, 60, 1008, 200)"
check "$shots" "assert differ('10_clock_a', '10_clock_b', $clock_box)" "live: the clock did not move on between two pictures three seconds apart"
# The pointer's shape is the pointer module's: its third row is black, white, black, from the pointer's place on.
check "$shots" "assert not white('10_clock_b', 301, 302) and white('11_pointer', 301, 302) and white('11_pointer_moved', 641, 422) and not white('11_pointer_moved', 301, 302)" \
    "live: the pointer is not where the mouse reports put it"
check "$shots" "assert not blue('11_pointer_moved', 150, 745) and blue('12_bar_clock_focused', 150, 745) and differ('11_pointer_moved', '12_bar_clock_focused', $clock_box)" \
    "live: a click on the bar's clock button did not give the clock the focus"
[ "$(grep "^footer todo [xy] = " "$log" | tr "\n" " ")" = "footer todo x = 133 footer todo y = 473 footer todo x = 253 footer todo y = 369 " ] \
    || fail "live: dragging todo's title by 120, -104 did not move the window by that"
[ "$(grep "^footer calc open = " "$log" | tr "\n" " ")" = "footer calc open = 0 footer calc open = 1 " ] || fail "live: a click on the calc icon did not open calc"
check "$shots" "assert differ('13_todo_dragged', '14_calc_opened_6x7', (200, 165, 500, 265))" "live: no calc window was drawn"
[ "$(after "| help")" = "| commands (help modules, help calls: more):" ] || fail "live: the terminal did not answer the typed line help"
[ "$(after "| count")" = "| 29" ] || fail "live: the terminal did not answer the typed line count with 29, the modules that are loaded"
check "$shots" "assert differ('17_terminal_count', '18_terminal_wheel', (133, 60, 745, 460))" "live: the wheel did not scroll the terminal"
check "$shots" "assert differ('18_terminal_wheel', '19_two_closed', $clock_box)" "live: the clock's x did not close it"
echo "PASS live: the clock ticks; the pointer, a click, a drag, an icon, typed lines and the wheel do what they do in NEos (screen sum $printed)"

drive usb usb --usb
shots=$work/usb.shots
grep -q "^\[usb\] keyboard found" "$log" && grep -q "^\[usb\] mouse found" "$log" || fail "usb: NEos's USB module did not find the keyboard and the mouse"
grep -q "copies to and from the transfer area, 0 refused" "$log" || fail "usb: a register, a transfer or a firmware request of the USB module was refused"
check "$shots" "assert not white('20_usb_before', 301, 302) and white('21_usb_pointer', 301, 302)" "usb: the pointer did not follow the USB mouse"
check "$shots" "assert not blue('21_usb_pointer', 150, 745) and blue('22_usb_clock_focused', 150, 745)" "usb: a click of the USB mouse did not give the clock the focus"
[ "$(after "| count")" = "| 30" ] || fail "usb: the terminal did not answer the line typed on the USB keyboard with 30, the modules that are loaded"
check "$shots" "assert differ('23_usb_typed_count', '24_usb_calc', (200, 165, 500, 265))" "usb: no calc window was drawn"
echo "PASS usb: NEos's driver module found QEMU's USB keyboard and mouse, and a click and a typed line arrived (screen sum $printed)"
echo "PASS"
