#!/usr/bin/env bash
# Build the APK. A container with Gradle's daemon stays up between builds: a rebuild takes seconds.
#   tools/apk.sh [debug|release]  -> dist/pb-android-KIND.apk
#   PB_VERSION=1.2.3 tools/apk.sh           another version than the one in VERSION, for tests
#   tools/apk.sh stop             ends the container
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
kind=${1:-debug}; log=.cache/logs/gradle.log; name=pb-android-gradle
[ "$kind" = stop ] && { podman rm -f -t 1 "$name" > /dev/null; exit; }
mkdir -p .cache/home .cache/logs dist
podman container exists "$name" || podman run -d --rm --name "$name" --init --security-opt label=disable --userns=keep-id -v "$root:/src" -w /src \
  -e HOME=/src/.cache/home -e GRADLE_USER_HOME=/src/.cache/gradle localhost/pb-android-build:1 sleep infinity > /dev/null
podman exec "$name" ./gradlew --console=plain ${PB_VERSION:+-PpbVersion=$PB_VERSION} "assemble${kind^}" > "$log" 2>&1 ||
  { grep -nE '^e: |error:|went wrong|FAILED' -A6 "$log" | head -40 >&2; exit 1; }
grep -E '^w: ' "$log" || true
cp "app/build/outputs/apk/$kind/app-$kind"*.apk "dist/pb-android-$kind.apk"; ls -l "dist/pb-android-$kind.apk"
