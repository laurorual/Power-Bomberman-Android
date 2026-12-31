# Power Bomberman for Android

## Goal

An Android app that runs the unmodified Linux build of Power Bomberman (0.7.8c, x86_64) with good touch controls and
external gamepads, simple enough for anyone. The game's files are never in this repository or in the APK (one exception, decided by the owner: the
game's icon is the app's icon): the user downloads them from the official page (https://www.bombermanboard.com/viewtopic.php?t=1925) and points the app to them.

## Documents

- `docs/STATUS.md`: current state only. Read it at the start of every session, update it at the end of every milestone.
- `docs/PLAN.md`: architecture, decisions, phases, the fallback route.
- `docs/FINDINGS.md`: durable technical facts, one place each.
- The sister project `/home/lauro/dev/pb-r36s` (read-only here): `docs/FINDINGS.md` explains the game's binary,
  its controls, its first start and the online mode. Do not copy its text, point to it.

A stale document is a bug: fix it in the milestone that made it stale.

## Priorities (in order)

1. The user's phone is personal and in daily use (see "Phone").
2. Disk space on the host: the SSD is small.
3. Throughput: large, coherent milestones; the user's time for tests is the scarcest resource.
4. Token efficiency.

## Way of working

- Work through a whole phase without stopping between steps. Stop only for blockers, user decisions and T3.
- What needs the user's hands or eyes goes into the T3 queue in STATUS; go on with the next item meanwhile.
- One T3 checklist per milestone: at most 12 items, grouped by screen, each with the full path and the expected result.
- Decisions for the user are collected in STATUS with a recommendation.
- Report at the end of a milestone: what was done, which tests passed, T3 list, open risks, what comes next.

## Test levels

- T0 host: build without warnings in our own code, shellcheck, unit tests.
- T1 host runtime: the game on the PC with pbshim, symbol and ELF checks.
- T2 phone over ADB, by the agent: install, run, logs, screenshots, frame times.
- T3 phone, by the user: feel of the controls, sound by ear, Bluetooth pads, calls and interruptions.

A build that compiles proves nothing about the phone. Tests of the game process count only when the app started it:
the ADB shell has other permissions. Look at a screenshot of every measured window.

## Phone

- The public app on the phone is the owner's: never touch it. Tests use the debug build, an app of its own beside it ("PB test",
  `applicationId` + `.test`); install it after asking, `tools/phone.sh game` fills it, uninstall it when the tests are done.
- Only touch that app and its files. No system settings, no other apps,
  nothing outside the app's own folders except files the agent put there itself and removes again.
- Before starting the app or sending taps, check that the screen is on and nobody is using the phone; never unlock it.
- `release.keystore` and `release.properties` (project folder, not in Git) sign the public app: never delete or use them; only
  `tools/publish.sh`, run by the owner, does. `debug.keystore` signs the test builds.
- Its serial number, address and account names never go into the repository.

## Disk space

- Reuse the images and the Gradle cache that exist; build only what changed. The build image is a thin layer on
  `localhost/r36s-installer-android`: never remove that one.
- One copy of the game on the PC: `/home/lauro/Games/powerbomberman_linux` (read-only). Never copy it, mount it.
- `.cache/` is disposable; keep it below 5 GB. At most three APKs in `dist/`.

## Token efficiency

- Long output goes to `.cache/logs/`; read only the summary, errors and relevant lines.
- Search narrowly, never read whole subsystems of box64. Don't paste large files or diffs back to the user.

## Build

- Everything builds in the container (`tools/container`); the host is immutable Bazzite: no sudo, no packages.
- box64 is pinned; our changes are in `patches/`, made from a clean tree.
- `native/pbshim` started as a copy of pb-r36s at commit 6cac9a6. Android code goes in files of its own, so that fixes
  can move between the two.

## Git and publishing

- Commit finished steps. Never push or publish before the user tested (T3) and said OK; publishing is a script that the
  user runs. Never commit game files, keys, `.cache/`, `dist/`; run `tools/check-no-game-files.sh` before a release.

## Language and messages

- Reply in the user's language (Portuguese or English). Everything in the repository is in English, except the
  Portuguese texts of the app and README.pt-BR.md.
- Telegram (the plugin's `reply` tool): when user input is needed and at the end of a milestone, not for routine steps.
