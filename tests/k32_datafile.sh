#!/bin/bash
# LoadLibraryEx as a data file of PE32 and PE32+ files that were not relinked, and the resource
# functions on the handle, from 64-bit and 32-bit programs.
# Usage: tests/k32_datafile.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/k32_datafile
[ -x "$bin" ] || { echo "k32_datafile: run make first" >&2; exit 2; }
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "k32_datafile: SKIP (no mingw)"; exit 77; }
rm -rf "$work"
mkdir -p "$work/home" "$work/files"
fails=0
have32=0
command -v i686-w64-mingw32-gcc >/dev/null 2>&1 && have32=1
# the data files are built away from the programs, so the relinker does not take them in
make_dll() { # make_dll TRIPLE NAME
    $1-w64-mingw32-windres "$root/tests/k32_datafile.rc" -o "$work/$2.o" &&
        echo 'int unused(void) { return 0; }' >"$work/$2.c" &&
        $1-w64-mingw32-gcc -shared -o "$work/files/$2.dll" "$work/$2.c" "$work/$2.o"
}
make_dll x86_64 res64 || exit 1
[ $have32 = 1 ] && { make_dll i686 res32 || exit 1; }
run() { # run ARCH RUNTIME
    local d=$work/$1
    mkdir -p "$d"
    $1-w64-mingw32-gcc -O1 -Wall -o "$d/probe.exe" "$root/tests/k32_datafile_probe.c" || return 1
    "$bin" "$d/probe.exe" -o "$d/probe" -r "$2" >"$d/relink.log" 2>&1 || { cat "$d/relink.log"; return 1; }
    cp "$work"/files/*.dll "$d/"
    (cd "$d" && HOME=$work/home timeout 60 ./probe) >"$d/run.log" 2>&1 || { sed 's/^/  /' "$d/run.log"; return 1; }
    echo "k32_datafile: $1 ok ($(grep -o 'checks=[0-9]*' "$d/run.log" | cut -d= -f2) checks)"
}
run x86_64 "$build/libanywin.o" || { echo "k32_datafile: x86_64 FAILED"; fails=1; }
if [ -f "$build/libanywin32.o" ] && [ $have32 = 1 ]; then
    run i686 "$build/libanywin32.o" || { echo "k32_datafile: i686 FAILED"; fails=1; }
else
    echo "k32_datafile: i686 SKIP (no libanywin32.o or no i686 mingw)"
fi
exit $fails
