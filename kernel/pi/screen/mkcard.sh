#!/bin/bash
# Makes a raw SD card for QEMU, one FAT32 partition with the folder MODULES: mkcard.sh OUT.img FOLDER_OF_MODULES [MB, a power of two]
# As NEos's tools/qemu/mkcard.py lays it out. Needs mkfs.vfat (dosfstools) and mcopy (mtools).
set -euo pipefail
out=$1 folder=$2 mb=${3:-128}
rm -f "$out"
truncate -s "${mb}M" "$out"
python3 - "$out" "$mb" <<'END'
import struct, sys
with open(sys.argv[1], "r+b") as f:
    f.seek(446)
    f.write(struct.pack("<B3sB3sII", 0x80, b"\xfe\xff\xff", 0x0C, b"\xfe\xff\xff", 2048, int(sys.argv[2]) * 2048 - 2048))
    f.seek(510)
    f.write(b"\x55\xaa")
END
mkfs.vfat -F 32 -n NEOS --offset 2048 "$out" $((mb * 1024 - 1024)) > /dev/null
mmd -i "$out@@1M" ::MODULES
mcopy -i "$out@@1M" "$folder"/*.nb ::MODULES/
