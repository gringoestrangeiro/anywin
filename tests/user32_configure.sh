#!/bin/bash
# External window configure messages are queued, not delivered inside PeekMessage
# (tests/user32_configure_probe.c), on x86-64 and x86.
# Usage: tests/user32_configure.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
command -v xdotool >/dev/null 2>&1 || { echo "user32_configure: SKIP (no xdotool)"; exit 77; }
. "$root/tests/lib_gui_probe.sh"
gui_probe user32_configure "${1:-$root/build}"
