#!/bin/bash
# Static PE32+ and PE32 rectangle subtraction and primary monitor selection.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
run() {
    local dir=$build/user32_rect/$1
    mkdir -p "$dir"
    "$1-w64-mingw32-gcc" -O1 -Wall "$root/tests/user32_rect_probe.c" -o "$dir/probe.exe" -luser32
    "$build/anywin" --static "$dir/probe.exe" -r "$build/$2" -o "$dir/probe" >"$dir/relink.log" 2>&1 ||
        { cat "$dir/relink.log"; return 1; }
    timeout 20 "$dir/probe" >"$dir/run.log" 2>&1 || { cat "$dir/run.log"; return 1; }
    grep -q '^user32_rect ok' "$dir/run.log" || { cat "$dir/run.log"; return 1; }
    echo "user32_rect: $1 ok"
}
command -v x86_64-w64-mingw32-gcc >/dev/null || exit 77
run x86_64 libanywin.o
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null; then
    run i686 libanywin32.o
fi
