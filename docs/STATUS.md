# Status

**Phases 1 to 4 work on the test phone; phase 5 is prepared.** Version 0.1.0, nothing published.
Public repository: https://github.com/laurorual/Power-Bomberman-Android (empty until the user says OK).

## Works (tested over ADB, T2)
- First start (819 stages, under 3 minutes), second start about 7 s, battles, sound playing, save and quit with progress kept.
- 60 fps with an even pace in usual battles. With 12 players on wide stages: 58 fps in the first minute, 40 to 50 after some minutes
  (battery at 48 °C, charging), over 6 minutes in a row without a failure since the collector stays on the main thread (FINDINGS).
- 16 minutes 40 seconds with a random pad (4-player battles and menus): 59.3 fps on average, slow only while loading, no failure, memory
  not growing. Stopped by the test's own limit, 49 °C at the battery; the phone was charging and at 47.6 °C before it began.
- Touch pad, editor, up to 4 pads (simulated ones), keyboard for names, menu, pause out of sight, online connection (no match played).
- Import of the official `.tar.gz` with clear errors for a wrong or incomplete file, check, progress copies.
- `tools/publish.sh key | build` with a throw-away key.

- Both T3 rounds of the user: all right, with sound after a pause and with the screen off, the USB pad, the log, and online with a VPN on.
- New launcher (portrait, landscape, English, gamepad only), daily look for updates, log to send or save, question after a crash.
- Updates against a fake release: found, not asked again within a day, asked again after an error, a foreign signature refused,
  up to Android's own question.

## To do
1. The first release (`docs/releases/v0.1.0.md` is written): the user runs `tools/publish.sh`.
2. A real update (T3 below): it needs a second release.
3. The full 30 minutes in a row, on a phone that is cool and not charging: `tools/soak.sh 1800 NAME`.
4. The picture moving up for a docked keyboard (the test phone has a floating one).

## Not tested, and it can't be here
- Phones with 16 KB pages (our libraries are aligned for them; box64 loads the game's 4 KB segments by copying). Other GPUs (Adreno, PowerVR).

## Build
`tools/all.sh [install]` builds what changed and the APK; one part: `build-box64.sh --keep`, `build-shim.sh`, `build-native.sh`, `build-openal.sh`, `apk.sh`.

## T3 queue (by the user, on the phone; the app and the game are installed)
After the first two releases:
1. Open the app: it shows the new version by itself. Update, Update now: Android asks for permission once, then installs; game and
   progress are still there.

## Decisions for the user
- The key for public versions: `tools/publish.sh key` makes it, and it needs a copy in a safe place. The test phone has the
  other key: it changes over once, with a copy of the progress first.
- Google's developer verification (PLAN.md).
