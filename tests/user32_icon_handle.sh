#!/bin/bash
# Icon handle probe: relinks tests/user32_icon_handle_probe.c (MinGW) and runs it under a private Xvfb. A value that
# is not a live icon (an unmapped address, a block of memory, a destroyed icon) is refused with FALSE by DrawState,
# DrawIconEx, DestroyIcon and GetIconInfo; a live icon keeps working.
# Usage: tests/user32_icon_handle.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
src=$root/tests/user32_icon_handle_probe.c
exe=$build/user32_icon_handle_probe.exe
out=$build/user32_icon_handle
log=$build/user32_icon_handle.log

if [ ! -x "$bin" ] || [ ! -f "$rt" ]; then echo "user32_icon_handle: run make first" >&2; exit 2; fi
if ! command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then echo "user32_icon_handle: SKIP (no mingw)" >&2; exit 77; fi
if ! command -v xvfb-run >/dev/null 2>&1; then echo "user32_icon_handle: SKIP (no xvfb-run)" >&2; exit 77; fi

x86_64-w64-mingw32-gcc -O1 -Wall -o "$exe" "$src" -luser32 -lgdi32 || { echo "user32_icon_handle: mingw compile failed"; exit 1; }
"$bin" "$exe" -o "$out" -r "$rt" >"$out.relink.log" 2>&1 || { echo "user32_icon_handle: relink failed (log: $out.relink.log)"; exit 1; }

timeout 120 xvfb-run -a "$out" >"$log" 2>&1
rc=$?
cat "$log"
if [ $rc -ne 0 ] || grep -q '^FAIL' "$log" || ! grep -q '^user32_icon_handle: PASS$' "$log"; then
    echo "user32_icon_handle: FAILED (exit $rc, log: $log)" >&2
    exit 1
fi
echo "user32_icon_handle: ok"
