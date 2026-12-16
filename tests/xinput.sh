#!/bin/bash
# Set ANYWIN_TEST_UINPUT=1 for the optional virtual device test (see xinput_virtual.py).
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
build=$(realpath "${1:-$root/build}")
probe() {
    local out="$build/xinput$1" cc=$2 rt=$3
    "$cc" -O1 -Wall "$root/tests/xinput_probe.c" -o "$out.exe" -lxinput1_4
    "$build/anywin" "$out.exe" -r "$build/$rt" --static -o "$out"
    if readelf -l "$out" | grep -q INTERP; then echo "unexpected dynamic loader"; exit 1; fi
    ANYWIN_STRICT=1 timeout 15 "$out"
    if [ "${ANYWIN_TEST_UINPUT:-0}" = 1 ]; then
        ANYWIN_STRICT=1 timeout 25 python3 "$root/tests/xinput_virtual.py" "$out"
    fi
}
cc -Wall -O2 -I"$root/runtime" "$root/tests/xinput_events.c" -pthread -o "$build/xinput_events"
"$build/xinput_events"
probe 64 x86_64-w64-mingw32-gcc libanywin.o
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null; then
    probe 32 i686-w64-mingw32-gcc libanywin32.o
fi
