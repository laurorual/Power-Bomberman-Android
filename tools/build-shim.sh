#!/usr/bin/env bash
# Build pbshim.so and the empty X11/GL libraries (x86_64, run by box64) in pb-r36s's container (Ubuntu 20.04, glibc 2.31).
#   tools/build-shim.sh  -> app/src/main/assets/libs.x64
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$root/app/src/main/assets/libs.x64"
podman run --rm --network none --security-opt label=disable -v "$root:/r" -w /r/native/pbshim localhost/pb-build:1 bash -euc '
  out=/r/app/src/main/assets/libs.x64
  gcc -std=gnu11 -D_GNU_SOURCE -DPB_ANDROID -O2 -Wall -Wextra -Werror -fPIC -fvisibility=hidden -shared -Wl,-soname,pbshim.so \
    -o $out/pbshim.so x11.c android.c input.c osk.c stats.c gl.c glq.c indexed.c fast.c patch.c setup.c -Wl,--no-as-needed -lGLESv2 -ldl -lm -lpthread
  for l in libX11.so.6 libXext.so.6 libXfixes.so.3 libXrandr.so.2 libXxf86vm.so.1 libGL.so.1 libGLU.so.1; do
    gcc -O2 -fPIC -shared -Wl,-soname,$l -o $out/$l stub.c
  done
  gcc -DPULSE -O2 -Wall -Wextra -Werror -fPIC -shared -Wl,-soname,libpulse.so.0 -o $out/libpulse.so.0 nolibs.c
  gcc -O2 -Wall -Wextra -Werror -fPIC -shared -Wl,-soname,libcurl-gnutls.so.4 -o $out/libcurl-gnutls.so.4 nolibs.c
  cp -L /usr/lib/x86_64-linux-gnu/libstdc++.so.6 /lib/x86_64-linux-gnu/libgcc_s.so.1 $out/
  strip $out/*.so*; chmod 644 $out/*; du -sh $out'
