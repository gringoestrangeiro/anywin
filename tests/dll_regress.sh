#!/bin/bash
# DLL-support regression over every sample .exe that is available (no sibling DLLs, so the DLL
# machinery must be invisible): for each exe,
#   1. `--list` import statuses (ok/MISS) are identical with and without --no-dlls,
#   2. relinking works in both modes (and with the reference tool, when given),
#   3. running the relinked programs (private Xvfb, private HOME, no network, 3 s timeout, retry asymmetric timeouts at 12 s, stdin
#      closed, output files capped at 2 MiB) gives the same exit status and the same normalized stdout/stderr in every mode.
# Optional: ANYWIN_REF_BUILD=<dir with anywin + libanywin.o of an older tree> adds that tool/runtime
# as a third, reference mode (differential test against the pre-DLL implementation).
# Corpus: ANYWIN_CORPUS (default: *.exe in the repo root and in build/); exes that are also test
# DLL fixtures are not included. Exit 77 (SKIP) when no exe or no Xvfb is found.
# Usage: tests/dll_regress.sh [build-dir]
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
if [ -z "${DLLREG_INNER:-}" ]; then
    command -v xvfb-run >/dev/null 2>&1 || { echo "dll_regress: SKIP (no xvfb-run)"; exit 77; }
    DLLREG_INNER=1 exec xvfb-run -a "$0" "$@"
fi
build=${1:-$root/build}
case $build in /*) ;; *) build=$PWD/$build ;; esac
bin=$build/anywin
rt=$build/libanywin.o
ref=${ANYWIN_REF_BUILD:-}
work=$build/dll_regress
rm -rf "$work"; mkdir -p "$work"
[ -x "$bin" ] && [ -f "$rt" ] || { echo "dll_regress: run make first" >&2; exit 2; }

if [ -n "${ANYWIN_CORPUS:-}" ]; then
    mapfile -t exes < <(find "$ANYWIN_CORPUS" -maxdepth 1 -name '*.exe' | sort)
else
    mapfile -t exes < <(ls "$root"/*.exe "$root"/build/*.exe 2>/dev/null | sort -u)
fi
[ ${#exes[@]} -gt 0 ] || { echo "dll_regress: SKIP (no .exe corpus)"; exit 77; }

norm() { # normalize run output: digits/hex/paths/timing are not behavior
    # Windows temporary directories may have a random four-hex-digit basename.
    # Keep the DLL name so a different module still fails the comparison.
    sed -E 's#(\\[Tt][Mm][Pp]\\)[0-9a-fA-F]{4}\.tmp\\#\1TMP.tmp\\#g; s/0x[0-9a-fA-F]+/0xN/g; s/=[0-9a-fA-F]+\b/=N/g; s/[0-9]+/N/g; s#/tmp/[^ :"]*#TMP#g; s#[/\\\\](new|nodll|ref)([/\\\\]|$)#/MODE\2#g' | sort
}
if unshare -rn true 2>/dev/null; then NONET="unshare -rn"; else NONET=""; fi
runit() { # elf outprefix
    local home; home=$(dirname "$1")/home; rm -rf "$home"; mkdir -p "$home/.config"  # .../<mode>/home: normalized like the program path
    # ulimit -f: a program that loops on EOF (stdin is closed) can print gigabytes in 3 s; cap each
    # output file at 2 MiB (the writer gets SIGXFSZ, the same way in every mode)
    # each run has its own working directory (its mode dir): checks of different exes go on in
    # parallel, and programs create files with fixed relative names
    (cd "$(dirname "$1")" && ulimit -f 2048 && HOME=$home ANYWIN_STRICT=0 timeout -k 1 "${3:-3}" setsid $NONET "$1" </dev/null >"$2.out" 2>"$2.err"; echo $? >"$2.rc") 2>/dev/null
    norm <"$2.out" >"$2.nout"; norm <"$2.err" >"$2.nerr"
}

# check_one EXE: all checks for one exe; the verdict line goes to $work/<name>/verdict
check_one() {
    local exe=$1 name d bad modes new_rc nodll_rc m rc
    name=$(basename "$exe" .exe)
    d=$work/$name; mkdir -p "$d/new" "$d/nodll" "$d/ref"   # same file name in every mode dir: programs print their own path
    bad=""
    # Let the relinker choose the matching x86 or x86-64 runtime for each input.
    # 1. --list statuses
    "$bin" --list "$exe" 2>&1 | grep -E '^(ok|MISS) ' | sort >"$d/list.new"
    "$bin" --no-dlls --list "$exe" 2>&1 | grep -E '^(ok|MISS) ' | sort >"$d/list.nodll"
    cmp -s "$d/list.new" "$d/list.nodll" || bad="$bad list-differs-with---no-dlls"
    modes="new nodll"
    # 2. relink
    "$bin" "$exe" -o "$d/new/$name" >"$d/new.relink" 2>&1; new_rc=$?
    "$bin" --no-dlls "$exe" -o "$d/nodll/$name" >"$d/nodll.relink" 2>&1; nodll_rc=$?
    if [ $new_rc -ne 0 ] && [ $nodll_rc -ne 0 ]; then
        # does not relink even without DLL support: an existing limitation, not a DLL regression
        printf 'SKIP %-26s does not relink even with --no-dlls (see %s)\n' "$name" "$d/nodll.relink" >"$d/verdict"
        return
    fi
    [ $new_rc -eq 0 ] || bad="$bad relink-new-failed"
    [ $nodll_rc -eq 0 ] || bad="$bad relink-nodll-failed"
    if [ -n "$ref" ]; then
        "$ref/anywin" "$exe" -o "$d/ref/$name" >"$d/ref.relink" 2>&1 || bad="$bad relink-ref-failed"
        "$ref/anywin" --list "$exe" 2>&1 | grep -E '^(ok|MISS) ' | sort >"$d/list.ref"
        cmp -s "$d/list.new" "$d/list.ref" || bad="$bad list-differs-from-ref"
        modes="$modes ref"
    fi
    # the default relink must have found nothing to embed
    grep -q ' dll' "$d/new.relink" && grep -Eq ', [1-9][0-9]* dlls\)' "$d/new.relink" && bad="$bad unexpected-dlls-embedded"
    # 3. behavior. The modes of one exe run one after the other: a program may use fixed global
    # names (files under Z:\tmp = /tmp, named pipes, named objects), so two copies would collide.
    if [ -z "$bad" ]; then
        for m in $modes; do runit "$d/$m/$name" "$d/$m.run"; done
        # A short deadline can split two otherwise identical runs under CPU contention.
        # Retry every mode together only if some, but not all, hit the deadline.
        local timed=0 finished=0
        for m in $modes; do
            if [ "$(cat "$d/$m.run.rc")" = 124 ]; then timed=1; else finished=1; fi
        done
        if [ "$timed" = 1 ] && [ "$finished" = 1 ]; then
            for m in $modes; do runit "$d/$m/$name" "$d/$m.run" 12; done
        fi
        for m in nodll ref; do
            [ -f "$d/$m.run.rc" ] || continue
            [ "$(cat "$d/new.run.rc")" = "$(cat "$d/$m.run.rc")" ] || bad="$bad exit-status-differs-from-$m($(cat "$d/new.run.rc") vs $(cat "$d/$m.run.rc"))"
            cmp -s "$d/new.run.nout" "$d/$m.run.nout" || bad="$bad stdout-differs-from-$m"
            cmp -s "$d/new.run.nerr" "$d/$m.run.nerr" || bad="$bad stderr-differs-from-$m"
        done
    fi
    rc=$(cat "$d/new.run.rc" 2>/dev/null || echo -)
    if [ -n "$bad" ]; then
        printf 'FAIL %-26s%s\n' "$name" "$bad" >"$d/verdict"
    else
        printf 'PASS %-26s rc=%s (%s)\n' "$name" "$rc" "$modes" >"$d/verdict"
    fi
}

# the exes are independent: check several at once (most of the time is the 3 s run timeout)
# (half the CPUs: timing-sensitive probes must stay well inside the 3 s limit)
ncpu=$(nproc 2>/dev/null || echo 4)
jobs_max=${DLLREG_JOBS:-$(( ncpu > 1 ? ncpu / 2 : 1 ))}
for exe in "${exes[@]}"; do
    while [ "$(jobs -rp | wc -l)" -ge "$jobs_max" ]; do wait -n; done
    check_one "$exe" &
done
wait

fail=0; n=0; nskip=0
for exe in "${exes[@]}"; do
    v=$(cat "$work/$(basename "$exe" .exe)/verdict" 2>/dev/null || echo "FAIL $(basename "$exe" .exe) no-verdict")
    echo "$v"
    n=$((n + 1))
    case $v in FAIL*) fail=$((fail + 1)) ;; SKIP*) nskip=$((nskip + 1)) ;; esac
done
echo "---- $n exes, $fail failed, $nskip not relinkable"
[ $fail -eq 0 ]
