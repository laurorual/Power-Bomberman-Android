#!/usr/bin/env bash
# The test phone, over ADB. Only ever touches our own app.
#   tools/phone.sh probe                    model, Android, GPU, page size, free space
#   tools/phone.sh install                  the debug APK (keeps the app's data)
#   tools/phone.sh game                     the PC's copy of the game into the app, streamed (no copy left behind)
#   tools/phone.sh run [NAME=VALUE...]      starts the game with these settings; refuses with the screen off or locked
#   tools/phone.sh stop | log [LINES] | shot FILE.png | sh COMMAND...   (sh: as the app)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); app=io.github.laurorual.powerbomberman
game=/home/lauro/Games/powerbomberman_linux
as() { adb shell run-as "$app" "$@"; }
case ${1:-} in
probe) adb shell 'for p in ro.product.manufacturer ro.product.model ro.build.version.release ro.build.version.sdk ro.soc.model ro.hardware.egl ro.product.cpu.abilist; do echo "$p=$(getprop $p)"; done
  echo "page=$(getconf PAGE_SIZE) cores=$(nproc)"; grep MemTotal /proc/meminfo; wm size; df -h /data | tail -1; dumpsys SurfaceFlinger | grep -m1 GLES; dumpsys display | grep -om1 "renderFrameRate [0-9.]*"' ;;
install) adb install -r "$root/dist/pb-android-debug.apk" ;;
game) as mkdir -p files/game
  tar -C "$game" --exclude='pbfix*' --exclude=run-pb.sh -cf - . | adb exec-in run-as "$app" tar -xf - -C files/game
  as sh -c "'chmod 700 files/game/pb; du -sh files/game; ls -l files/game/pb'" ;;
run) shift
  adb shell dumpsys power | grep -q 'mWakefulness=Awake' || { echo "the screen is off" >&2; exit 1; }
  adb shell dumpsys window | grep -q 'mDreamingLockscreen=true' && { echo "the phone is locked" >&2; exit 1; }
  list=$(IFS=,; echo "$*")
  adb shell am force-stop "$app"
  adb shell am start -n "$app/.MainActivity" --esa env "'${list:-A=1}'" ;;
stop) adb shell am force-stop "$app" ;;
log) as tail -n "${2:-40}" files/log.txt ;;
shot) adb exec-out screencap -p > "$2" ;;
sh) shift; as sh -c "'$*'" ;;
*) sed -n '2,8p' "$0"; exit 2 ;;
esac
