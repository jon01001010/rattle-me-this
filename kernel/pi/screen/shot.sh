#!/bin/bash
# Builds the image for a script and saves what it shows as a PNG:
#     shot.sh [SCRIPT] [OUT.png]
# SCRIPT is a name in scripts/ without .txt (default: desktop). OUT.png defaults to shots/SCRIPT.png. The serial text is printed.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
name=${1:-desktop}
out=${2:-$here/shots/$name.png}
work=${WORK:-${TMPDIR:-/tmp}/screen-$name}
"$here/build.sh" "$work" "$here/scripts/$name.txt"
status=0
"$here/shot.py" "$work/kernel8.img" "$out" --until "SCRIPT DONE" --timeout "${TIMEOUT:-180}" --log "$work/serial.log" || status=$?
cat "$work/serial.log"
echo "saved $out"
exit $status
