#!/usr/bin/env bash
# Uses the compiler from this fork's `compiler` branch, with no Bazel and no proofs. Run it from anywhere.
#
#   rattle.sh get                      fetch the compiler into build/prebuilt/rattle, and check it
#   rattle.sh build NAME ROOT OUTPUT   build a program from its main.rt
#   rattle.sh mir NAME ROOT OUTPUT     write the MIR, and the library's in the folder library/ beside it
#
# The library is read from this checkout, so use the checkout that the compiler was built from, or one close to it.
set -euo pipefail
here=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
top=$(cd "$here/../.." && pwd)
compiler=${RATTLE:-$top/build/prebuilt/rattle}
library=(core os access heap global alloc std)
names=$(IFS=,; echo "${library[*]}")
below=()

get() {
  mkdir -p "$top/build/prebuilt"
  git -C "$top" fetch --depth 1 origin compiler
  git -C "$top" show FETCH_HEAD:rattle.xz | xz -dc > "$compiler.new"
  want=$(git -C "$top" show FETCH_HEAD:SHA256SUMS | awk '$2 == "rattle" { print $1 }')
  echo "$want  $compiler.new" | sha256sum --check --quiet
  chmod +x "$compiler.new"
  mv "$compiler.new" "$compiler"
  echo "$compiler is ready"
}

build() {
  local crates=() c deps=
  for c in "${library[@]}"; do
    crates+=("$c=$top/library/$c/src/lib.rt$deps")
    deps+=,$c
  done
  "$compiler" build --unproved --crate-name "$1" --output "$3" --library-crates "$names" "${crates[@]}" "$1=$2$deps"
}

mir() {
  local folder c interfaces=() jobs=() job
  folder=$(dirname "$3")/library
  mkdir -p "$folder"
  for c in "${library[@]}"; do
    "$compiler" interface --library-crates "$names" --crate-name "$c" --output "$folder/$c.rti" \
      --codegen-output "$folder/$c.rtc" "${interfaces[@]}" "$top/library/$c/src/lib.rt"
    "$compiler" mir --library-crates "$names" --crate-name "$c" --output "$folder/$c.mir" \
      "${interfaces[@]}" "$top/library/$c/src/lib.rt" &
    jobs+=($!)
    interfaces+=(--interface "$folder/$c.rti" --codegen-interface "$folder/$c.rtc")
  done
  "$compiler" mir --library-crates "$names" --crate-name "$1" --output "$3" "${interfaces[@]}" "$2"
  for job in "${jobs[@]}"; do wait "$job"; done
}

case "${1:-} $#" in
  "get 1") get ;;
  "build 4" | "mir 4")
    [ -x "$compiler" ] || { echo "Run '$0 get' first." >&2; exit 1; }
    "$@" ;;
  *) sed -n '2,8s/^# \{0,1\}//p' "${BASH_SOURCE[0]}" >&2; exit 2 ;;
esac
