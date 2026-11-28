#!/usr/bin/env bash
# stage.sh: refresh stage/, the modlink source tree of our build (listed as an `extra =`
# development tree in the collection's local.conf). Files are links into build/, so a
# rebuild reaches the game without a redeploy; only a changed file list needs `modlink deploy`.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
plugins=$root/stage/game/Data/NVSE/Plugins
mkdir -p "$plugins"
for file in fnv_physics.dll fnv_physics.pdb; do
  [[ -f $root/build/win/$file ]] || { echo "stage: build/win/$file missing; run make" >&2; exit 1; }
  ln -sfn "$root/build/win/$file" "$plugins/$file"
done
echo "stage: $(find "$root/stage" -type l | wc -l) files in stage/"
