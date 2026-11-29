#!/usr/bin/env bash
# dist.sh: the release archive (DESIGN.md §9, M6 step 5) from a fresh build:
#   Data/NVSE/Plugins/fnv_physics.dll
#   Data/NVSE/Plugins/fnv_physics/{README.md,LICENSE.txt,THIRD-PARTY.md,CHANGELOG.md}
# No PDB and no JSON: the defaults live in the DLL, and a user's own config must never be
# overwritten by an update. Output: dist/fnv_physics-<version>.zip and its SHA-256.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
dll=$root/build/win/fnv_physics.dll
[[ -f $dll ]] || { echo "dist: $dll missing; run make" >&2; exit 1; }
# the version is the one the plugin reports (src/main.cpp kVersion)
version=$(sed -n 's/^constexpr char kVersion\[\] = "\([0-9.]*\)";$/\1/p' "$root/src/main.cpp")
[[ -n $version ]] || { echo "dist: no kVersion in src/main.cpp" >&2; exit 1; }
grep -q "^## $version " "$root/CHANGELOG.md" || { echo "dist: CHANGELOG.md has no $version entry" >&2; exit 1; }
# the DLL must not carry the build folder's path (its PDB is named without it, /PDBALTPATH)
if strings -n 8 "$dll" | grep -qF "$root"; then
  echo "dist: the DLL contains the build path $root" >&2; exit 1
fi

out=$root/dist
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
plugins=$work/Data/NVSE/Plugins
mkdir -p "$plugins/fnv_physics"
cp "$dll" "$plugins/"
cp "$root/README.md" "$root/THIRD-PARTY.md" "$root/CHANGELOG.md" "$plugins/fnv_physics/"
cp "$root/LICENSE" "$plugins/fnv_physics/LICENSE.txt"
mkdir -p "$out"
archive=$out/fnv_physics-$version.zip
rm -f "$archive"
# fixed timestamps and order, so the same build gives the same archive
find "$work" -exec touch -h -d "@$(git -C "$root" log -1 --format=%ct)" {} +
(cd "$work" && find Data -type f | LC_ALL=C sort | zip -q -X -D "$archive" -@)
(cd "$out" && sha256sum "$(basename "$archive")" > "$(basename "$archive").sha256")
echo "dist: $archive"
unzip -l "$archive" | sed -n '4,$p'
cat "$archive.sha256"
