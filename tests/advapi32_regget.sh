#!/bin/bash
# RegGetValue: REG_EXPAND_SZ expansion, RRF_RT_* type checks, termination, RRF_ZEROONFAILURE.
# Usage: tests/advapi32_regget.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
exe=$build/advapi32_regget_probe.exe
out=$build/advapi32_regget_probe
log=$build/advapi32_regget_probe.log
if [ ! -x "$bin" ] || [ ! -f "$rt" ]; then echo "advapi32_regget: run make first" >&2; exit 2; fi
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "advapi32_regget: SKIP (no mingw)" >&2; exit 77; }
x86_64-w64-mingw32-gcc -O1 -Wall -o "$exe" "$root/tests/advapi32_regget_probe.c" -ladvapi32 \
    || { echo "advapi32_regget: mingw compile failed"; exit 1; }
"$bin" "$exe" -o "$out" -r "$rt" >"$out.relink.log" 2>&1 \
    || { cat "$out.relink.log"; echo "advapi32_regget: relink failed"; exit 1; }
grep -q ', 0 unimplemented' "$out.relink.log" || { grep -i unimpl "$out.relink.log"; echo "advapi32_regget: unimplemented imports"; exit 1; }
mkdir -p "$build/advapi32_regget_run" && cd "$build/advapi32_regget_run"
ANYWIN_STRICT=1 timeout 60 "$out" >"$log" 2>&1
rc=$?
grep -v '^ok ' "$log"
if [ $rc -ne 0 ] || grep -q '^FAIL' "$log" || ! grep -q '^advapi32_regget: ok$' "$log"; then
    echo "advapi32_regget: FAILED (exit $rc, log $log)" >&2
    exit 1
fi
echo "advapi32_regget: ok ($(grep -c '^ok ' "$log") checks)"
