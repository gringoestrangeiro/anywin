#!/bin/bash
# Critical sections, including the x86-64 lock bias and its revocation (runtime/sync.c). Relinks
# tests/core_cs_probe.c for x86-64 and, when the 32-bit runtime and i686 mingw exist, for x86, and
# runs each with biasing on and with ANYWIN_CS_BIAS=0.
# Usage: tests/core_cs.sh [build-dir]     exit 0 PASS, 77 SKIP (no mingw), else FAIL
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/core_cs
status=0

if [ ! -x "$bin" ] || [ ! -f "$build/libanywin.o" ]; then echo "core_cs: run make first" >&2; exit 2; fi
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "core_cs: SKIP (no mingw)" >&2; exit 77; }
rm -rf "$work"; mkdir -p "$work"

run() { # arch, compiler, runtime object
    local arch=$1 cc=$2 rt=$3
    "$cc" -O2 -Wall -o "$work/cs_$arch.exe" "$root/tests/core_cs_probe.c" || { echo "core_cs: $arch compile failed"; status=1; return; }
    if ! "$bin" "$work/cs_$arch.exe" -o "$work/cs_$arch" -r "$rt" >"$work/cs_$arch.relink.log" 2>&1; then
        cat "$work/cs_$arch.relink.log"; echo "core_cs: $arch relink failed"; status=1; return
    fi
    grep -q ', 0 unimplemented' "$work/cs_$arch.relink.log" || { echo "core_cs: $arch unimplemented imports"; status=1; return; }
    for bias in 1 0; do
        log=$work/cs_$arch.bias$bias.log
        ANYWIN_STRICT=1 ANYWIN_CS_BIAS=$bias timeout 120 "$work/cs_$arch" >"$log" 2>&1
        rc=$?
        if [ $rc -ne 0 ] || ! grep -q '^cs_probe: ok' "$log"; then
            grep -v '^ok ' "$log"; echo "core_cs: $arch (bias $bias) FAILED (exit $rc, log $log)"; status=1
        else
            echo "core_cs: $arch (bias $bias) ok ($(grep -c '^ok ' "$log") checks)"
        fi
    done
}

run x64 x86_64-w64-mingw32-gcc "$build/libanywin.o"
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
    run x86 i686-w64-mingw32-gcc "$build/libanywin32.o"
fi
exit $status
