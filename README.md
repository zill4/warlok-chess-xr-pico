# Warlok Chess XR

A card-tactics duel for XR headsets. Your deck is a poker deck and your hand is an army: fuse poker hands into monsters and fight on a 7×7 board of terrain, seated at a casino table, with your own hands or with controllers.

This repository holds the native PICO build: a C++20 engine on OpenXR and Vulkan, with no game-engine runtime underneath.

## Install

1. Download `WarlokChessXR-PICO-1.0.4.apk` from [Releases](../../releases/tag/v1.0.4).
2. Turn on developer mode on the headset and connect it over USB.
3. Install it: `pico-cli app install WarlokChessXR-PICO-1.0.4.apk --replace`

The APK holds the game's art, audio and fonts, so there is nothing else to download.

- Package: `com.crispcode.warlokchessxr.pico`
- Version: 1.0.4 (4)
- Tested on: PICO Emulator 6.3.0 (1.0.3 was also tested on a headset with PICO OS 6.2.0)

## What is here

| Path | What |
|---|---|
| `engine/core`, `engine/anim`, `engine/audio` | Logging, settings, motion curves, figure animation, sound |
| `engine/render` | The Vulkan renderer and its shaders |
| `engine/xr` | The OpenXR session, hand tracking, controllers, passthrough |
| `engine/game`, `engine/ui`, `engine/save` | The table, the duel, the run, the screens and saved runs |
| `engine/android` | The Gradle project for the APK |
| `Source/WarlokChess/Rules` | The rules, the rival AI and the run, in plain C++, with their tests |
| `engine/third_party` | Libraries and their licences |

## Build

You need the Android SDK, NDK 28.2.13676358, JDK 17, CMake and Ninja.

```bash
cmake -S engine -B engine/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build engine/build
```

CMake downloads GLM, FreeType, Ogg, Opus and Opusfile from their public repositories.

The game's art and audio are not in this repository; they ship inside the released APK. `engine/tools/build_android.sh pico` makes the PICO package and needs that art, so it can't make the complete game from this repository alone.

## Licence

© 2026 Justin Crisp. All rights reserved. The source is public to read; no licence to copy, change or redistribute the game's code or art is granted.

Third-party libraries keep their own licences: see [engine/third_party/THIRD_PARTY_LICENSES.md](engine/third_party/THIRD_PARTY_LICENSES.md).
