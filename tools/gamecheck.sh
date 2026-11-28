#!/usr/bin/env bash
# gamecheck.sh: fail while the game runs. The deployed DLL is a link into build/, so a build,
# a deploy or a self-test must never happen during a play session.
# The game's process name is not reliable (a mod names its main thread "[FNV] Main"), and
# `pgrep -f FalloutNV` also matches shells that mention it: match the Windows path Wine puts
# in argv[0] instead.
set -u
if ps -eo args= | grep -qiE '^[a-z]:\\.*\\(falloutnv|nvse_loader)\.exe( |$)'; then
  echo "gamecheck: Fallout: New Vegas is running; close it first" >&2
  exit 1
fi
exit 0
