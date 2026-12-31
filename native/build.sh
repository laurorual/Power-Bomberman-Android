#!/bin/sh
# In the container: libpbhost.so and libpbapp.so for arm64.
set -eu
cd /r/native/pbhost
out=/r/app/src/main/jniLibs/arm64-v8a
cc="$NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android29-clang -std=gnu11 -O2 -Wall -Wextra -Werror -fPIC -shared -fvisibility=hidden -Wl,-z,max-page-size=16384,--no-undefined -s"
$cc -Wl,-soname,libpbhost.so -o $out/libpbhost.so pbhost.c -lEGL -lGLESv3 -landroid -lnativewindow
$cc -Wl,-soname,libpbapp.so -o $out/libpbapp.so app.c -landroid -lnativewindow -llog
ls -l $out
