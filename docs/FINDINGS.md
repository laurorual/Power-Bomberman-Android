# Findings

The game itself (binary, controls, first start, online): `../pb-r36s/docs/FINDINGS.md`.

## glibc programs on box64 for Android
- box64 v0.4.4's Android build expects programs made for bionic. Of the 231 glibc functions `pb` imports, 9 are missing in
  bionic; with libstdc++, curl, ssl and what they need it is 58. All are known to box64 by name and only lack a native function:
  `src/libtools/glibc_compat.c` in our patch.
- libstdc++ reads the character tables straight out of glibc's `__locale_struct`: `__newlocale` returns one of that layout.
- The patch also restores the glibc names of the needed libraries and finds `libm.so.6`, `libEGL.so.1`... under Android's names.
- Whether all of this works on a phone is not proven yet.

## The official download
`powerbomberman078c_linux.tar.gz`, 551 MB, 661 MB unpacked (Google Drive's mirror; the page also links Mega).

## NDK
`android/surface_control.h` (r27) is C++ only: `native/pbhost/surface.h` declares what we use.
