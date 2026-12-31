# Status

**Phases 1 to 4 work on the test phone; phase 5 is prepared.** Version 0.1.0, nothing published.

## Works (tested over ADB, T2)
- First start (819 stages, under 3 minutes), second start about 7 s, battles, sound playing, save and quit with progress kept.
- 60 fps with an even pace in usual battles. With 12 players on wide stages: 58 fps on a cool phone, 40 to 50 once it is hot
  (48 °C, charging), 8 minutes in a row without a failure since the collector stays on the main thread (FINDINGS).
- Touch pad, editor, up to 4 pads (simulated ones), keyboard for names, menu, pause out of sight, online connection (no match played).
- Import of the official `.tar.gz` with clear errors for a wrong or incomplete file, check, progress copies.
- `tools/publish.sh key | build` with a throw-away key.

## To do
1. A long run (30 minutes) with a light simulated pad, on a cool phone: `tools/soak.sh`.
2. The rest of T2: keyboard's confirm and cancel, changing a pad's buttons, unplugging a pad, "Whole screen", the release build.
3. T3, then the first release.

## Not tested, and it can't be here
- Phones with 16 KB pages (our libraries are aligned for them; box64 loads the game's 4 KB segments by copying). Other GPUs (Adreno, PowerVR).

## Build
`tools/all.sh [install]` builds what changed and the APK; one part: `build-box64.sh --keep`, `build-shim.sh`, `build-native.sh`, `build-openal.sh`, `apk.sh`.

## T3 queue
Written at the end of the milestone.

## Decisions for the user
- Name of the public repository. Recommended: `laurorual/Power-Bomberman-Android` (`REPO` in `Updates.kt`; the app looks for updates there).
- The key for public versions: `tools/publish.sh key` makes it, and it needs a copy in a safe place. The test phone has the
  other key: it changes over once, with a copy of the progress first.
- Google's developer verification (PLAN.md).
