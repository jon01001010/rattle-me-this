#!/bin/bash
# Compares the tables that the loader of pi/screen fills with those of the C that did it before (loads_old.c), byte by byte:
#     loads.sh [SCRIPT]
# SCRIPT is one of pi/screen/scripts (default: usb.txt). WORK is the folder for what it builds (default: a temporary one).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/..
work=${WORK:-$(mktemp -d)}
script=${1:-$k/pi/screen/scripts/usb.txt}
export SCREEN_W=${SCREEN_W:-1024} SCREEN_H=${SCREEN_H:-600}
"$k/pi/screen/build.sh" "$work/image" "$script"
# The crates once more, with what the old loader calls as well.
python3 "$k/arm/mir2c.py" --out "$work/kernel.c" --header "$work/kernel.h" --root whole::start --root whole::turn --root whole::resume \
    --root whole::call_in --root whole::give_up --root gate::index --root memory::write --root built::read --root built::lay --root load::find --root load::name_of \
    --root load::begin_names --root load::begin --root load::add --root load::offer_all --root load::name_calls --root load::link \
    --root load::place_data --root footer::read --root footer::header --root footer::change --root footer::give_default --root footer::nth \
    --root footer::grants --root hardware::is_given "$work"/image/mir/*.mir
flags=(-std=gnu11 -O1 -w -ffp-contract=off -fno-math-errno -fno-strict-aliasing -mcmodel=medium -no-pie -DSCREEN_W="$SCREEN_W" -DSCREEN_H="$SCREEN_H"
    -I"$work" -I"$k/arm" -I"$k/pi/screen")
${HOSTCC:-gcc} "${flags[@]}" -c "$work/kernel.c" -o "$work/kernel.o"
for which in old new; do
    loader=$here/loads_old.c
    [ $which = new ] && loader=$k/pi/screen/load.c
    ${HOSTCC:-gcc} "${flags[@]}" -o "$work/$which" "$here/loads.c" "$loader" "$work/image/modules.S" "$work/kernel.o" -lm
    rm -rf "$work/tables_$which"
    mkdir "$work/tables_$which"
    "$work/$which" "$work/tables_$which" > "$work/tables_$which/serial.txt"
done
grep "^loaded" "$work/tables_new/serial.txt"
diff -rq "$work/tables_old" "$work/tables_new" && echo "PASS: $(ls "$work/tables_new" | wc -l) files are the same, $(du -bs "$work/tables_new" | cut -f1) bytes"
