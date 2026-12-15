#!/bin/bash
# DuplicateHandle between processes (tests/k32_procdup_probe.c): parent -> child with
# DUPLICATE_CLOSE_SOURCE and child -> parent (descriptor exported from the child, source handle
# closed in the child), on x86-64 and x86 when the runtimes exist.
# Usage: tests/k32_procdup.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
[ -x "$bin" ] || { echo "k32_procdup: run make first" >&2; exit 2; }
ran=0
fail=0
for arch in x86_64 i686; do
    cc=$arch-w64-mingw32-gcc
    rt=$build/libanywin.o
    [ $arch = i686 ] && rt=$build/libanywin32.o
    if ! command -v $cc >/dev/null 2>&1 || [ ! -f "$rt" ]; then
        echo "k32_procdup[$arch]: skipped (no $cc or $(basename "$rt"))"
        continue
    fi
    work=$build/k32_procdup_$arch
    rm -rf "$work"
    mkdir -p "$work"
    $cc -O1 -Wall -DCHILD -o "$work/payload.bin" "$root/tests/k32_procdup_probe.c" || { fail=1; continue; }
    $cc -O1 -Wall -o "$work/probe.exe" "$root/tests/k32_procdup_probe.c" || { fail=1; continue; }
    chmod 644 "$work/payload.bin"
    "$bin" "$work/probe.exe" -o "$work/probe" -r "$rt" --program "$work/payload.bin" >"$work/relink.log" 2>&1 ||
        { cat "$work/relink.log"; fail=1; continue; }
    ran=$((ran + 1))
    (cd "$work" && HOME="$work" timeout 60 ./probe) >"$work/run.log" 2>&1
    rc=$?
    if [ $rc -ne 0 ] || ! grep -q '^done fails=0$' "$work/run.log" || grep -q '^FAIL' "$work/run.log"; then
        echo "k32_procdup[$arch]: FAILED (exit $rc)"
        sed 's/^/  /' "$work/run.log" | tail -40
        fail=1
    else
        echo "k32_procdup[$arch]: ok ($(grep -c '^ok ' "$work/run.log") checks)"
    fi
done
[ $fail -ne 0 ] && exit 1
[ $ran -eq 0 ] && { echo "k32_procdup: SKIP (no MinGW toolchain or runtime)"; exit 77; }
exit 0
