#!/bin/bash
# shell32 SHGetFileInfo, shlwapi PathAddBackslash / PathQuoteSpaces / PathCompactPath, ole32 OleCreate /
# OleSetContainedObject / DoDragDrop, oleaut32 DispGetParam, the gdiplus object destructors, comdlg32
# ChooseFontW, msvcrt abs / _itow and kernel32 WriteConsoleA (see tests/win32_shell_misc_probe.c).
# The font chooser is a stand-in `zenity` script on PATH: no dialog opens.
# Built for x86-64 and, when the toolchain and libanywin32.o exist, x86.
# Usage: tests/win32_shell_misc.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/win32_shell_misc
[ -x "$bin" ] || { echo "win32_shell_misc: run make first" >&2; exit 2; }
command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1 || { echo "win32_shell_misc: SKIP (no mingw)"; exit 77; }
rm -rf "$work"
mkdir -p "$work/bin"
cat >"$work/bin/zenity" <<'END'
#!/bin/sh
# cancels when asked to start from the face "CancelMe", else picks a fixed font
case "$*" in
*"--file-filter=Scripts | *.bat *.cmd"*) echo "$PWD/picked.cmd" ;;
*--file-selection*) exit 1 ;;
*CancelMe*) exit 1 ;;
*) echo "DejaVu Serif Bold Italic 18" ;;
esac
END
chmod +x "$work/bin/zenity"
fails=0
run() { # run ARCH RUNTIME
    local d=$work/$1 home
    mkdir -p "$d"
    $1-w64-mingw32-gcc -O1 -Wall -fno-builtin -o "$d/probe.exe" "$root/tests/win32_shell_misc_probe.c" \
        -lshell32 -lshlwapi -lole32 -loleaut32 -lgdiplus -lcomdlg32 -ladvapi32 -luser32 -lgdi32 -luuid || return 1
    "$bin" "$d/probe.exe" -o "$d/probe" -r "$2" >"$d/relink.log" 2>&1 || { cat "$d/relink.log"; return 1; }
    if grep -q "not implemented" "$d/relink.log"; then
        grep "not implemented" "$d/relink.log"
        return 1
    fi
    home=$(mktemp -d "$d/home.XXXXXX")
    (cd "$d" && HOME=$home PATH="$work/bin:$PATH" timeout 60 ./probe) >"$d/run.log" 2>&1
    local rc=$?
    if [ $rc -ne 0 ] || ! grep -q '^done fails=0$' "$d/run.log" || ! grep -q '^console-a ok$' "$d/run.log"; then
        sed 's/^/  /' "$d/run.log"
        return 1
    fi
    echo "win32_shell_misc: $1 ok ($(grep -c '^ok ' "$d/run.log") checks)"
}
run x86_64 "$build/libanywin.o" || { echo "win32_shell_misc: x86_64 FAILED"; fails=1; }
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
    run i686 "$build/libanywin32.o" || { echo "win32_shell_misc: i686 FAILED"; fails=1; }
else
    echo "win32_shell_misc: i686 SKIP (no libanywin32.o or no i686 mingw)"
fi
exit $fails
