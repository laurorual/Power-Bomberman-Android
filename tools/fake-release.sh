#!/usr/bin/env bash
# T2: a server on the PC plays GitHub, with this app under a higher version as its newest release, to test updates before there is one.
#   tools/fake-release.sh VERSION | bad   serves until Ctrl+C (bad: an APK signed with another key; answers 500 with "error")
# Only a test build asks there, while files/update-server exists; it is removed at the end.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"; app=io.github.laurorual.powerbomberman.test; v=${1:?version}; d=.cache/release; port=8099
repo=$(sed -n 's/.*const val REPO = "\(.*\)"/\1/p' app/src/main/java/io/github/laurorual/powerbomberman/Updates.kt)
rm -rf "$d"; mkdir -p "$d/repos/$repo/releases"
if [ "$v" != error ]; then
  PB_VERSION=${v/bad/9.9.9} tools/apk.sh > /dev/null; mv dist/pb-android-debug.apk "$d/app.apk"
  if [ "$v" = bad ]; then
    podman run --rm --network none --security-opt label=disable --userns=keep-id -v "$root/$d:/d" -w /d -e HOME=/tmp localhost/pb-android-build:1 sh -c '
      keytool -genkeypair -keystore k -alias k -keyalg RSA -validity 9 -dname CN=other -storepass 123456 -keypass 123456 2>/dev/null
      $(ls -d $ANDROID_HOME/build-tools/* | tail -1)/apksigner sign --ks k --ks-pass pass:123456 app.apk'; rm -f "$d/k" "$d"/*.idsig; v=9.9.9
  fi
  printf '{"tag_name":"v%s","body":"Test release.\\n- One change\\n- Another one","assets":[{"name":"PowerBomberman-%s.apk","browser_download_url":"http://127.0.0.1:%s/app.apk","size":%s}]}' \
    "$v" "$v" "$port" "$(stat -c %s "$d/app.apk")" > "$d/repos/$repo/releases/latest"
  tools/apk.sh > /dev/null
fi
adb reverse tcp:$port tcp:$port > /dev/null
adb shell "run-as $app sh -c 'echo http://127.0.0.1:$port > files/update-server'"
trap 'adb shell "run-as $app rm -f files/update-server"; adb reverse --remove tcp:$port' EXIT
echo "serving $v"; timeout "${SECS:-600}" python3 -I -m http.server $port --bind 127.0.0.1 --directory "$d" 2>&1 || true
