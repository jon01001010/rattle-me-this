#!/bin/bash
# Builds inputs.c with the crate input as mir2c.py translates it, for this computer, and runs it:
#     inputs.sh [STREAMS] [MOVES IN EACH]
# WORK is the folder for what it builds (default: a temporary one). CFLAGS adds options for the compiler.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
k=$here/..
work=${WORK:-$(mktemp -d)}
mkdir -p "$work/include"
"$k/arm/mir.sh" "$work/mir" input="$k/input/src/lib.rt" > /dev/null
python3 "$k/arm/mir2c.py" --out "$work/kernel.c" --header "$work/kernel.h" --root input::is_full --root input::put --root input::take --root input::step \
    --root input::follow --root input::report "$work"/mir/*.mir
# The computer's own C library in place of base.h, and glue.h without the lines about the crates that aren't here.
cat > "$work/include/base.h" <<'EOF'
#ifndef BASE
#define BASE
#include <stdint.h>
#include <string.h>
typedef struct { uint64_t f0; } gate_Function;
void say(const char* text);
void say_number(uint64_t n);
void put(char c);
int uart_take(void);
uint64_t milliseconds(void);
#endif
EOF
grep -v 'route_\|whole_\|built_\|footer_Grant\|^extern const struct carried' "$k/pi/screen/glue.h" > "$work/include/glue.h"
printf 'int canvas_width(void);\nint canvas_height(void);\nvoid canvas_origin(int* x, int* y);\n' > "$work/include/canvas.h"
cp "$k/pi/screen/input.h" "$work/include/"
# The two services are static in input.c. The comparison calls them by these names.
{ cat "$k/pi/screen/input.c"; echo 'int32_t key_poll_of(const struct call* c) { return key_poll(c, 0); }'; echo 'int32_t pointer_event_of(const struct call* c) { return pointer_event(c, 0); }'; } > "$work/include/input.c"
printf 'int32_t key_poll_of(const struct call* c);\nint32_t pointer_event_of(const struct call* c);\n' >> "$work/include/input.h"
${HOSTCC:-gcc} -std=gnu11 -O2 -w ${CFLAGS:-} -I"$work/include" -I"$k/arm" -I"$work" -o "$work/inputs" "$here/inputs.c" "$work/include/input.c" "$work/kernel.c"
"$work/inputs" "$@"
