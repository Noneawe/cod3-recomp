# Call of Duty 3, recompiled for Linux and Android

An unofficial native port of the single-player game from the Xbox version of Call of Duty 3 (USA, Europe disc), made by static recompilation: the game's machine code is translated to C and compiled for x86-64 and arm64. No emulator.

![Chambois on Android](docs/screenshots/android-chambois.jpg)

| Linux | Android |
|---|---|
| ![](docs/screenshots/linux-camp.jpg) | ![](docs/screenshots/android-tank.jpg) |
| ![](docs/screenshots/linux-forest.jpg) | ![](docs/screenshots/android-mayenne.jpg) |
| ![](docs/screenshots/linux-dugout.jpg) | ![](docs/screenshots/android-hostage.jpg) |
| ![](docs/screenshots/linux-title.jpg) | ![](docs/screenshots/android-island.jpg) |

The red bar on the phone pictures shows only during automated tests.

## State

Works: films, menus, saving, the start of all 14 missions, touch controls, the settings menu (F1, or Back+Start on a pad). The game, the renderer and the vertex work run on separate cores.

The game itself stops at 30 fps.

| Device | Render scale | fps at the start of the missions |
|---|---|---|
| Xiaomi 2510ERA8BG (Snapdragon SM7635, Adreno 810) | 1x | 28-30, missions 1, 3, 4, 10, 11, 12 and 13 measured |
| the same phone | 2x | 27-30, mission 13 measured |
| Redmi Note 11 Pro (Helio G96, Mali-G57) | 1x | usually 29-30, dips to 21-28 in missions 1, 3, 4, 10, 11, 12 and 13 |
| PC with an Intel Pentium N6000 | 1x | 29-30 |

Missions are numbered from 0, as in the test scripts.

Not checked: the missions past their first minutes, other editions of the disc. Multiplayer is a separate program on the disc and is not ported.

## Install on Android

1. Install the APK from Releases (Android 13 or newer, arm64, Vulkan 1.1).
2. Unpack the disc image of **your own** copy into a folder named `game_files` (`default.xbe` directly inside).
3. Start the app once, then copy the folder (about 4 GB) to `Android/data/local.cod3/files/`:
   `adb push game_files /sdcard/Android/data/local.cod3/files/`

No game data is in this repository or in the APK. Saves are in `saves/` beside `game_files`.

Touch: the left half of the screen moves, the right half aims; LT and RT can be held while the same finger goes on aiming. A pad works too.

## Build

You need your own disc in `game_files/`, Python with `capstone`, CMake and Ninja.

1. `./regen.sh --disasm` translates `default.xbe` to C in `src/recomp/gen/`, which is not in the repository.
2. Linux: put SDL2, Vulkan and glslang (static) in `deps/{include,lib}`, then
   `cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release && ninja -C build/linux cod3`, and run `./build/bin/cod3` from this folder.
3. Android: SDL2 and glslang come from Takedawn's `tools/android/fetch-deps.sh`; then `android/build-apk.sh`.

`COD3_PGO=gen` builds a version that records a profile, `use` (the default) compiles after one. The Android profile is `pgo/android.profdata`; the one for GCC belongs to one machine's folders, so make your own.

`run-test.sh` (Linux) and `android/bench.sh` start any mission and measure it, on a copy of the saves.

## What the game needed

- The mission scripts are cooperative threads that swap stacks in assembly: each gets a host stack of its own (`src/recomp_manual.c`).
- The main loop spun until the next frame was due. It sleeps now, which gave the renderer the power it was short of.
- SSE rounding: the game computes with truncation. Without it its sine was wrong near right angles and walls vanished for single frames (`xboxrecomp/tests/mxcsr`).
- Four terrain shaders in the game's data add the light of explosions a second time, without texture; corrected at start (`src/main.c`).
- Kernel events on the stack that the game resets by plain writes, and file reads that must complete only in an alertable wait.
- Functions the analysis does not find (`config/seed_functions.json`, `config/extra_functions.json`).

## Thanks to

This port exists because of:

- **[xboxrecomp](https://github.com/sp00nznet/xboxrecomp)** by sp00nznet and its [contributors](xboxrecomp/CONTRIBUTORS.md): the Xbox recompiler and runtime.
- **[Takedawn](https://github.com/xenophobentx/takedawn)** by xenophobentx and contributors: the Burnout 3 port that showed the way, and [its fork of xboxrecomp](https://github.com/xenophobentx/xboxrecomp) with the Vulkan renderer, settings menu, touch controls and Android support used here.
- **[xemu](https://github.com/xemu-project/xemu)**: the sound processor and GPU register code.
- **SDL2, glslang, Dear ImGui**: window, input, shaders and the menu.
- **Treyarch and Activision**: the game.

Written with AI assistance (Claude).

## Licence

MIT, as xboxrecomp ([LICENSE](LICENSE)); the parts from xemu are LGPL-2.1-or-later ([NOTICE](NOTICE)). Not affiliated with or endorsed by Activision, Treyarch or Microsoft. Call of Duty is a trademark of Activision.
