#!/usr/bin/env bash
# T2: plays with the default touch controls, by ADB taps.   tools/pad.sh [-s NAME] KEY...   keys: u d l r a b c x (the D button) start chat menu wN (wait N s)
# -s NAME: a screenshot at the end, .cache/shots/NAME.png. A key may carry a hold time in ms: r=600
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); shot=; [ "${1:-}" != -s ] || { shot=$2; shift 2; }
adb shell dumpsys activity activities | grep -m1 topResumed | grep -q io.github.laurorual.powerbomberman.test || { echo "our app is not in front" >&2; exit 1; }
cmds=
for k; do
  ms=${k#*=}; [ "$ms" != "$k" ] || ms=120; k=${k%%=*}
  case $k in
  u) p="427 793 427 620" ;; d) p="427 793 427 966" ;; l) p="427 793 254 793" ;; r) p="427 793 600 793" ;;
  a) p="2468 927 2468 927" ;; b) p="2163 1013 2163 1013" ;; c) p="2175 720 2175 720" ;; x) p="2456 586 2456 586" ;;
  start) p="2566 122 2566 122" ;; chat) p="2358 122 2358 122" ;; menu) p="146 122 146 122" ;;
  w*) cmds+="sleep ${k#w};"; continue ;;
  *) echo "unknown key $k" >&2; exit 2 ;;
  esac
  cmds+="input swipe $p $ms; sleep 0.25;"
done
adb shell "$cmds"
[ -z "$shot" ] || "$root/tools/phone.sh" shot "$root/.cache/shots/$shot.png"
