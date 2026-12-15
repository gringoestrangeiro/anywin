#!/bin/bash
# comctl32 status bar (tests/comctl32_statusbar_probe.c): msctls_statusbar32 placement, parts,
# A and W captions, owner draw, simple mode, icons, minimum height, clicks, CreateStatusWindowW/A
# and DrawStatusTextW, as a 64-bit and a 32-bit program.
# Usage: tests/comctl32_statusbar.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
. "$root/tests/lib_gui_probe.sh"
gui_probe comctl32_statusbar "${1:-$root/build}" -lcomctl32 -lgdi32 -luser32
