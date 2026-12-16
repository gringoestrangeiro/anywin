#!/bin/bash
# Shlwapi filename, extension and drive helpers on x86-64 and x86.
exec "$(dirname "$0")/probe_both.sh" shlwapi_paths "$@" -- -lshlwapi
