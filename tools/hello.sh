#!/usr/bin/env bash
# T2: a small x86_64 glibc C++ program (tests/hello.cpp) on the installed app's box64: iostream, threads, exceptions, stat, ctype.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); app=io.github.laurorual.powerbomberman.test; t=$root/.cache/t
mkdir -p "$t"
podman run --rm --network none --security-opt label=disable -v "$t:/t" -v "$root/tests:/s:ro" localhost/pb-build:1 g++ -O1 -no-pie -pthread -o /t/hello /s/hello.cpp
# exec-in returns before the phone has written everything: wait for the full size
put() {
  adb exec-in run-as $app sh -c "cat > $2" < "$1"
  for _ in $(seq 50); do [ "$(adb shell run-as $app stat -c %s "$2")" = "$(stat -Lc %s "$1")" ] && return; sleep .1; done
  echo "$2 did not arrive whole" >&2; exit 1
}
adb shell run-as $app mkdir -p files/libs.t
put "$t/hello" files/hello
adb shell run-as $app chmod 700 files/hello
for f in libstdc++.so.6 libgcc_s.so.1; do put "$root/app/src/main/assets/libs.x64/$f" "files/libs.t/$f"; done
adb shell "run-as $app sh -c 'cd files; L=\$(dirname \$(pm path $app | cut -d: -f2))/lib/arm64; LD_LIBRARY_PATH=\$L BOX64_LD_LIBRARY_PATH=\$PWD/libs.t BOX64_NORCFILES=1 $* \$L/libbox64.so ./hello; echo exit \$?; rm -r hello libs.t'"
