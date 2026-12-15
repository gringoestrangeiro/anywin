#!/bin/bash
# SetTimer(hwnd, 0, ...) probe: relinks tests/core_timer_zero_probe.c (MinGW) and runs it under a private Xvfb.
# A timer with id 0 on a window is replaced by the next call (Chromium's message pump relies on it); a runtime that
# allocated a new id per call flooded the queue with WM_TIMER and froze the UI.
# Usage: tests/core_timer_zero.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
src=$root/tests/core_timer_zero_probe.c
exe=$build/core_timer_zero_probe.exe
out=$build/core_timer_zero
log=$build/core_timer_zero.log

if [ ! -x "$bin" ] || [ ! -f "$rt" ]; then echo "core_timer_zero: run make first" >&2; exit 2; fi
if ! command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then echo "core_timer_zero: SKIP (no mingw)" >&2; exit 77; fi
if ! command -v xvfb-run >/dev/null 2>&1; then echo "core_timer_zero: SKIP (no xvfb-run)" >&2; exit 77; fi

x86_64-w64-mingw32-gcc -O1 -Wall -o "$exe" "$src" -luser32 -lgdi32 || { echo "core_timer_zero: mingw compile failed"; exit 1; }
"$bin" "$exe" -o "$out" -r "$rt" >"$out.relink.log" 2>&1 || { echo "core_timer_zero: relink failed (log: $out.relink.log)"; exit 1; }

timeout 120 xvfb-run -a "$out" >"$log" 2>&1
rc=$?
cat "$log"
if [ $rc -ne 0 ] || grep -q '^FAIL' "$log" || ! grep -q '^timer0_probe: PASS$' "$log"; then
    echo "core_timer_zero: FAILED (exit $rc, log: $log)" >&2
    exit 1
fi
echo "core_timer_zero: ok"
