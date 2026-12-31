#!/usr/bin/env bash
# Write our changes in .cache/box64/src to patches/box64-android-glibc.patch (generated files left out).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); src=$root/.cache/box64/src
git -C "$src" add -AN . ':!src/wrapped/generated'
git -C "$src" diff -- . ':!src/wrapped/generated' > "$root/patches/box64-android-glibc.patch"
wc -l "$root/patches/box64-android-glibc.patch"
