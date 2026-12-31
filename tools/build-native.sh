#!/usr/bin/env bash
# Build libpbhost.so (the game's side) and libpbapp.so (the app's side): native/pbhost.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
podman run --rm --network none --security-opt label=disable -v "$root:/r" localhost/pb-android-build:1 sh /r/native/build.sh
