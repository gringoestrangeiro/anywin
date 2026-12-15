#!/bin/bash
# VirtualAlloc(MEM_RESET) probe: relinks tests/k32_memreset_probe.c (MinGW) and runs it. MEM_RESET on a view of
# a file mapping must succeed (Chromium's discardable memory resets its shared views; a NULL result aborted
# the renderer), on a VirtualAlloc block too, and must fail with ERROR_INVALID_ADDRESS on a released range.
# Usage: tests/k32_memreset.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
src=$root/tests/k32_memreset_probe.c
exe=$build/k32_memreset_probe.exe
out=$build/k32_memreset
log=$build/k32_memreset.log

if [ ! -x "$bin" ] || [ ! -f "$rt" ]; then echo "k32_memreset: run make first" >&2; exit 2; fi
if ! command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then echo "k32_memreset: SKIP (no mingw)" >&2; exit 77; fi

x86_64-w64-mingw32-gcc -O1 -Wall -o "$exe" "$src" || { echo "k32_memreset: mingw compile failed"; exit 1; }
"$bin" "$exe" -o "$out" -r "$rt" >"$out.relink.log" 2>&1 || { echo "k32_memreset: relink failed (log: $out.relink.log)"; exit 1; }

(cd "$build" && timeout 60 "$out") >"$log" 2>&1
rc=$?
cat "$log"
if [ $rc -ne 0 ] || grep -q '^FAIL' "$log" || ! grep -q '^k32_memreset: PASS$' "$log"; then
    echo "k32_memreset: FAILED (exit $rc, log: $log)" >&2
    exit 1
fi
echo "k32_memreset: ok"
