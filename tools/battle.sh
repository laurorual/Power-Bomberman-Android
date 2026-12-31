#!/usr/bin/env bash
# T2: starts the game and goes to a quick battle (3 bots), whatever screen it begins with.   tools/battle.sh NAME [ENV=VALUE...]  -> .cache/shots/NAME.png
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); name=$1; shift
LINES_MAX=1 "$root/tools/try.sh" "${START:-14}" "$name" "$@" > /dev/null
# language or straight to the credits, title, main menu, battle, quick battle, level
"$root/tools/pad.sh" -s "$name" a w3 a w2 start w3 a w2 a w2 a w5
