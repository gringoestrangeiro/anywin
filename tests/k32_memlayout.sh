#!/bin/bash
# HeapSize/_msize/GlobalSize/LocalSize report the size asked for; a 64-bit program without ASLR
# gets its stacks, heap and VirtualAlloc below 2 GB, as on Windows.
# Usage: tests/k32_memlayout.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/k32_memlayout
[ -x "$bin" ] || { echo "k32_memlayout: run make first" >&2; exit 2; }
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "k32_memlayout: SKIP (no mingw)"; exit 77; }
rm -rf "$work"
mkdir -p "$work/home"
fails=0
run() { # run NAME COMPILER RUNTIME [cflags...]
    local name=$1 cc=$2 rt=$3
    shift 3
    $cc -O0 -Wall "$@" -o "$work/$name.exe" "$root/tests/k32_memlayout_probe.c" || return 1
    "$bin" "$work/$name.exe" -o "$work/$name" -r "$rt" >"$work/$name.relink" 2>&1 ||
        { cat "$work/$name.relink"; return 1; }
    (cd "$work" && HOME=$work/home timeout 60 "./$name") >"$work/$name.log" 2>&1 ||
        { sed 's/^/  /' "$work/$name.log"; return 1; }
    echo "k32_memlayout: $name ok ($(grep -o 'checks=[0-9]*' "$work/$name.log" | cut -d= -f2) checks)"
}
run x86_64 x86_64-w64-mingw32-gcc "$build/libanywin.o" || { echo "k32_memlayout: x86_64 FAILED"; fails=1; }
run no_aslr x86_64-w64-mingw32-gcc "$build/libanywin.o" -DLOW -Wl,--disable-dynamicbase \
    -Wl,--disable-high-entropy-va || { echo "k32_memlayout: no_aslr FAILED"; fails=1; }
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
    run i686 i686-w64-mingw32-gcc "$build/libanywin32.o" || { echo "k32_memlayout: i686 FAILED"; fails=1; }
else
    echo "k32_memlayout: i686 SKIP (no libanywin32.o or no i686 mingw)"
fi
exit $fails
