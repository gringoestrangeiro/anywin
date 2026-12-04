#!/bin/bash
# shlwapi path helpers (A and W): file name, extension, combine, append, roots, quoting.
# Usage: tests/shlwapi_path.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
exe=$build/shlwapi_path_probe.exe
out=$build/shlwapi_path_probe
log=$build/shlwapi_path_probe.log
if [ ! -x "$bin" ] || [ ! -f "$rt" ]; then echo "shlwapi_path: run make first" >&2; exit 2; fi
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "shlwapi_path: SKIP (no mingw)" >&2; exit 77; }
x86_64-w64-mingw32-gcc -O1 -Wall -o "$exe" "$root/tests/shlwapi_path_probe.c" -lshlwapi \
    || { echo "shlwapi_path: mingw compile failed"; exit 1; }
"$bin" "$exe" -o "$out" -r "$rt" >"$out.relink.log" 2>&1 \
    || { cat "$out.relink.log"; echo "shlwapi_path: relink failed"; exit 1; }
grep -q ', 0 unimplemented' "$out.relink.log" || { grep -i unimpl "$out.relink.log"; echo "shlwapi_path: unimplemented imports"; exit 1; }
mkdir -p "$build/shlwapi_path_run" && cd "$build/shlwapi_path_run"
ANYWIN_STRICT=1 timeout 60 "$out" >"$log" 2>&1
rc=$?
grep -v '^ok ' "$log"
if [ $rc -ne 0 ] || grep -q '^FAIL' "$log" || ! grep -q '^shlwapi_path: ok$' "$log"; then
    echo "shlwapi_path: FAILED (exit $rc, log $log)" >&2
    exit 1
fi
echo "shlwapi_path: ok ($(grep -c '^ok ' "$log") checks)"
