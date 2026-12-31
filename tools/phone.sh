#!/usr/bin/env bash
# The test phone, over ADB. Only ever touches our test app, never the public one beside it.
#   tools/phone.sh probe                    model, Android, GPU, page size, free space
#   tools/phone.sh install                  the debug APK (keeps the app's data)
#   tools/phone.sh game                     the PC's copy of the game into the app, streamed (no copy left behind)
#   tools/phone.sh run [NAME=VALUE...]      starts the game with these settings; refuses with the screen off or locked
#   tools/phone.sh stop | log [LINES] | shot FILE.png | sh COMMAND...   (sh: as the app)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); app=io.github.laurorual.powerbomberman.test
game=/home/lauro/Games/powerbomberman_linux
as() { adb shell run-as "$app" "$@"; }
case ${1:-} in
probe) adb shell 'for p in ro.product.manufacturer ro.product.model ro.build.version.release ro.build.version.sdk ro.soc.model ro.hardware.egl ro.product.cpu.abilist; do echo "$p=$(getprop $p)"; done
  echo "page=$(getconf PAGE_SIZE) cores=$(nproc)"; grep MemTotal /proc/meminfo; wm size; df -h /data | tail -1; dumpsys SurfaceFlinger | grep -m1 GLES; dumpsys display | grep -om1 "renderFrameRate [0-9.]*"' ;;
install) adb install -r "$root/dist/pb-android-debug.apk" ;;
game) as mkdir -p files/game
  # adb can drop the end of a stream and still say it went well: so the sizes and hashes are compared, and what differs is sent again
  list=$(mktemp); trap 'rm -f "$list"' EXIT
  sums() { (cd "$game" && find . -type f ! -name 'pbfix*' ! -name run-pb.sh -print0 | sort -z | xargs -0 md5sum); }
  theirs() { adb shell "run-as $app sh -c 'cd files/game && find . -type f -print0 | xargs -0 md5sum'" | tr -d '\r'; }
  for _ in 1 2 3; do
    comm -23 <(sums | sort) <(theirs | sort) | cut -c35- > "$list"
    [ -s "$list" ] || break
    echo "sending $(wc -l < "$list") files"
    { tar -C "$game" -T "$list" -cf - ; head -c 4M /dev/zero; } | adb exec-in run-as "$app" tar -xf - -C files/game || true
  done
  [ ! -s "$list" ] || { echo "files still differ:" >&2; head "$list" >&2; exit 1; }
  as sh -c "'chmod 700 files/game/pb; ls -l files/game/pb'" ;;
run) shift
  adb shell dumpsys power | grep -q 'mWakefulness=Awake' || { echo "the screen is off" >&2; exit 1; }
  adb shell dumpsys window | grep -q 'mDreamingLockscreen=true' && { echo "the phone is locked" >&2; exit 1; }
  list=$(IFS=,; echo "$*")
  adb shell am force-stop "$app"
  adb shell am start -f 0x10008000 -n "$app/io.github.laurorual.powerbomberman.MainActivity" --esa env "'${list:-A=1}'" ;;
stop) adb shell am force-stop "$app" ;;
log) as tail -n "${2:-40}" files/log.txt ;;
shot) adb exec-out screencap -p > "$2"        # TOP=0.04 cuts less; without the top, where notifications of the owner show up
  ! command -v ffmpeg > /dev/null || { ffmpeg -loglevel error -y -i "$2" -vf "crop=iw:ih*(1-${TOP:-0.14}):0:ih*${TOP:-0.14},scale=904:-1" "${2%.png}.s.png" && mv "${2%.png}.s.png" "$2"; } ;;
sh) shift; as sh -c "'$*'" ;;
*) sed -n '2,8p' "$0"; exit 2 ;;
esac
