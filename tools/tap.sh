#!/usr/bin/env bash
# T2: taps on the things with these texts, one after the other (the start of the text is enough), in our app or in Android's file
# picker when we opened it.   tools/tap.sh [-s NAME] TEXT...   "back" is the Back button. -s: a screenshot at the end
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); shot=; [ "${1:-}" != -s ] || { shot=$2; shift 2; }
for t; do
  adb shell dumpsys activity activities | grep -m1 topResumed | grep -qE "io.github.laurorual.powerbomberman.test|documentsui" || { echo "our app is not in front" >&2; exit 1; }
  [ "$t" != back ] || { adb shell input keyevent 4; sleep 1; continue; }
  adb shell "uiautomator dump /data/local/tmp/pb-ui.xml >/dev/null 2>&1; cat /data/local/tmp/pb-ui.xml; rm -f /data/local/tmp/pb-ui.xml" > "$root/.cache/ui.xml"
  at=$(python3 -I - "$root/.cache/ui.xml" "$t" <<'P'
import re,sys,html
s=open(sys.argv[1],encoding='utf-8').read()
for m in re.finditer(r'<node [^>]*?text="([^"]*)"[^>]*?content-desc="([^"]*)"[^>]*?bounds="\[(\d+),(\d+)\]\[(\d+),(\d+)\]"',s):
    if any(html.unescape(x).startswith(sys.argv[2]) for x in m.groups()[:2]):
        a=list(map(int,m.groups()[2:])); print((a[0]+a[2])//2,(a[1]+a[3])//2); break
P
)
  rm -f "$root/.cache/ui.xml"
  [ -n "$at" ] || { echo "nothing says \"$t\"" >&2; exit 1; }
  adb shell input tap $at; sleep 1.5
done
[ -z "$shot" ] || adb shell dumpsys activity activities | grep -m1 topResumed | grep -q documentsui || "$root/tools/phone.sh" shot "$root/.cache/shots/$shot.png"
