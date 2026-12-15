#!/bin/bash
# DirectWrite custom font collections, local font file loader methods and glyph run analysis
# (tests/dwrite_custom_probe.c), on x86-64 and x86.
# Usage: tests/dwrite_custom.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL
exec "$(dirname "$0")/probe_both.sh" dwrite_custom "$@" -- -ldwrite
