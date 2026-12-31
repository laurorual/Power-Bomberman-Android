#!/usr/bin/env bash
# T2: heavy battles in a row (rules as last set in the game's Battle menu), with a simulated pad that plays at random, until the time is up, the game ends or the phone gets hot.
#   tools/soak.sh SECONDS NAME [ENV=VALUE...]   -> .cache/logs/NAME.log, .cache/shots/NAME.png; exit 1 when the game ended by itself
# GOON=1: with the battle that is there. HOT=48 (°C of the battery): stops there. It is somebody's phone, and it may be charging.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"; secs=$1 name=$2; shift 2; hot=${HOT:-48}
temp() { adb shell dumpsys battery | awk '/^ *temperature:/ {printf "%d", $2 / 10}'; }
alive() { [ -n "$(adb shell run-as io.github.laurorual.powerbomberman.test ps -A -o NAME | grep -x 'pb *')" ]; }
[ "$(temp)" -lt "$hot" ] || { echo "too hot to begin: $(temp) °C" >&2; exit 3; }
if [ -z "${GOON:-}" ]; then
  adb logcat -c; tools/phone.sh run PBSHIM_STATS=2 "$@" > /dev/null; sleep "${START:-12}"
  tools/pad.sh a w4 a w3 start w3 a w3 r w1 a w3 d a w3              # credits, title, main menu, battle, rules
  tools/pad.sh d d d d d d l d l d l d l d l d l a w3 a w1            # 11 players of the computer
  tools/pad.sh a a a a a a a a a a a a a a w2 a w2 a w2 a w5          # characters, stage, start
fi
tools/phone.sh shot ".cache/shots/$name.png"
end=$((SECONDS + secs)) why="time is up" code=0 keys=(u d l r u d l r a a b)
# "adb shell input" starts a whole Java program for every tap and warms the phone by itself; one uinput pad costs nothing
exec 8> >(tools/fakepad.sh - > /dev/null 2>&1); trap 'exec 8>&-' EXIT
n=0
while [ $SECONDS -lt $end ]; do
  k=; for _ in 1 2 3 4 5 6 7 8 9 10 11 12; do k+=" ${keys[RANDOM % ${#keys[@]}]}"; done
  echo "1$k" >&8; sleep 3
  n=$((n + 1)); [ $((n % 4)) = 0 ] || continue
  alive || { why="THE GAME ENDED" code=1; break; }
  adb shell dumpsys activity activities | grep -m1 topResumed | grep -q io.github.laurorual.powerbomberman.test || { why="our app is not in front any more" code=2; break; }
  t=$(temp); [ "$t" -lt "$hot" ] || { why="hot: $t °C" code=3; break; }
done
tools/phone.sh shot ".cache/shots/$name-end.png"; tools/phone.sh log 20000 > ".cache/logs/$name.log"
echo "$name: $why after $((SECONDS - end + secs)) s, $(temp) °C"
awk '/^pbstat/ && $5 > 0 {f+=$5; if($5<m||!m)m=$5; n++} END {if(n) printf "%d windows: fps %.1f, lowest %.1f\n",n,f/n,m}' ".cache/logs/$name.log"
grep -E "^pbshim: crash" ".cache/logs/$name.log" | head -3 || true
exit $code
