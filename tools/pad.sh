#!/usr/bin/env bash
# T2: plays with the default touch controls, by ADB taps.   tools/pad.sh [-s NAME] KEY...   keys: u d l r a b c start chat wN (wait N s)
# -s NAME: a screenshot at the end, .cache/shots/NAME.png. A key may carry a hold time in ms: r=600
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); shot=; [ "${1:-}" != -s ] || { shot=$2; shift 2; }
adb shell dumpsys activity activities | grep -m1 topResumed | grep -q io.github.laurorual.powerbomberman || { echo "our app is not in front" >&2; exit 1; }
cmds=
for k; do
  ms=${k#*=}; [ "$ms" != "$k" ] || ms=120; k=${k%%=*}
  case $k in
  u) p="390 829 390 640" ;; d) p="390 829 390 1018" ;; l) p="390 829 200 829" ;; r) p="390 829 580 829" ;;
  a) p="2468 951 2468 951" ;; b) p="2163 1037 2163 1037" ;; c) p="2200 768 2200 768" ;;
  start) p="2517 97 2517 97" ;; chat) p="2321 97 2321 97" ;;
  w*) cmds+="sleep ${k#w};"; continue ;;
  *) echo "unknown key $k" >&2; exit 2 ;;
  esac
  cmds+="input swipe $p $ms; sleep 0.25;"
done
adb shell "$cmds"
[ -z "$shot" ] || "$root/tools/phone.sh" shot "$root/.cache/shots/$shot.png"
