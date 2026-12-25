#!/bin/bash
# Writes the MIR of `core` and of the kernel's crates into FOLDER: mir.sh FOLDER [NAME=ROOT.rt[,DEPENDENCY]...]...
# The extra crates come after the kernel's, in order, and may depend on them. Nothing is proved here: `rattle mir` needs no proof.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/../../rattle" && pwd)
rattle=${RATTLE:-$top/build/rattle}
mkdir -p "$1"
out=$(cd "$1" && pwd)
shift
library=core,os,access,heap,global,alloc,std

# one NAME ROOT DEPENDENCY...
one() {
    local name=$1 root=$2 below=() d
    shift 2
    for d in "$@"; do below+=(--interface "$out/$d.rti" --codegen-interface "$out/$d.rtc"); done
    "$rattle" interface --library-crates $library --crate-name "$name" --output "$out/$name.rti" \
        --codegen-output "$out/$name.rtc" "${below[@]}" "$root"
    "$rattle" mir --library-crates $library --crate-name "$name" --output "$out/$name.mir" "${below[@]}" "$root"
}

one core "$top/library/core/src/lib.rt"
k=$here/..
one gate "$k/gate/src/lib.rt" core
one clamp "$k/clamp/src/lib.rt" core
one registry "$k/registry/src/lib.rt" core gate clamp
one memory "$k/memory/src/lib.rt" core
one bridge "$k/bridge/src/lib.rt" core memory
one words "$k/words/src/lib.rt" core
one steps "$k/steps/src/lib.rt" core memory words
one machine "$k/machine/src/lib.rt" core memory words steps
one route "$k/route/src/lib.rt" core gate clamp registry
for extra in "$@"; do
    name=${extra%%=*}
    rest=${extra#*=}
    IFS=, read -r -a parts <<< "$rest"
    one "$name" "${parts[0]}" core "${parts[@]:1}"
done
