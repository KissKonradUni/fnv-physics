#!/usr/bin/env bash
# selftest.sh: run a self-test script in the game (src/selftest.h), headless, under the save
# guard (tools/saveguard.sh). Output: captures/selftest-<time>-<script>/ with result, the
# plugin log, launch.log and shots/*.png.
#
#   tools/selftest.sh [--timeout <seconds>] [--size <W>x<H>] [--release <recipe>] <script>
#
# --release tests an installed release archive instead of the build: the collection must deploy
# that recipe and not our stage/ (comment out the `extra` line in local.conf), and the game's
# fnv_physics.dll must be a link into the recipe's staged tree.
# --size sets the game's render size for this run only (default 1920x1080; `profile` keeps the
# profile's INI size). The plugin answers the game's INI read in memory; no file changes.
set -u
LC_ALL=C
root=$(cd "$(dirname "$0")/.." && pwd)
timeout=600
size=1920x1080
release=
while [[ $# -gt 0 ]]; do
  case $1 in
    --timeout) timeout=${2:?seconds}; shift 2 ;;
    --size) size=${2:?WxH or profile}; shift 2 ;;
    --release) release=${2:?recipe id}; shift 2 ;;
    -*) echo "selftest: unknown option $1" >&2; exit 2 ;;
    *) break ;;
  esac
done
script=${1:?usage: selftest.sh [--timeout <seconds>] [--size <W>x<H>] [--release <recipe>] <script>}
[[ $size == profile ]] && size=
script=$(realpath -- "$script")
[[ -f $script ]] || { echo "selftest: no script $script" >&2; exit 2; }

"$root/tools/gamecheck.sh" || exit 2
blocked=$root/captures/save-guard/BLOCKED
if [[ -e $blocked ]]; then
  echo "selftest: a previous run could not restore the saves ($(cat "$blocked")); the owner must look first" >&2
  exit 2
fi
# what is deployed must be what is tested (modlink records the sources it linked)
state=$HOME/.local/state/modlink/falloutnv-22490
if [[ -n $release ]]; then
  if grep -qxF -- "$root/stage" "$state/sources" 2>/dev/null; then
    echo "selftest: --release, but $root/stage is deployed and would win: comment out its" \
         "'extra' line in local.conf and run modlink deploy" >&2
    exit 2
  fi
  staged=$(grep -m1 "/staged/$release\$" "$state/sources" 2>/dev/null)
  [[ -n $staged ]] || { echo "selftest: recipe $release is not deployed" >&2; exit 2; }
  deployed=$(awk -F'\t' '$1 == "L" && tolower($2) ~ /\/data\/nvse\/plugins\/fnv_physics\.dll$/ {print $2; exit}' "$state/manifest")
  target=$(readlink -f -- "$deployed" 2>/dev/null)
  if [[ $target != "$staged"/* ]]; then
    echo "selftest: the game's fnv_physics.dll ($target) is not from recipe $release" >&2
    exit 2
  fi
  echo "selftest: release test of $release: $target"
elif ! grep -qxF -- "$root/stage" "$state/sources" 2>/dev/null; then
  echo "selftest: $root/stage is not deployed: add 'extra = $root/stage' to the collection's" \
       "local.conf and run modlink deploy" >&2
  exit 2
fi

stamp=$(date +%Y%m%d-%H%M%S)
name=$(basename "$script" .txt)
run=$root/captures/selftest-$stamp-$name
guard=$root/captures/save-guard/$stamp
mkdir -p "$run"
"$root/tools/saveguard.sh" snapshot "$guard" || exit 2

finish() {
  # the game and everything of the launch session must be gone before the saves are compared
  if [[ -n ${sid:-} ]]; then
    pkill -TERM -s "$sid" 2>/dev/null
    for _ in $(seq 40); do pgrep -s "$sid" >/dev/null || break; sleep 0.25; done
    pkill -KILL -s "$sid" 2>/dev/null
  fi
  for _ in $(seq 60); do "$root/tools/gamecheck.sh" 2>/dev/null && break; sleep 0.5; done
  "$root/tools/saveguard.sh" restore "$guard" | tee "$run/saveguard.txt"
  local status=${PIPESTATUS[0]}
  if [[ $status == 2 ]]; then
    echo "$guard" > "$blocked"
    echo "selftest: SAVE GUARD FAILED; further runs are blocked until the owner checks $guard" >&2
  fi
  # keep the three newest clean guards; anything else stays for the owner
  ls -1d "$root"/captures/save-guard/*/ 2>/dev/null | sort | while read -r dir; do
    [[ -f $dir/CLEAN ]] && echo "$dir"
  done | head -n -3 | xargs -r rm -rf --
}
trap finish EXIT
trap 'exit 130' INT TERM

echo "selftest: $name -> $run (timeout ${timeout}s, size ${size:-profile})"
FNV_PHYSICS_SELFTEST=$script FNV_PHYSICS_OUT=$run FNV_PHYSICS_SIZE=$size \
  setsid modlink play --headless > "$run/launch.log" 2>&1 &
pid=$!
sleep 0.5
sid=$(ps -o sid= -p "$pid" 2>/dev/null | tr -d ' ')
elapsed=0
while kill -0 "$pid" 2>/dev/null; do
  if (( elapsed >= timeout )); then
    echo "selftest: timeout after ${timeout}s" | tee -a "$run/launch.log"
    break
  fi
  sleep 1; elapsed=$((elapsed + 1))
done

for bmp in "$run"/shots/*.bmp; do
  [[ -f $bmp ]] || continue
  ffmpeg -loglevel error -y -i "$bmp" "${bmp%.bmp}.png" && rm -f -- "$bmp"
done
result=$(cat "$run/result" 2>/dev/null || echo "fail: no result (the plugin did not finish)")
echo "selftest: $result"
[[ $result == ok ]]
