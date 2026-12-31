#!/usr/bin/env bash
# Nothing of the game may get out: compares the contents of every file of the game (the PC's copy, or $PB_GAME) with
# everything Git has, in every commit, and with the files of an APK, zip or folder.
#   tools/check-no-game-files.sh [FILE.apk | FOLDER]
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
game=${PB_GAME:-/home/lauro/Games/powerbomberman_linux}
[ -f "$game/pb" ] || { echo "no copy of the game in $game to compare with" >&2; exit 1; }
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
hashes() { find "$1" -type f -size +0 "${@:2}" -print0 | xargs -0 -r git hash-object --no-filters -- | sort -u; }
hashes "$game" ! -name 'pbfix*' ! -name run-pb.sh > "$tmp/game"      # those are ours
{ git rev-list --objects --all | cut -d' ' -f1; git ls-files -s | cut -d' ' -f2; } | sort -u > "$tmp/git"
bad=$(comm -12 "$tmp/game" "$tmp/git" | wc -l)
names=$(git log --all --format= --name-only | sort -u | grep -E '(^|/)(pb|config\.ini|data\.(bin|ini)|.*\.(unx|ogg|dat|zip|keystore|jks|apk))$' || true)
if [ -n "${1-}" ]; then
  if [ -d "$1" ]; then d=$1; else d=$tmp/zip; unzip -q "$1" -d "$d"; fi
  hashes "$d" > "$tmp/out"
  bad=$((bad + $(comm -12 "$tmp/game" "$tmp/out" | wc -l)))
  names+=$(find "$d" -type f | grep -E '/(pb|config\.ini|data\.(bin|ini)|.*\.(unx|ogg|dat|keystore|jks))$' || true)
fi
[ "$bad" = 0 ] && [ -z "$names" ] || { echo "GAME FILES OR KEYS: $bad by content; by name: ${names:-none}" >&2; exit 1; }
echo "no game files ($(wc -l < "$tmp/game") files of the game compared${1:+, with $(basename "$1") too})"
