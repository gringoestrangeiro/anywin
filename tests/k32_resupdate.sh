#!/bin/bash
# BeginUpdateResource / UpdateResource / EndUpdateResource (tests/k32_resupdate_probe.c): the probe,
# built with tests/k32_resupdate.rc, rewrites copies of PE32+ and PE32 templates (the probe built for
# each architecture, stripped and not, with and without resources; the unstripped one has discardable
# debug sections after .reloc) and checks the result by parsing it: resources, directory order, section
# layout, base relocations moved intact after .rsrc, the overlay kept, the checksum. The file it leaves
# (updated.exe, the x86-64 probe with a new RT_RCDATA 1) is then relinked by anywin and run, which reads
# that resource back through FindResource; with ANYWIN_TEST_WINE=1 and wine installed, it is also run
# under Wine. Built for x86-64 and, when the toolchain and libanywin32.o exist, x86.
# Usage: tests/k32_resupdate.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/k32_resupdate
[ -x "$bin" ] || { echo "k32_resupdate: run make first" >&2; exit 2; }
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "k32_resupdate: SKIP (no mingw)"; exit 77; }
rm -rf "$work"
mkdir -p "$work/tmpl"
fails=0

# templates: the probe for each architecture with the .rc resources (stripped and not) and without
tmpls=
for a in x86_64 i686; do
    command -v $a-w64-mingw32-gcc >/dev/null 2>&1 || continue
    (cd "$root/tests" && $a-w64-mingw32-windres -o "$work/tmpl/rc_$a.o" k32_resupdate.rc) || { echo "k32_resupdate: windres failed"; exit 1; }
    $a-w64-mingw32-gcc -O1 -Wall -o "$work/tmpl/probe_$a.exe" "$root/tests/k32_resupdate_probe.c" "$work/tmpl/rc_$a.o" \
        || { echo "k32_resupdate: $a compile failed"; exit 1; }
    $a-w64-mingw32-gcc -O1 -s -o "$work/tmpl/plain_$a.exe" "$root/tests/k32_resupdate_probe.c" || exit 1
    cp "$work/tmpl/probe_$a.exe" "$work/tmpl/s_probe_$a.exe"
    $a-w64-mingw32-strip "$work/tmpl/s_probe_$a.exe" || exit 1
done

run() { # run ARCH RUNTIME
    local d=$work/$1 t
    mkdir -p "$d"
    "$bin" "$work/tmpl/probe_$1.exe" -o "$d/probe" -r "$2" >"$d/relink.log" 2>&1 || { cat "$d/relink.log"; return 1; }
    if grep -q "not implemented" "$d/relink.log"; then
        grep "not implemented" "$d/relink.log"
        return 1
    fi
    local args=""
    for t in s_probe_x86_64 plain_x86_64 probe_x86_64 s_probe_i686 plain_i686 probe_i686; do
        [ -f "$work/tmpl/$t.exe" ] && { cp "$work/tmpl/$t.exe" "$d/"; args="$args $t.exe"; }
    done
    (cd "$d" && timeout 120 ./probe $args) >"$d/run.log" 2>&1
    local rc=$?
    if [ $rc -ne 0 ] || ! grep -q '^done fails=0$' "$d/run.log"; then
        sed 's/^/  /' "$d/run.log" | grep -v '^  ok '
        return 1
    fi
    echo "k32_resupdate: $1 ok ($(grep -c '^ok ' "$d/run.log") checks)"
    # the rewritten x86-64 probe: relinked by anywin, it reads its new resource back
    "$bin" "$d/updated.exe" -o "$d/updated" -r "$build/libanywin.o" >"$d/updated.relink.log" 2>&1 \
        || { cat "$d/updated.relink.log"; echo "k32_resupdate: relink of the rewritten exe failed"; return 1; }
    local out
    out=$(cd "$d" && timeout 60 ./updated --child 2>&1)
    [ "$out" = "child: child-payload" ] || { echo "  rewritten exe printed: $out"; return 1; }
    echo "k32_resupdate: $1 rewritten exe relinked and read its resource"
    if [ "${ANYWIN_TEST_WINE:-0}" = 1 ] && command -v wine >/dev/null 2>&1; then
        out=$(cd "$d" && WINEDEBUG=-all timeout 120 wine updated.exe --child 2>/dev/null | tr -d '\r')
        [ "$out" = "child: child-payload" ] || { echo "  rewritten exe under wine printed: $out"; return 1; }
        echo "k32_resupdate: $1 rewritten exe runs under wine"
    fi
}
run x86_64 "$build/libanywin.o" || { echo "k32_resupdate: x86_64 FAILED"; fails=1; }
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
    run i686 "$build/libanywin32.o" || { echo "k32_resupdate: i686 FAILED"; fails=1; }
else
    echo "k32_resupdate: i686 SKIP (no libanywin32.o or no i686 mingw)"
fi
exit $fails
