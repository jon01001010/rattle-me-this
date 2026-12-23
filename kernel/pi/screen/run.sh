#!/bin/bash
# Builds an image and runs it in QEMU with a window, for a person:
#     run.sh [live|usb] [QEMU OPTION]...
# live (the default): the desktop, with this terminal as its keyboard: what is typed here goes down the serial line as keys.
#                     There is no mouse (drive.py can send pointer reports, a person cannot).
# usb:                the desktop with NEos's USB driver module. Click into QEMU's window: its keyboard and mouse are QEMU's USB
#                     keyboard and USB mouse, read by that module. This terminal's keys work as well.
# QEMU is ended with Ctrl-A x. `run.sh live -display none` runs without a window.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
name=${1:-live}
[ $# -gt 0 ] && shift
work=${WORK:-${TMPDIR:-/tmp}/screen-$name}
"$here/build.sh" "$work" "$here/scripts/$name.txt"
usb=()
[ "$name" = usb ] && usb=(-usb -device usb-kbd -device usb-mouse)
exec qemu-system-aarch64 -M raspi3b -kernel "$work/kernel8.img" -global bcm2835-fb.xres="${SCREEN_W:-1024}" \
    -global bcm2835-fb.yres="${SCREEN_H:-768}" -serial null -serial mon:stdio "${usb[@]}" "$@"
