#!/bin/bash
# CreateProcess of a Windows program the parent writes out at run time: without --program it fails
# with ERROR_BAD_EXE_FORMAT, the runtime says what to do and ANYWIN_SAVE_MODULES keeps a copy; with
# --program of that copy it runs, from any folder and name, for either word size.
# Usage: tests/k32_childprog.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/k32_childprog
[ -x "$bin" ] || { echo "k32_childprog: run make first" >&2; exit 2; }
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "k32_childprog: SKIP (no mingw)"; exit 77; }
rm -rf "$work"
mkdir -p "$work"
fails=0
archs=x86_64
[ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null 2>&1 && archs="x86_64 i686"
# a host that runs PE files itself (binfmt_misc) cannot show the failure without --program
binfmt=0
grep -qs '^magic 4d5a' /proc/sys/fs/binfmt_misc/* && binfmt=1

run() { # run PARENT_ARCH CHILD_ARCH
    local d=$work/$1-$2 rt=$build/libanywin.o
    [ "$1" = i686 ] && rt=$build/libanywin32.o
    mkdir -p "$d/app" "$d/saved" "$d/home"
    $2-w64-mingw32-gcc -O1 -Wall -DCHILD -o "$d/app/payload.bin" "$root/tests/k32_childprog_probe.c" || return 1
    $1-w64-mingw32-gcc -O1 -Wall -o "$d/app/probe.exe" "$root/tests/k32_childprog_probe.c" || return 1
    chmod 644 "$d/app/payload.bin" # a file a program writes out itself is not executable
    "$bin" "$d/app/probe.exe" -o "$d/app/probe" -r "$rt" >"$d/relink.log" 2>&1 || { cat "$d/relink.log"; return 1; }
    if [ $binfmt = 0 ]; then
        (cd "$d/app" && HOME=$d/home ANYWIN_SAVE_MODULES=$d/saved timeout 60 ./probe) >"$d/run1.log" 2>&1
        if ! grep -q '^command line only: 1193' "$d/run1.log" || ! grep -q 'relink with --program' "$d/run1.log" ||
            ! cmp -s "$d/saved/renamed.exe" "$d/app/payload.bin"; then
            sed 's/^/  /' "$d/run1.log"
            return 1
        fi
    fi
    "$bin" "$d/app/probe.exe" -o "$d/app/probe2" -r "$rt" --program "$d/app/payload.bin" >"$d/relink2.log" 2>&1 ||
        { cat "$d/relink2.log"; return 1; }
    (cd "$d/app" && HOME=$d/home timeout 60 ./probe2) >"$d/run2.log" 2>&1
    local status=$?
    local want
    for want in 'child file=renamed.exe arg=quoted' 'command line only: 7' 'child file=renamed.exe arg=app' \
        'application name: 7' 'child file=renamed.exe arg=relative' 'relative to the new folder: 7' \
        'child file=renamed.exe arg=again' 'child file=renamed.exe arg=nested' 'again: 7'; do
        grep -qx "$want" <(tr -d '\r' <"$d/run2.log") || { echo "  missing: $want"; status=1; }
    done
    if [ $status != 0 ]; then
        sed 's/^/  /' "$d/run2.log"
        return 1
    fi
    echo "k32_childprog: $1 parent, $2 child ok ($(grep -o 'checks=[0-9]*' "$d/run2.log" | cut -d= -f2) checks)"
}
for p in $archs; do
    for c in $archs; do
        run "$p" "$c" || { echo "k32_childprog: $p parent, $c child FAILED"; fails=1; }
    done
done
exit $fails
