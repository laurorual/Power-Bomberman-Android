# Plan

## Architecture

```
App (Kotlin)                               The game's process (child of the app)
 ├─ launcher: import, controls, options      libbox64.so   box64 for bionic, started from nativeLibraryDir
 └─ GameActivity                              ├─ pb          the unmodified x86_64 game
     ├─ libpbapp.so: SurfaceControl  ◄─ AHB ─ ├─ pbshim.so   x86_64, preloaded: X11/GLX/GL -> GLES 3, pads, patches
     ├─ TouchView, gamepads, keyboard ─────►  ├─ libpbhost.so  picture, pads, keys (proto.h, one socket pair)
     └─ log, exit                             └─ libopenal.so  OpenAL Soft on OpenSL ES
```

- **Base: the Linux build, 0.7.8c.** Windows needs Wine and a DirectX layer; macOS has no loader on Android; gmloader
  runs only up to 0.7.2, too old for the online servers.
- **A process of its own:** `pb` has a fixed address (0x3ff000 to 0x3647000) that ART may already use inside the app;
  a crash of the game leaves the app alive.
- **Picture:** the window is a framebuffer object; each swap copies it into one of three AHardwareBuffers, shown with
  SurfaceControl. Without a surface the game waits.
- **Pads:** pbshim answers `open("/dev/input/event0..3")` with sockets fed by the app.
- **Kotlin with plain Views, C for the native part.** Android 10 (API 29) or later, arm64 only.

## Phases

0. Base of the project, container, phone. 1. Proof: title screen, sound, a battle with a virtual pad. 2. The whole game:
60 fps, first start, pause, exit, text, online. 3. Touch controls, their editor, external pads. 4. Launcher: import of the
official `.tar.gz`, options, backup, updates, English and Portuguese. 5. Public version: 16 KB pages, licences, guides,
signed APK.

## Fallback, if box64 on bionic fails

box64 with a glibc of its own, the GL calls sent to the app through shared memory (`glq.c` already queues them).

## User decisions

- Open, for phase 5: Google's developer verification (in force in Brazil since 2026-09-30). Recommended: the full account.
