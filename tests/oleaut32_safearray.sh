#!/bin/bash
# Static PE32+ and PE32 probes for SAFEARRAY metadata, locking and ownership.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
command -v x86_64-w64-mingw32-gcc >/dev/null || exit 77
run_probe() {
    local d=$build/oleaut32_safearray/$1
    mkdir -p "$d"
    "$1-w64-mingw32-gcc" -O1 -Wall "$root/tests/oleaut32_safearray_probe.c" -o "$d/probe.exe" -loleaut32 -luuid
    "$build/anywin" --static "$d/probe.exe" -o "$d/probe" -r "$2" >"$d/relink.log" 2>&1 || { cat "$d/relink.log"; exit 1; }
    grep -q ', 0 unimplemented' "$d/relink.log" || { cat "$d/relink.log"; exit 1; }
    ANYWIN_STRICT=1 timeout 30 "$d/probe" >"$d/run.log" 2>&1 || { cat "$d/run.log"; exit 1; }
    grep -q '^safearray ok' "$d/run.log"
    echo "oleaut32_safearray: $1 ok"
}
run_probe x86_64 "$build/libanywin.o"
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null; then
    run_probe i686 "$build/libanywin32.o"
fi
