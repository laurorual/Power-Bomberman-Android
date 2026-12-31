#!/usr/bin/env bash
# Build the pinned box64 for Android (bionic, arm64, PIE) in the project's container.
#   tools/build-box64.sh [--keep]  -> app/src/main/jniLibs/arm64-v8a/libbox64.so
# --keep: build the source tree as it is, without resetting it to the tag plus patches/.
set -euo pipefail
tag=v0.4.4
root=$(cd "$(dirname "$0")/.." && pwd)
work=$root/.cache/box64; src=$work/src; log=$root/.cache/logs/box64.log
mkdir -p "$work" "$root/.cache/logs" "$root/app/src/main/jniLibs/arm64-v8a"
keep=${1-}
[ -d "$src/.git" ] || { git clone -q --depth 1 -b "$tag" https://github.com/ptitSeb/box64 "$src"; keep=; }     # a new tree has no patches yet
[ "$(git -C "$src" describe --tags)" = "$tag" ] || { echo "$src is not $tag" >&2; exit 1; }
if [ "$keep" != --keep ]; then
  git -C "$src" reset -q --hard && git -C "$src" clean -qfd
  for p in "$root"/patches/*.patch; do [ -e "$p" ] && git -C "$src" apply "$p"; done
fi
podman run --rm --network none --security-opt label=disable -v "$work:/w" localhost/pb-android-build:1 sh -euc '
  mkdir -p /w/build && cd /w/build
  cmake -G Ninja ../src -DANDROID=ON -DARM64=ON -DNOLOADADDR=ON -DBOX32=OFF -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_TOOLCHAIN_FILE=$NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29 \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON -DCMAKE_EXE_LINKER_FLAGS="-pie -Wl,-z,max-page-size=16384"
  ninja -k 0
  $NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip -o box64.stripped box64
' > "$log" 2>&1 || { grep -E 'error|undefined' "$log" | sort | uniq -c | head -40 >&2; tail -3 "$log" >&2; exit 1; }
cp "$work/build/box64.stripped" "$root/app/src/main/jniLibs/arm64-v8a/libbox64.so"
ls -l "$root/app/src/main/jniLibs/arm64-v8a/libbox64.so"
