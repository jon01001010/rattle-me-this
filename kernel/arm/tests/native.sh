#!/bin/bash
# Builds a program with Rattle's own compiler, unproved: native.sh OUTPUT MAIN.rt NAME=ROOT.rt[,DEPENDENCY]...
# The crates are given in order. Each gets `core`, and MAIN gets `std` and all of them.
set -euo pipefail
top=$(cd "$(dirname "$0")/../../../rattle" && pwd)
out=$1 main=$2
shift 2
crates=() below= all=
for x in core os access heap global alloc std; do crates+=("$x=$top/library/$x/src/lib.rt$below"); below+=,$x; done
for k in "$@"; do
    name=${k%%=*} rest=${k#*=}
    root=${rest%%,*} deps=
    [ "$rest" = "$root" ] || deps=,${rest#*,}
    crates+=("$name=$root,core$deps")
    all+=,$name
done
"${RATTLE:-$top/build/rattle}" build --unproved --crate-name main --output "$out" --library-crates core,os,access,heap,global,alloc,std \
    "${crates[@]}" "main=$main$below$all" 2>&1 | { grep -v '^note' || true; }
