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

## The collector's thread
The runner frees garbage on a thread of its own ("GC Thread", 0x20cc7d0). It and the main thread agree through two plain
counters (0x32fecb4 asked for, 0x32fecb0 done), which counts on x86's order of writes. On the phone battles crashed within
10 to 30 seconds with 12 players: SIGSEGV in the game's own block pools (0x223b000-0x223d000), whose list of free blocks held
something written after the free (the table of `YYObjectBase`, a number). Barriers around the counters were not enough. The runner has
its own switch for collecting on the main thread (0x323adc4 in use, 0x323adc5 wanted): pbshim sets it at the start. Total CPU
went from about 140 % to 110 % in the same battle. `PBSHIM_GCTHREAD=1` brings the thread back, for tests.
The job workers (0x24eac10) use locks and locked instructions throughout: no such problem.

## An even picture
- Showing a picture as soon as it is ready gave steps of 8 and 25 ms. The app keeps a small queue and ties each picture to a refresh with
  `ASurfaceTransaction_setFrameTimeline` (Android 13), from a thread with its own `AChoreographer` (`native/pbhost/app.c`). The log's
  "rhythm" line (tag `pbapp`) counts the steps, in half refreshes.
- The governor lets the clocks fall between frames; performance hints (ADPF, `hint()` in `pbhost.c`) keep the deadline.

## Pads
- Android collects movements until the next frame: a quick press and release of a direction arrive as one event and get lost. Asked
  for unbuffered (`requestUnbufferedDispatch`), and the event's history is read.
- The runner looks at a pad once a step and keeps the last state: a press and release that arrive together would be lost. `one_change()`
  in `input.c` gives each step no more than one change of a button.
- A `[PLAYERn]` section in config.ini makes that player human at once: pbshim writes it only for pads that are there.
- A USB pad goes in steps ("changed" with fewer sources, then "removed"): `PadInput.look()` compares the pads before and after instead of
  trusting the event.
- `adb shell input` starts a Java program for every tap: it lowers the frame rate and warms the phone. For long tests use `tools/fakepad.sh`.

## Whose buffers
Android knows a buffer by its process and a count from 0, and the screen's side keeps the ones it has seen. The first start runs the game
several times in one process (`setup.c`), so buffers made by the game got the same numbers again and an old "Now Loading" stayed in turn
with the new pictures (0.1.0). Now the app makes them. To see the numbers: `dumpsys SurfaceFlinger`, "ClientCache state".

## Shape of the picture
The menus are 320x224 (almost 4:3) inside the game's 16:9 picture, with bars of its own; battles are 768x448 and up. "Stretched" widens the
whole 16:9 picture, so menus keep their bars.

## Pausing
Out of sight or behind the menu the game is stopped with SIGSTOP, except online (pbshim's `connect` tells the app). It
writes `data.bin` during play, not only at the end, so little is lost when Android ends the app in the background.
- A stopped process that still has its sound open loses it: Android gives up on it after about 20 seconds and the game stays silent for
  good. So the app first sends `MSG_HOLD`, pbhost closes the sound (`alcDevicePauseSOFT`) and answers, and only then comes SIGSTOP.
- Sound without ears: `adb logcat` has a line of `AudioTrackImpl` with `maxAmplitude` every 5 seconds.

## Chat between battles
- The screens around a battle have a stage's prefix too: `rm_battle_results` (online also where players get ready for the next
  one), `_draw`, `_victory`, `_config`. Until 0.1.1 Select and the CHAT button did nothing there; `in_battle()` in patch.c knows them now.
- A message still open when a battle begins: the game keeps its chat over the stage, and no button reaches it there. So pbshim sends
  Escape once (`osk_close()`); the game keeps the text for the next time.
- `chat_lock` only counts a few steps down after a text was written; it does not stay.
- The log has each online screen ("online, in ROOM") and what Select did. pb-r36s has the same fix since v1.0.3, where a chat
  that a real keyboard opened during a battle stays open (here T is the CHAT button).

## Online with a VPN
The runner's first socket crashes on an interface without an address (pb-r36s, `pbfix`). The same fix is in pbshim (`getifaddrs` in
`x11.c`), so `pbfix.so` is not needed. Tested on the PC with a bare `tun0`, and by the user on the phone with a VPN on.

## Updates
`tools/fake-release.sh` plays GitHub for a test build. Android's permission to install and its last question belong to the user.
A 404 ("nothing published") counts as no answer: it is asked again at the next opening, not a day later.

## Test phone
Android 16, Dimensity 8400, Mali-G720, 8 cores, 12 GB, 4 KB pages, 2712x1220 at 120 Hz. GLES 3.2, native fences work.

## The official download
`powerbomberman078c_linux.tar.gz`, 551 MB, 661 MB unpacked (Google Drive's mirror; the page also links Mega).

## NDK
`android/surface_control.h` (r27) is C++ only: `native/pbhost/surface.h` declares what we use.
