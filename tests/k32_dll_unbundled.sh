#!/bin/bash
# LoadLibrary of a DLL that the program writes out of its own data: without it in the relink the call
# fails with ERROR_MOD_NOT_FOUND, the runtime says what to do and ANYWIN_SAVE_MODULES keeps a copy;
# relinking with --bundle of that copy makes it load.
# Usage: tests/k32_dll_unbundled.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/k32_dll_unbundled
[ -x "$bin" ] || { echo "k32_dll_unbundled: run make first" >&2; exit 2; }
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "k32_dll_unbundled: SKIP (no mingw)"; exit 77; }
rm -rf "$work"
mkdir -p "$work"
fails=0
run() { # run ARCH RUNTIME
    local d=$work/$1
    mkdir -p "$d/saved" "$d/home"
    echo '__declspec(dllexport) int late_value(void) { return 41; }' >"$d/late.c"
    # the DLL is built outside the program's folder, so the relinker does not find it
    mkdir -p "$d/app"
    $1-w64-mingw32-gcc -shared -o "$d/app/payload.bin" "$d/late.c" || return 1
    $1-w64-mingw32-gcc -O1 -Wall -o "$d/app/probe.exe" "$root/tests/k32_dll_unbundled_probe.c" || return 1
    "$bin" "$d/app/probe.exe" -o "$d/app/probe" -r "$2" >"$d/relink.log" 2>&1 || { cat "$d/relink.log"; return 1; }
    (cd "$d/app" && HOME=$d/home ANYWIN_SAVE_MODULES=$d/saved timeout 60 ./probe) >"$d/run1.log" 2>&1
    if ! grep -q '^not loaded error=126' "$d/run1.log" || ! grep -q 'relink with --bundle' "$d/run1.log" ||
        ! cmp -s "$d/saved/late.dll" "$d/app/payload.bin"; then
        sed 's/^/  /' "$d/run1.log"
        return 1
    fi
    "$bin" "$d/app/probe.exe" -o "$d/app/probe2" -r "$2" --bundle "$d/saved/late.dll" >"$d/relink2.log" 2>&1 ||
        { cat "$d/relink2.log"; return 1; }
    (cd "$d/app" && HOME=$d/home timeout 60 ./probe2) >"$d/run2.log" 2>&1
    if ! grep -q '^loaded value=41' "$d/run2.log"; then
        sed 's/^/  /' "$d/run2.log"
        return 1
    fi
    echo "k32_dll_unbundled: $1 ok"
}
run x86_64 "$build/libanywin.o" || { echo "k32_dll_unbundled: x86_64 FAILED"; fails=1; }
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
    run i686 "$build/libanywin32.o" || { echo "k32_dll_unbundled: i686 FAILED"; fails=1; }
else
    echo "k32_dll_unbundled: i686 SKIP (no libanywin32.o or no i686 mingw)"
fi
exit $fails
