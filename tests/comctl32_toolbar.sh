#!/bin/bash
# comctl32 toolbar (tests/comctl32_toolbar_probe.c): ToolbarWindow32 buttons, strings, states,
# image lists, geometry and TB_AUTOSIZE, clicks (WM_COMMAND, NM_CLICK, check buttons, dropdown
# arrows), hot items, custom draw and CreateToolbarEx, as a 64-bit and a 32-bit program.
# Usage: tests/comctl32_toolbar.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
. "$root/tests/lib_gui_probe.sh"
gui_probe comctl32_toolbar "${1:-$root/build}" -lcomctl32 -lgdi32 -luser32
