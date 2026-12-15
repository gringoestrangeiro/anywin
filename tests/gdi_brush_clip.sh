#!/bin/bash
# GetObjectType, pattern brushes and brush origin, application clip regions (GetClipRgn /
# ExtSelectClipRgn, in a memory DC and a child window DC), SetPixelV, ExtFloodFill, RoundRect, the
# batch limit, GetNearestColor and GetTextExtentExPointW (tests/gdi_brush_clip_probe.c) on x86_64
# and i686.
# Usage: tests/gdi_brush_clip.sh [build-dir]    exit 0 PASS, 77 SKIP, 1 FAIL
exec "$(dirname "$0")/gdi_probe_run.sh" gdi_brush_clip "${1:-$(cd "$(dirname "$0")/.." && pwd)/build}"
