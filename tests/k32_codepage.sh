#!/bin/bash
# MultiByteToWideChar / WideCharToMultiByte with single-byte code pages (1252, 437, 1251, 28591, 20127).
# Usage: tests/k32_codepage.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
exe=$build/k32_codepage_probe.exe
out=$build/k32_codepage_probe
log=$build/k32_codepage_probe.log
if [ ! -x "$bin" ] || [ ! -f "$rt" ]; then echo "k32_codepage: run make first" >&2; exit 2; fi
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "k32_codepage: SKIP (no mingw)" >&2; exit 77; }
x86_64-w64-mingw32-gcc -O1 -Wall -o "$exe" "$root/tests/k32_codepage_probe.c"  \
    || { echo "k32_codepage: mingw compile failed"; exit 1; }
"$bin" "$exe" -o "$out" -r "$rt" >"$out.relink.log" 2>&1 \
    || { cat "$out.relink.log"; echo "k32_codepage: relink failed"; exit 1; }
grep -q ', 0 unimplemented' "$out.relink.log" || { grep -i unimpl "$out.relink.log"; echo "k32_codepage: unimplemented imports"; exit 1; }
mkdir -p "$build/k32_codepage_run" && cd "$build/k32_codepage_run"
ANYWIN_STRICT=1 timeout 60 "$out" >"$log" 2>&1
rc=$?
grep -v '^ok ' "$log"
if [ $rc -ne 0 ] || grep -q '^FAIL' "$log" || ! grep -q '^k32_codepage: ok$' "$log"; then
    echo "k32_codepage: FAILED (exit $rc, log $log)" >&2
    exit 1
fi
echo "k32_codepage: ok ($(grep -c '^ok ' "$log") checks)"
