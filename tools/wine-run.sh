#!/usr/bin/env bash
# wine-run.sh: run a Win32 test program under system Wine in a private prefix
# (~/.cache/fnv_physics-wine), never the game's prefix.   tools/wine-run.sh build/win/x.exe [args]
set -u
export WINEPREFIX=${FNV_PHYSICS_WINEPREFIX:-$HOME/.cache/fnv_physics-wine} WINEDEBUG=-all
mkdir -p "$WINEPREFIX"
exec timeout 300 wine "$@" 2> >(grep -v "radv is not a conformant" >&2)
