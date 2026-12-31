# Findings

The game itself (binary, controls, first start, online): `../pb-r36s/docs/FINDINGS.md`.

## glibc programs on box64 for Android
- box64 v0.4.4's Android build expects programs made for bionic. Of the 231 glibc functions `pb` imports, 9 are missing in
  bionic; with libstdc++, curl, ssl and what they need it is 58. All are known to box64 by name and only lack a native function:
  `src/libtools/glibc_compat.c` in our patch.
- libstdc++ reads the character tables straight out of glibc's `__locale_struct`: `__newlocale` returns one of that layout.
- The patch also restores the glibc names of the needed libraries and finds `libm.so.6`, `libEGL.so.1`... under Android's names.
- **Same name, other layout or numbers.** Worse than missing: nothing warns. `mallinfo` (10 `int` against 10 `size_t`: it
  overwrote the game's stack at the first room), `sigaction` (field order and a 128-byte mask), `glob`, `sysconf`,
  `getaddrinfo`/`getnameinfo` with their flags and errors, `strerror_r`. All converted in our patch, all in `tests/hello.cpp`
  (`tools/hello.sh`, on the phone). A new strange crash: look here first.
- **`qsort` must be glibc's merge sort.** With box64's own quicksort for Android the game's fonts lost letters (its comparison
  is careless); anything else it sorts could differ too, and so could an online match.
- The runner calls `access` on `/dev/input/eventN` at every step and drops a pad whose file is gone: pbshim answers for ours.
- Bionic tags heap pointers in the top byte (0xb4...); the game's code does not expect that: turned off at box64's start.
- The game's RUNPATH (`$ORIGIN/lib`) came before `BOX64_LD_LIBRARY_PATH`, so its own X11 libraries won: order changed in the patch.
- libcurl and libpulse are stubs (`native/pbshim/nolibs.c`): Android's own curl is another build, and pulse has no server.
- `adb exec-in ... cat > file` returns before the file is whole: compare size or checksum before using it.

## Test phone
Android 16, Dimensity 8400, Mali-G720, 8 cores, 12 GB, 4 KB pages, 2712x1220 at 120 Hz. GLES 3.2, native fences work.

## The official download
`powerbomberman078c_linux.tar.gz`, 551 MB, 661 MB unpacked (Google Drive's mirror; the page also links Mega).

## NDK
`android/surface_control.h` (r27) is C++ only: `native/pbhost/surface.h` declares what we use.
