#!/usr/bin/env bash
# The save guard against a throwaway save folder: untouched run, then changed, removed and
# new files (names with spaces, a subfolder like FNVPlay). Never touches the real saves.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export SAVEGUARD_SAVES=$work/Saves
guard=$root/tools/saveguard.sh
fail() { echo "saveguard_test: FAIL: $*"; exit 1; }

mkdir -p "$SAVEGUARD_SAVES/FNVPlay"
echo one > "$SAVEGUARD_SAVES/FNVPlay/quicksave.fos"
echo two > "$SAVEGUARD_SAVES/FNVPlay/AUTOSAVE 2.fos"
echo three > "$SAVEGUARD_SAVES/FNVPlay/AUTOSAVE 1.fos"
echo four > "$SAVEGUARD_SAVES/FNVPlay/AUTOSAVE 1.fosx"   # prefix of no other name
touch -d '2026-01-02 03:04:05' "$SAVEGUARD_SAVES/FNVPlay/quicksave.fos"
before=$(cd "$SAVEGUARD_SAVES" && find . -type f -printf '%P %s %T@\n' | sort; find . -type f -print0 | sort -z | xargs -0 sha256sum)

"$guard" snapshot "$work/g1" >/dev/null || fail "snapshot 1"
"$guard" restore "$work/g1" >/dev/null; [[ $? == 0 ]] || fail "untouched run not reported clean"
[[ -f $work/g1/CLEAN ]] || fail "no CLEAN marker"

"$guard" snapshot "$work/g2" >/dev/null || fail "snapshot 2"
echo changed > "$SAVEGUARD_SAVES/FNVPlay/AUTOSAVE 2.fos"
rm "$SAVEGUARD_SAVES/FNVPlay/AUTOSAVE 1.fos"
echo new > "$SAVEGUARD_SAVES/FNVPlay/AUTOSAVE 3.fos"
echo new > "$SAVEGUARD_SAVES/FNVPlay/AUTOSAVE 1.fo"
"$guard" restore "$work/g2" >/dev/null; [[ $? == 1 ]] || fail "changes not reported as restored"
after=$(cd "$SAVEGUARD_SAVES" && find . -type f -printf '%P %s %T@\n' | sort; find . -type f -print0 | sort -z | xargs -0 sha256sum)
[[ $before == "$after" ]] || fail "folder differs after restore"
[[ -f "$work/g2/new/FNVPlay/AUTOSAVE 3.fos" && -f "$work/g2/new/FNVPlay/AUTOSAVE 1.fo" ]] ||
  fail "new files were not moved aside"
"$guard" snapshot "$work/g2" >/dev/null 2>&1 && fail "snapshot over an existing guard"
echo "saveguard_test: ok"
