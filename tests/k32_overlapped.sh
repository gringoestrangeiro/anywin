#!/bin/bash
# ReadFile / WriteFile with an OVERLAPPED: offsets, file pointer, pipes, event and completion port.
# Usage: tests/k32_overlapped.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
exe=$build/k32_overlapped_probe.exe
out=$build/k32_overlapped_probe
log=$build/k32_overlapped_probe.log
if [ ! -x "$bin" ] || [ ! -f "$rt" ]; then echo "k32_overlapped: run make first" >&2; exit 2; fi
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "k32_overlapped: SKIP (no mingw)" >&2; exit 77; }
x86_64-w64-mingw32-gcc -O1 -Wall -o "$exe" "$root/tests/k32_overlapped_probe.c"  \
    || { echo "k32_overlapped: mingw compile failed"; exit 1; }
"$bin" "$exe" -o "$out" -r "$rt" >"$out.relink.log" 2>&1 \
    || { cat "$out.relink.log"; echo "k32_overlapped: relink failed"; exit 1; }
grep -q ', 0 unimplemented' "$out.relink.log" || { grep -i unimpl "$out.relink.log"; echo "k32_overlapped: unimplemented imports"; exit 1; }
mkdir -p "$build/k32_overlapped_run" && cd "$build/k32_overlapped_run"
ANYWIN_STRICT=1 timeout 60 "$out" >"$log" 2>&1
rc=$?
grep -v '^ok ' "$log"
if [ $rc -ne 0 ] || grep -q '^FAIL' "$log" || ! grep -q '^k32_overlapped: ok$' "$log"; then
    echo "k32_overlapped: FAILED (exit $rc, log $log)" >&2
    exit 1
fi
echo "k32_overlapped: ok ($(grep -c '^ok ' "$log") checks)"
