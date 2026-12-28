#!/bin/bash
# Boots images in QEMU's Pi 3B and checks what they show. test.sh PART... does only those parts; they can run at the same time.
#   gfx      NEos's gfx_demo module draws. Its picture is always the same, so its sum is checked against the one kept here.
#   desktop  NEos's desktop with its windows. The clock moves, so no sum is kept: the modules' calls must all finish, the picture
#            must have much in it, and the screen must show exactly what the modules drew.
#   live     The same desktop, pumped in a loop as NEos's kernel pumps it, and driven over the serial line (scripts/tour.steps): the
#            clock moves on, the pointer shows and moves, a click gives the focus, a drag moves a window, an icon opens its
#            window, typed lines are answered by the terminal module, the wheel scrolls.
#   usb      The same with NEos's USB driver module and QEMU's USB keyboard and mouse (scripts/usb.steps): the module finds both
#            through the Pi's controller, no register is refused, a click gives the focus, a typed line is answered.
#   ide      The first of these with NEos's IDE and loader module, and room for two modules more than it starts with (scripts/ide.steps):
#            a program typed in the IDE runs in a window of its own, a second RUN replaces it, one more module than there is room for
#            is refused, STOP gives back all that it took, a wrong program and a module the system keeps are refused with NEos's
#            words, SAVE keeps it in memory, and it opens again.
#   card     The kernel itself, scripts/card.txt, which has no modules: it reads them from an SD card (mkcard.sh). The tour of `live` must
#   look     What modules may read of the SD card (host_card_list, host_card_read, host_block_read), folders in folders and long names too.
#   nb64     The words of 64 bits (NEos's nb64): NEos's own test module for them, called with numbers that Python works out. All must answer right.
#            come out the same, a broken file on the card is named and left out, and without a card the screen says why.
# In all, the sum that the image prints of what it shows must be the sum of the last screenshot.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
work=${WORK:-$(mktemp -d)}
gfx_sum=04f4b57d
parts=" ${*:-gfx desktop live usb ide card nb64 look} "
wants() { [[ $parts == *" $1 "* ]]; }
fail() { echo "FAIL: $1"; exit 1; }

run() {
    "$here/build.sh" "$work/$1" "$here/scripts/$1.txt" ${KERNEL_FLAGS:-}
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

# Builds scripts/$1.txt, drives it with scripts/$2.steps, and checks what is the same for both driven images.
drive() {
    "$here/build.sh" "$work/$1" "$here/scripts/$1.txt" ${flags:-} ${KERNEL_FLAGS:-}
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

# What the tour (scripts/tour.steps) must have shown.
toured() {
shots=$work/$1.shots
clock_box="(757, 60, 1008, 200)"
check "$shots" "assert differ('10_clock_a', '10_clock_b', $clock_box)" "$1: the clock did not move on between two pictures three seconds apart"
# The pointer's shape is the pointer module's: its third row is black, white, black, from the pointer's place on.
check "$shots" "assert not white('10_clock_b', 301, 302) and white('11_pointer', 301, 302) and white('11_pointer_moved', 641, 422) and not white('11_pointer_moved', 301, 302)" \
    "$1: the pointer is not where the mouse reports put it"
check "$shots" "assert not blue('11_pointer_moved', 150, 745) and blue('12_bar_clock_focused', 150, 745) and differ('11_pointer_moved', '12_bar_clock_focused', $clock_box)" \
    "$1: a click on the bar's clock button did not give the clock the focus"
[ "$(grep "^footer todo [xy] = " "$log" | tr "\n" " ")" = "footer todo x = 133 footer todo y = 473 footer todo x = 253 footer todo y = 369 " ] \
    || fail "$1: dragging todo's title by 120, -104 did not move the window by that"
[ "$(grep "^footer calc open = " "$log" | tr "\n" " ")" = "footer calc open = 0 footer calc open = 1 " ] || fail "$1: a click on the calc icon did not open calc"
check "$shots" "assert differ('13_todo_dragged', '14_calc_opened_6x7', (200, 165, 500, 265))" "$1: no calc window was drawn"
[ "$(after "| help")" = "| commands (help modules, help calls: more):" ] || fail "$1: the terminal did not answer the typed line help"
[ "$(after "| count")" = "| 29" ] || fail "$1: the terminal did not answer the typed line count with 29, the modules that are loaded"
check "$shots" "assert differ('17_terminal_count', '18_terminal_wheel', (133, 60, 745, 460))" "$1: the wheel did not scroll the terminal"
check "$shots" "assert differ('18_terminal_wheel', '19_two_closed', $clock_box)" "$1: the clock's x did not close it"
}

if wants gfx; then
run gfx
grep -q "^call paint: done" "$work/gfx.txt" || fail "gfx: paint did not finish"
[ "$printed" = "$gfx_sum" ] || fail "gfx: the picture's sum is $printed, and $gfx_sum is expected"
echo "PASS gfx: paint finished, the picture is the expected one ($printed)"

fi; if wants desktop; then
run desktop
[ "$(grep -c "^call desktop_pump: done" "$work/desktop.txt")" = 4 ] || fail "desktop: desktop_pump did not finish four times"
[ "$varied" -gt 100000 ] || fail "desktop: the picture is nearly blank ($varied pixels differ from the first)"
grep -q "^  host_draw_str " "$work/desktop.txt" || fail "desktop: no module drew any text"
echo "PASS desktop: every call finished, the screen shows what the modules drew (sum $printed, $varied pixels differ from the first)"
fi; if wants live; then
drive live tour
toured live
echo "PASS live: the clock ticks; the pointer, a click, a drag, an icon, typed lines and the wheel do what they do in NEos (screen sum $printed)"

fi; if wants nb64; then
drive nb64 nb64
grep -q "^\[module nb64go\] 0$" "$log" || fail "nb64: NEos's test module for the words of 64 bits did not answer as Python works out ($(grep "^\[module nb64go\]" "$log"))"
echo "PASS nb64: $(python3 "$here/../../words/pairs/make_go.py" /dev/null small | cut -d, -f1) of the words of 64 bits, in NEos's own test module, answer as worked out"

fi; if wants usb; then
drive usb usb --usb
shots=$work/usb.shots
grep -q "^\[usb\] keyboard found" "$log" && grep -q "^\[usb\] mouse found" "$log" || fail "usb: NEos's USB module did not find the keyboard and the mouse"
grep -q "copies to and from the transfer area, 0 refused" "$log" || fail "usb: a register, a transfer or a firmware request of the USB module was refused"
check "$shots" "assert not white('20_usb_before', 301, 302) and white('21_usb_pointer', 301, 302)" "usb: the pointer did not follow the USB mouse"
check "$shots" "assert not blue('21_usb_pointer', 150, 745) and blue('22_usb_clock_focused', 150, 745)" "usb: a click of the USB mouse did not give the clock the focus"
[ "$(after "| count")" = "| 30" ] || fail "usb: the terminal did not answer the line typed on the USB keyboard with 30, the modules that are loaded"
check "$shots" "assert differ('23_usb_typed_count', '24_usb_calc', (200, 165, 500, 265))" "usb: no calc window was drawn"
echo "PASS usb: NEos's driver module found QEMU's USB keyboard and mouse, and a click and a typed line arrived (screen sum $printed)"

fi; if wants ide; then
flags=-DMODS=32
drive ide ide
shots=$work/ide.shots
sun="(228, 215, 468, 370)"
same="the same from the loader module and from parse"
[ "$(grep -c "^\[loader\] sunb*: .* $same$" "$log")" = 5 ] || fail "ide: parse and NEos's loader module did not make the same bytes of each of the five right texts"
[ "$(grep -c "^source: loaded sun: .*, until its window closes$" "$log")" = 3 ] || fail "ide: RUN did not load the program three times"
check "$shots" "assert differ('31_ide_typed', '32_ide_run', $sun) \\
    and max([n for n, colour in shot('32_ide_run').crop($sun).getcolors(9999) if colour == (255, 200, 0)]) > 4000" "ide: the program's yellow circle is not in its window"
check "$shots" "assert differ('32_ide_run', '33_ide_run_later', $sun)" "ide: the circle does not move"
# The numbers of the tables after the first RUN, after the second and after the third. Names are never given back, nor counted here.
sizes() { grep "^pools:" "$log" | sed 's/, [0-9]* names, .*//' | sed -n "$1p"; }
[ "$(sizes 1)" = "$(sizes 2)" ] && [ "$(sizes 1)" = "$(sizes 3)" ] && [ "$(sizes 1)" = "$(sizes 5)" ] || fail "ide: a program that is replaced leaves something in the tables"
grep -q "^source: sunb: there are too many modules" "$log" || fail "ide: one module more than there is room for was not refused"
grep -A1 "^source: sun is unloaded" "$log" | grep -q "^pools: 30 modules, 31 slots, 486088 bytes of code, 1033 functions, 298 offers, 103 native, 580 kinds, 62192 granules, 25 globals" \
    || fail "ide: STOP did not give back all that the program took"
check "$shots" "assert not differ('31_ide_typed', '36_ide_stopped', $sun)" "ide: STOP did not take the program's window away"
grep -q "^shell: compile error: desktop is a module the system keeps (unload: no); choose another name" "$log" || fail "ide: the desktop module was not kept"
grep -q "sun refused by the checker (1 error), first: bad:0: stack underflow" "$log" || fail "ide: the wrong program was not refused by NEos's checker"
grep -q "^source: loaded sun: .*, in memory: this image writes no card" "$log" || fail "ide: SAVE did not keep the program"
check "$shots" "code = (20, 80, 220, 460)
assert differ('38_ide_saved', '39_ide_new', code) and differ('39_ide_new', '41_ide_opened', code)
assert not differ('32_ide_run', '41_ide_opened', (80, 100, 220, 460))" "ide: the saved program did not open again"
echo "PASS ide: a typed program runs, is replaced, stopped, refused when it is wrong or there is no room, saved in memory and opened again"
flags=

fi; if wants card; then
mkdir -p "$work/files"
for module in $(sed -n 's/^module //p' "$here/scripts/live.txt"); do cp "$here/$module" "$work/files/"; done
printf '// name: broken\nfunc f -> i32\n  not a word of nb\nend\n' > "$work/files/broken.nb"
printf 'no header\n' > "$work/files/nohead.nb"
"$here/mkcard.sh" "$work/card.img" "$work/files" 64
drive card tour "--sd $work/card.img"
grep -q "^card: .*, FAT32, 30 modules$" "$log" && grep -q "^loaded 28 modules: " "$log" || fail "card: not every module was read from the card"
[ "$(grep -c "^NOT LOADED: " "$log")" = 2 ] && grep -q "^NOT LOADED: BROKEN.NB: it could not be parsed" "$log" || fail "card: the broken files were not left out"
toured card
"$here/shot.py" "$work/card/kernel8.img" "$work/nocard.png" --until "EMMC did not start" --timeout 60 --log "$work/nocard.log" > /dev/null \
    || fail "card: without a card the kernel did not say why there are no modules"
size=$(stat -c %s "$work/card/kernel8.img")
[ "$size" -lt 1000000 ] || fail "card: the kernel has $size bytes: is there a module in it?"
echo "PASS card: a kernel of $size bytes reads its modules from the card, and the tour comes out the same (screen sum $printed)"
fi; if wants look; then
mkdir -p "$work/look.files/many"
for module in $(sed -n 's/^module //p' "$here/scripts/live.txt") modules/storage.nb modules/cardlook.nb; do cp "$here/$module" "$work/look.files/"; done
printf '// name: broken\nfunc f -> i32\n  not a word of nb\nend\n' > "$work/look.files/broken.nb"
"$here/mkcard.sh" "$work/look.img" "$work/look.files" 64
# ONE/TWO/THREE holds 300 files, more than a cluster of names, and BIG.BIN: 50,000 numbers, the i-th is 7i + 1.
python3 -c "import struct, sys; open(sys.argv[1], 'wb').write(b''.join(struct.pack('<I', i * 7 + 1) for i in range(50000)))" "$work/look.files/BIG.BIN"
for i in $(seq 300); do echo "$i" > "$work/look.files/many/F$i.TXT"; done
echo hello > "$work/look.files/A long file name here.txt"
volume="$work/look.img@@1M"
mmd -i "$volume" ::ONE ::ONE/TWO ::ONE/TWO/THREE
mcopy -i "$volume" "$work/look.files/BIG.BIN" "$work/look.files/many"/*.TXT ::ONE/TWO/THREE/
mcopy -i "$volume" "$work/look.files/A long file name here.txt" ::ONE/
before=$(sha256sum < "$work/look.img")
drive card look "--sd $work/look.img"
said=$(sed -n 's/^\[module cardlook\] //p' "$log" | tr '\n' '|')
[ "$said" = "2|301|1|0|0|f BIG.BIN 200000|5|175001|2|4096|-1|0|-1|25|A long file name here.txt|BROKEN.NB: it could not be parsed|7777|" ] || fail "look: a module read something else of the card: $said"
[ "$before" = "$(sha256sum < "$work/look.img")" ] || fail "look: the card was written to"
echo "PASS look: a module lists the card's folders, folders in folders too, reads files, sectors and long names, and nothing is written"
fi
echo "PASS"
