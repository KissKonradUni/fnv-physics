#!/usr/bin/env bash
# saveguard.sh: protect the owner's saves around a game launch (CLAUDE.md, DESIGN.md §8).
#
#   saveguard.sh snapshot <guard-dir>   copy the save folder and record hashes (before launch)
#   saveguard.sh restore  <guard-dir>   after the game has exited: compare every file, restore
#                                       changed or missing ones byte for byte from the copy,
#                                       move files that did not exist before into
#                                       <guard-dir>/new/ (nothing is ever deleted), re-verify
#
# Exit status of `restore`: 0 saves untouched, 1 changes found and undone (report printed),
# 2 the saves could not be brought back to the snapshot (stop and tell the owner).
# The game INIs are modlink's links into its profile tree: they are hashed and reported, not
# restored (modlink regenerates them).
#
# SAVEGUARD_SAVES overrides the save folder (used by the guard's own test, tools/saveguard-test.sh).
set -u
LC_ALL=C

die() { echo "saveguard: $*" >&2; exit 2; }

saves_dir() {
  if [[ -n ${SAVEGUARD_SAVES:-} ]]; then echo "$SAVEGUARD_SAVES"; return; fi
  # modlink's home: $MODLINK_HOME, as modlink itself reads it, else the old install location
  local env=${MODLINK_HOME:-$HOME/.local/bin/modlink-bin}/var/falloutnv/install.env prefix
  prefix=$(sed -n 's/^prefix *= *//p' "$env" 2>/dev/null)
  [[ -n $prefix ]] || die "no prefix in $env (run modlink detect)"
  echo "$prefix/drive_c/users/steamuser/Documents/My Games/FalloutNV/Saves"
}

# sha256 and relative path of every regular file below $1, sorted
manifest() { (cd "$1" && find . -type f -print0 | sort -z | xargs -0 -r sha256sum); }

game_running() { ! "$(dirname "$0")/gamecheck.sh" 2>/dev/null; }

cmd=${1:-}; guard=${2:-}
[[ -n $cmd && -n $guard ]] || die "usage: saveguard.sh snapshot|restore <guard-dir>"
saves=$(saves_dir)
[[ -d $saves ]] || die "no save folder at $saves"
inis=$(dirname "$saves")

case $cmd in
snapshot)
  [[ ! -e $guard ]] || die "$guard already exists"
  mkdir -p "$guard"
  cp -a -- "$saves" "$guard/saves" || die "copy failed"
  manifest "$saves" > "$guard/saves.sha256"
  manifest "$guard/saves" | cmp -s - "$guard/saves.sha256" ||
    die "the copy differs from the save folder (was the game writing?)"
  (cd "$inis" && sha256sum -- *.ini 2>/dev/null) > "$guard/ini.sha256"
  echo "$saves" > "$guard/source"
  echo "saveguard: $(wc -l < "$guard/saves.sha256") save files copied to $guard"
  ;;
restore)
  [[ -f $guard/saves.sha256 && -d $guard/saves ]] || die "$guard is not a snapshot"
  [[ $(cat "$guard/source") == "$saves" ]] || die "$guard was taken of another folder"
  game_running && die "the game is still running; restore after it exits"
  manifest "$saves" > "$guard/after.sha256"
  if cmp -s "$guard/saves.sha256" "$guard/after.sha256"; then
    (cd "$inis" && sha256sum -c --quiet "$guard/ini.sha256" >/dev/null 2>&1) ||
      echo "saveguard: note: a game INI changed during the run (modlink profile file)"
    touch "$guard/CLEAN"
    echo "saveguard: saves untouched"
    exit 0
  fi
  echo "saveguard: the save folder changed during the run:"
  report=$guard/report.txt
  : > "$report"
  # changed or missing files: restore from the copy, keeping its times
  while read -r hash path; do
    if [[ ! -f $saves/$path ]]; then
      echo "  restored (was removed): $path" | tee -a "$report"
    elif [[ $(sha256sum < "$saves/$path" | cut -d' ' -f1) != "$hash" ]]; then
      echo "  restored (was changed): $path" | tee -a "$report"
    else
      continue
    fi
    mkdir -p "$(dirname "$saves/$path")"
    cp -a -- "$guard/saves/$path" "$saves/$path" || echo "  FAILED to restore $path" | tee -a "$report"
  done < "$guard/saves.sha256"
  # files that did not exist before: moved aside, never deleted
  # (a manifest line is 64 hex digits, two spaces, the path)
  cut -c67- "$guard/saves.sha256" > "$guard/paths"
  (cd "$saves" && find . -type f -print0 | sort -z) | while IFS= read -r -d '' path; do
    grep -qxF -- "$path" "$guard/paths" && continue
    mkdir -p "$(dirname "$guard/new/$path")"
    mv -- "$saves/$path" "$guard/new/$path" && echo "  moved aside (new): $path -> $guard/new/" |
      tee -a "$report"
  done
  manifest "$saves" > "$guard/restored.sha256"
  if cmp -s "$guard/saves.sha256" "$guard/restored.sha256"; then
    echo "saveguard: saves restored to the snapshot exactly"
    exit 1
  fi
  echo "saveguard: SAVES DIFFER FROM THE SNAPSHOT AFTER RESTORING; the copy is in $guard/saves" >&2
  exit 2
  ;;
*) die "unknown command $cmd" ;;
esac
