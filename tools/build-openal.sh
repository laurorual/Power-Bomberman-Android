#!/usr/bin/env bash
# Build OpenAL Soft (LGPL, a library of its own) for Android with the OpenSL ES output.
#   tools/build-openal.sh  -> app/src/main/jniLibs/arm64-v8a/libopenal.so
set -euo pipefail
tag=1.24.3
root=$(cd "$(dirname "$0")/.." && pwd); work=$root/.cache/openal; log=$root/.cache/logs/openal.log
mkdir -p "$work" "$root/.cache/logs"
[ -d "$work/src/.git" ] || git clone -q --depth 1 -b "$tag" https://github.com/kcat/openal-soft "$work/src" 2>/dev/null
podman run --rm --network none --security-opt label=disable -v "$work:/w" localhost/pb-android-build:1 sh -euc 'mkdir -p /w/build; cd /w/build
  cmake -G Ninja ../src -DCMAKE_BUILD_TYPE=Release -DCMAKE_TOOLCHAIN_FILE=$NDK_HOME/build/cmake/android.toolchain.cmake -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_static -DALSOFT_UTILS=OFF -DALSOFT_EXAMPLES=OFF -DALSOFT_INSTALL=OFF -DALSOFT_BACKEND_WAVE=OFF \
    -DCMAKE_SHARED_LINKER_FLAGS="-Wl,-z,max-page-size=16384 -s"
  ninja' > "$log" 2>&1 || { grep -m5 -A3 error "$log" >&2; exit 1; }
cp -L "$work/build/libopenal.so" "$root/app/src/main/jniLibs/arm64-v8a/"; ls -l "$root/app/src/main/jniLibs/arm64-v8a/libopenal.so"
