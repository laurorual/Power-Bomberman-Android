# Status

**Phases 1 to 4 work on the test phone; phase 5 is prepared.** Version 0.1.0, nothing published.

## Works (tested over ADB, T2)
- First start (819 stages, under 3 minutes), second start about 7 s, battles, sound playing, save and quit with progress kept.
- 60 fps with an even pace in usual battles. With 12 players on wide stages: 58 fps in the first minute, 40 to 50 after some minutes
  (battery at 48 °C, charging), over 6 minutes in a row without a failure since the collector stays on the main thread (FINDINGS).
- 16 minutes 40 seconds with a random pad (4-player battles and menus): 59.3 fps on average, slow only while loading, no failure, memory
  not growing. Stopped by the test's own limit, 49 °C at the battery; the phone was charging and at 47.6 °C before it began.
- Touch pad, editor, up to 4 pads (simulated ones), keyboard for names, menu, pause out of sight, online connection (no match played).
- Import of the official `.tar.gz` with clear errors for a wrong or incomplete file, check, progress copies.
- `tools/publish.sh key | build` with a throw-away key.

## To do
1. The full 30 minutes in a row, on a phone that is cool and not charging: `tools/soak.sh 1800 NAME`.
2. The picture moving up for a docked keyboard (the test phone has a floating one).
3. T3, then the first release.

## Not tested, and it can't be here
- Phones with 16 KB pages (our libraries are aligned for them; box64 loads the game's 4 KB segments by copying). Other GPUs (Adreno, PowerVR).

## Build
`tools/all.sh [install]` builds what changed and the APK; one part: `build-box64.sh --keep`, `build-shim.sh`, `build-native.sh`, `build-openal.sh`, `apk.sh`.

## T3 queue (by the user, on the phone; the app and the game are installed)
In a battle (Play, A until the title, Start, Battle Mode, Quick Battle, a level):
1. Sound by ear: music and effects without cracks or delay; the volume keys change it.
2. Feel of the direction and of A while moving: no missed or stuck direction, bombs where they are meant.
3. Four or more minutes in a row: does it stay smooth, how warm does the phone get?
4. Back gesture: the menu opens and the battle stands still; Continue goes on.
5. Lock the phone, unlock it, open the app again: the battle is where it was. The same with a call.

In Controls, Touch buttons:
6. Move and resize two buttons, Done, play: they are where they were put. Then "Left-handed" and "Simple".

With a real Bluetooth pad:
7. Pair it, play: it works without setting anything up and the touch buttons hide.
8. Turn it off in a battle: the match pauses and the touch buttons are back.

In the game's Online Battle:
9. Change Nickname with the phone's keyboard; with an ordinary keyboard (not floating) the picture moves up and the name stays visible.
10. A match with somebody else.

In the app:
11. Game files, "Change the files": choose the download again; a clear progress bar, and the progress is still there.
12. Save and quit in the menu, open again: settings and unlocked things are kept.

## Decisions for the user
- Name of the public repository. Recommended: `laurorual/Power-Bomberman-Android` (`REPO` in `Updates.kt`; the app looks for updates there).
- The key for public versions: `tools/publish.sh key` makes it, and it needs a copy in a safe place. The test phone has the
  other key: it changes over once, with a copy of the progress first.
- Google's developer verification (PLAN.md).
