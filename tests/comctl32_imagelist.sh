#!/bin/bash
# comctl32 image lists (tests/comctl32_imagelist_probe.c): creation, adding bitmaps with a mask
# bitmap, a colour key or a 32 bpp alpha channel, icons, replacing and removing images, sizes,
# background colour, drawing (transparent, normal, mask, partial, offset, blend, overlay), GetIcon,
# GetImageInfo, Duplicate / Copy / Merge and LoadImage from a .bmp file, checked on the pixels of
# a memory DC; as a 64-bit and a 32-bit program.
# Usage: tests/comctl32_imagelist.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
. "$root/tests/lib_gui_probe.sh"
gui_probe comctl32_imagelist "${1:-$root/build}" -lcomctl32 -lgdi32 -luser32
