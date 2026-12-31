#!/usr/bin/env bash
# T2: start the game, wait, take a picture and the log.   tools/try.sh SECONDS NAME [ENV=VALUE...]  -> .cache/shots/NAME.png, .cache/logs/game.log
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"; mkdir -p .cache/shots
secs=$1 name=$2; shift 2
adb logcat -c; tools/phone.sh run PBSHIM_STATS=2 "$@" > /dev/null; sleep "$secs"
tools/phone.sh shot ".cache/shots/$name.png"; tools/phone.sh log 3000 > .cache/logs/game.log
wc -l < .cache/logs/game.log; grep -vE 'Warning, program break|^\[BOX64\] Using' .cache/logs/game.log | cut -c1-220 | tail -"${LINES_MAX:-45}"
adb logcat -d -s pbapp AndroidRuntime DEBUG libc | grep -v '^---' | tail -12
