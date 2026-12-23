#!/bin/bash
# Builds footers.c with the crates footer and blocks as mir2c.py translates them, for this computer, and runs it:
#     footers.sh FOLDER OF .nb FILES [DAMAGED COPIES OF EACH] [CHANGES FOR EACH FILE]
# WORK is the folder for what it builds (default: a temporary one). CFLAGS adds options for the compiler.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/..
work=${WORK:-$(mktemp -d)}
mkdir -p "$work"
"$k/arm/mir.sh" "$work/mir" hardware="$k/hardware/src/lib.rt" footer="$k/footer/src/lib.rt,hardware" blocks="$k/blocks/src/lib.rt,footer,hardware" > /dev/null
python3 "$k/arm/mir2c.py" --out "$work/kernel.c" --header "$work/kernel.h" \
    --root footer::read --root footer::header --root footer::change --root footer::give_default --root footer::nth --root footer::grants \
    --root blocks::find --root blocks::size --root blocks::read --root blocks::write "$work"/mir/*.mir
# base.h is the image's own C library. Here the computer's is used.
mkdir -p "$work/include"
printf '#include <string.h>\nvoid say(const char* text);\n' > "$work/include/base.h"
# And glue.h without the lines about the crates that aren't here.
grep -v 'gate_\|route_\|whole_\|built_\|^extern const struct carried' "$k/pi/screen/glue.h" > "$work/include/glue.h"
cp "$k/pi/screen/files.c" "$work/include/"
${HOSTCC:-gcc} -std=gnu11 -O2 -w ${CFLAGS:-} -I"$work/include" -I"$k/arm" -I"$work" -o "$work/footers" "$here/footers.c" "$work/include/files.c" "$work/kernel.c"
"$work/footers" "$@"
