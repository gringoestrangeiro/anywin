#!/bin/bash
# Window menu bars (tests/user32_menubar_probe.c + .rc): the geometry checks, then the bar driven with
# xdotool under Xvfb: click, move across the bar, commands on the bar, Alt / F10 / Alt+letter, Esc,
# a grayed item, a submenu filled in WM_INITMENUPOPUP, hover and tracking highlight colours, and the
# WM_*MENU* messages. Built for x86-64 and, when the toolchain and libanywin32.o exist, x86.
# Usage: tests/user32_menubar.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL, 2 setup error
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
work=$build/user32_menubar
[ -x "$bin" ] || { echo "user32_menubar: run make first" >&2; exit 2; }
for t in x86_64-w64-mingw32-gcc x86_64-w64-mingw32-windres xvfb-run xdotool import magick; do
    command -v "$t" >/dev/null 2>&1 || { echo "user32_menubar: SKIP (no $t)"; exit 77; }
done
rm -rf "$work"
mkdir -p "$work"

cat >"$work/drive.sh" <<'INNER'
#!/bin/bash
# runs inside xvfb-run (no window manager): drive.sh DIR
d=$1
log=$d/gui.log
"$d/probe" run >>"$log" 2>&1 &
pid=$!
wait_line() { # the line must appear in the section of the current step
    for _ in $(seq 1 60); do
        awk -v m="== $step" '$0 == m {on = 1; next} on' "$log" | grep -qx "$1" && return 0
        kill -0 "$pid" 2>/dev/null || return 1
        sleep 0.1
    done
    return 1
}
mark() { step=$1; sleep 0.3; echo "== $1" >>"$log"; }
for _ in $(seq 1 100); do grep -qx ready "$log" 2>/dev/null && break; sleep 0.1; done
sleep 0.5
# centre of bar item $1
item() { awk -v i="$1" '$1 == "item" && $2 == i {print int(($3 + $5) / 2), int(($4 + $6) / 2)}' "$log"; }
left() { awk -v i="$1" '$1 == "item" && $2 == i {print $3}' "$log"; }
click_at() { xdotool mousemove "$1" "$2"; sleep 0.2; xdotool click 1; sleep 0.4; }
key() { xdotool key "$@"; sleep 0.3; }
bottom=70

mark hover
xdotool mousemove $(item 1); sleep 0.5
import -window root "$d/hover.png"
xdotool mousemove 200 250; sleep 0.3
import -window root "$d/nohover.png"
mark client
click_at 60 80
wait_line "click 10 10"
mark click
click_at $(item 0)
import -window root "$d/open.png"
click_at $(($(left 0) + 40)) $((bottom + 13))
wait_line "command 101"
mark switch
click_at $(item 0)
xdotool mousemove $(item 1); sleep 0.4
click_at $(($(left 1) + 40)) $((bottom + 33))
wait_line "command 302"
mark barcommand
click_at $(item 2)
wait_line "command 400"
mark altletter
key alt+f
key Down
key Return
wait_line "command 102"
mark alt
key Alt_L
import -window root "$d/alt.png"
key Right
key Down
key Return
wait_line "command 301"
mark f10
key F10
key Right
key Right
key Return
wait_line "command 400"
mark help
key alt+question
key a
wait_line "command 501"
mark escape
click_at $(item 0)
key Escape
key Escape
key k
wait_line "char k"
mark toggle
click_at $(item 0)
click_at $(item 0)
key k
wait_line "char k"
mark outside
click_at $(item 0)
click_at 300 300
key k
wait_line "char k"
mark grayed
key alt+f
key s
key Escape
key Escape
key k
wait_line "char k"
mark submenu
key alt+f
key r
key Return
wait_line "command 201"
mark drag
xdotool mousemove $(item 1); sleep 0.2
xdotool mousedown 1; sleep 0.4
xdotool mousemove $(($(left 1) + 40)) $((bottom + 13)); sleep 0.2
xdotool mouseup 1; sleep 0.3
wait_line "command 301"
mark quit
key q
for _ in $(seq 1 50); do kill -0 "$pid" 2>/dev/null || break; sleep 0.1; done
kill -0 "$pid" 2>/dev/null && { kill "$pid"; echo HUNG >>"$log"; }
wait "$pid"
echo "EXIT=$?" >>"$log"
INNER
chmod +x "$work/drive.sh"

fails=0
bad() { echo "  FAIL $1"; ok=0; }
# the lines the probe printed during step $1
section() { awk -v m="== $1" '$0 == m {on = 1; next} /^== / {on = 0} on' "$log"; }
expect() { # STEP LINE...: exactly these lines
    local step=$1
    shift
    [ "$(section "$step")" = "$(printf '%s\n' "$@")" ] || { bad "$step"; section "$step" | sed 's/^/      /'; }
}
commands() { # STEP ID: the only command of the step ('' for none)
    [ "$(section "$1" | grep '^command ' | tr '\n' ' ')" = "${2:+command $2 }" ] ||
        { bad "$1: command ${2:-none}"; section "$1" | sed 's/^/      /'; }
}
has_colour() { magick "$1" -crop 400x20+50+50 -depth 8 txt:- 2>/dev/null | grep -qi "#$2"; }

run() { # run ARCH RUNTIME
    local d=$work/$1 ok=1
    mkdir -p "$d/home"
    (cd "$root/tests" && $1-w64-mingw32-windres -o "$d/res.o" user32_menubar.rc) || return 1
    $1-w64-mingw32-gcc -O1 -Wall -o "$d/probe.exe" "$root/tests/user32_menubar_probe.c" "$d/res.o" \
        -luser32 -lgdi32 || return 1
    "$bin" "$d/probe.exe" -o "$d/probe" -r "$2" >"$d/relink.log" 2>&1 || { cat "$d/relink.log"; return 1; }
    if grep -q "not implemented" "$d/relink.log"; then
        grep "not implemented" "$d/relink.log"
        return 1
    fi
    (cd "$d" && HOME=$d/home timeout 60 xvfb-run -a -s "-screen 0 800x600x24" ./probe) >"$d/run.log" 2>&1
    local rc=$?
    if [ $rc -ne 0 ] || ! grep -q '^done fails=0$' "$d/run.log"; then
        sed 's/^/  /' "$d/run.log"
        return 1
    fi
    log=$d/gui.log
    (cd "$d" && HOME=$d/home timeout 120 xvfb-run -a -s "-screen 0 800x600x24" "$work/drive.sh" "$d") \
        >"$d/xvfb.log" 2>&1
    grep -qx 'EXIT=0' "$log" || bad "exit status"
    expect client "click 10 10"
    expect click "enter 0" "initmenu bar" "select bar 0 popup" "initpopup file 0" "select file 101" \
        "uninit file" "select closed" "exit 0" "command 101"
    commands switch 302
    [ "$(section switch | grep '^initpopup\|^uninit' | tr '\n' ,)" = \
        "initpopup file 0,uninit file,initpopup edit 1,uninit edit," ] || bad "switch: popups"
    expect barcommand "enter 0" "initmenu bar" "select bar 400" "select closed" "exit 0" "command 400"
    commands altletter 102
    commands alt 301
    commands f10 400
    commands help 501
    section help | grep -qx 'initpopup help 4' || bad "help popup"
    for s in escape toggle outside grayed; do
        commands $s ''
        section $s | grep -qx 'exit 0' || bad "$s: menu mode left"
        section $s | grep -qx 'char k' || bad "$s: keys reach the window again"
    done
    section toggle | grep -q '^click ' && bad "toggle: click reached the client area"
    commands submenu 201
    section submenu | grep -qx 'initpopup recent 4' || bad "submenu popup"
    commands drag 301
    grep -a '^char ' "$log" | grep -avx 'char [kq]' | grep -q . && bad "a menu key's WM_CHAR reached the window"
    has_colour "$d/hover.png" CCE8FF || bad "hover highlight"
    has_colour "$d/nohover.png" CCE8FF && bad "hover highlight stays"
    has_colour "$d/open.png" 0078D7 || bad "highlight of the open item"
    has_colour "$d/alt.png" 0078D7 || bad "highlight after Alt"
    [ $ok = 1 ] || return 1
    echo "user32_menubar: $1 ok ($(grep -c '^ok ' "$d/run.log") checks and the interaction)"
}
run x86_64 "$build/libanywin.o" || { echo "user32_menubar: x86_64 FAILED"; fails=1; }
if [ -f "$build/libanywin32.o" ] && command -v i686-w64-mingw32-gcc >/dev/null 2>&1; then
    run i686 "$build/libanywin32.o" || { echo "user32_menubar: i686 FAILED"; fails=1; }
else
    echo "user32_menubar: i686 SKIP (no libanywin32.o or no i686 mingw)"
fi
exit $fails
