# Power Bomberman for Android

[Leia em português](README.pt-BR.md)

[Power Bomberman](https://www.bombermanboard.com/viewtopic.php?t=1925) is an unofficial Bomberman fan game for computers.
This app runs its **Linux version, 0.7.8c**, on Android phones, with touch buttons you can arrange yourself and support for gamepads.

**The game is not included.** It is free, but it belongs to its authors: you download it from their page. This project is not made or supported by them.

## What you need

- A phone or tablet with **Android 10 or later** and a 64-bit ARM processor.
- About **1.3 GB** free while installing, 700 MB afterwards.

## Install

1. Download the `.apk` file from the [releases](https://github.com/laurorual/Power-Bomberman-Android/releases) and open it. Android asks for your permission to install apps from outside its store.
2. Open the app and tap **Open the official page**. Download the **Linux** version, `powerbomberman078c_linux.tar.gz` (551 MB). Do not unpack it.
3. Back in the app, tap **Choose the file** and pick the download. When it is installed, the app offers to delete it.
4. Tap **Play**. The first start prepares the game's stages and takes a few minutes, only this once.

## Controls

| Button | In the game |
|--|--|
| Direction | Move |
| A | Bomb, confirm |
| B, C, D, L, R | The game's buttons of the same names |
| START | Pause |
| CHAT | Chat, in an online room |
| ☰, or the Back gesture | The app's menu: continue, controls, save and quit |

- **Touch:** in *Controls, Touch buttons* you can move, resize, fade or hide each button, or start from the *Simple*, *Complete* or *Left-handed* arrangement.
- **Gamepads:** pair one over Bluetooth in your phone's settings, or plug it in. The touch buttons hide by themselves. Up to four people can play on one phone, and the buttons can be changed.
- When the game asks for text, such as your nickname, your phone's keyboard opens.

## Your progress

It stays when you update the app or install the game again. **Uninstalling the app deletes it:** save a copy first in *Game files, Save a copy*.

## For developers

The original x86_64 program runs in **box64**, built for Android; **pbshim** replaces X11 and desktop OpenGL with OpenGL ES, and the app shows the picture and passes on touches and gamepads. The game's files are never changed.

- [Architecture](docs/PLAN.md), [what we found](docs/FINDINGS.md), [state](docs/STATUS.md)
- `app/`: the app. `native/`: pbshim and pbhost. `patches/`: our changes to box64. `tools/`: build and tests.

## Credits and licences

- The Power Bomberman team, for the game.
- [box64](https://github.com/ptitSeb/box64), by ptitSeb and contributors (MIT).
- [OpenAL Soft](https://github.com/kcat/openal-soft), by Chris Robinson and contributors (LGPL).

This project's own code has the [MIT licence](LICENSE). The licences of everything in the app are in [`licences`](app/src/main/assets/licences/README.txt), and in the app under *Help*.
