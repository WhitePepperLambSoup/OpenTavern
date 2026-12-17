# OpenTavern

[简体中文](README.zh-CN.md)

OpenTavern is a runtime, written from scratch, for one StarCraft II arcade map: it is compatible with 星际酒馆 and plays the copy of the map that is on your own PC, in a window on Windows, on a Nintendo Switch that runs homebrew, or on an Android phone. It has a compiler and virtual machine for the map's Galaxy script, the host functions the script calls, a battle simulation driven by the game's data files, an OpenGL renderer, sound, and controls for mouse, touch and gamepad.

| | |
|---|---|
| ![Choosing a hero](docs/heroes.jpg) | ![A card in the tavern](docs/tavern.jpg) |
| ![Two armies before a fight](docs/armies.jpg) | ![A late fight](docs/battle.jpg) |

Screenshots of the PC version at the resolution of the Switch, 1280x720. The art in them comes from the game and the map and belongs to its owners, see [NOTICE.md](NOTICE.md).

This is a non-commercial hobby project. It is not affiliated with, endorsed by or supported by Blizzard Entertainment, the authors of the map, or Nintendo.

- **No game content is included.** Apart from the four screenshots above, there are no models, pictures, sounds, texts, data tables, scripts or map files in this repository, and none in its releases. You need your own lawful copy of StarCraft II and of the map. Everything is read from there, on your PC, and stays with you: do not pass on the files the tools create.
- The code was written independently and contains no code or assets of Blizzard or of the map's authors. It does refer to functions, cards, units and data entries by name where it has to. The owner of this project read the map's script and the game's data files and compared the behaviour with their own replays.
- The program does not connect to Battle.net and does not bypass any Battle.net login or licence check.

Thanks to the authors of 星际酒馆. The game is theirs; this project only exists because the map is fun to play. If you like it, play it and support it on the original platform.

**Rights holders:** if anything here concerns you, please open a [GitHub Issue](../../issues) and it will be dealt with. See also [NOTICE.md](NOTICE.md).

## State

Work in progress, version 0.1.0. Expect rough edges.

Works:

- The map's own script runs unchanged: tavern, cards, upgrades, rounds, opponents, ranking, unlocks kept in a local save.
- Whole matches against seven computer players. An own computer player can replace the map's shopping routine (optional, see below).
- Battles, with the weapons, abilities, behaviours and effects the map uses. Replayed with the same units, 534 battles recorded in the original game end with the same winner in about 85 % of cases. The comparison tool is not in this repository, because it contains passages of the map's script.
- One full match has been played on a real Switch, with version 0.1.0. The changes since then are listed in the [changelog](CHANGELOG.md).
- After a match: a ranking, and another match without leaving the program.
- The Android version plays whole matches on the emulator. It has not been tried on a real phone yet.

Does not work, or not well:

- In about 15 % of those battles the other side wins. Movement and targeting in crowds are only approximated, and some abilities and effects are simplified or missing.
- Speed on the Switch with version 0.1.0: about 55 frames per second early in a match, 8 to 12 in late fights. The drawing has been made cheaper since; not measured on the console yet.
- No multiplayer. One person plays against the computer.
- The picture is not the original's: lighting, particles and some effects are simplified.
- Only the Simplified Chinese version of the texts is supported. Other versions of the map than the one it was developed with may need changes.

## What you need

- Windows (developed on Windows 11), and StarCraft II with Simplified Chinese text installed.
- The map, downloaded by playing it once in StarCraft II, and one replay of it in your `Documents\StarCraft II` folder. The replay tells the tools which cached files belong to the map.
- Python 3 with `numpy` and `Pillow`, and `ffmpeg` on the `PATH`.
- For the PC version: g++ (MinGW-w64) with static freetype, harfbuzz, libpng, bzip2 and zlib. Tested with g++ 13.2 from Strawberry Perl, which brings all of them. A graphics driver with OpenGL 3.3.
- For the Android version: the Android SDK with NDK, CMake, build-tools 35 and platform 34 or later, a JDK (Android Studio brings one), the sources of FreeType 2, and the Python package `astc-encoder-py`. The phone needs Android 8.0 or later on a 64-bit ARM processor, with OpenGL ES 3.0 and ASTC.
- For the Switch version: Docker with the image `devkitpro/devkita64`, and a console that can run homebrew.

## Build

PC, in PowerShell:

```powershell
.\build_pc.ps1                             # or: -freetype <folder with ft2build.h>
```

This makes `work\tavern.exe` (the game), `work\test_run.exe` and `work\arena.exe` (both without pictures).

Switch:

```
docker run --rm -v "<this folder>:/src" devkitpro/devkita64 bash /src/build_nx.sh
```

This makes `work/nx/tavern.nro`. `TITLE`, `AUTHOR` and `ICON` can be set with `-e`; without them the program is called OpenTavern and has libnx's default icon.

Android, in PowerShell, after the local files described below have been made:

```powershell
python tools\pack_phone.py work\tavern.pak work\tavern_phone.pak
.\build_android.ps1 -FreeType <folder with the sources of FreeType 2>      # also: -Title, -Icon, -Abi x86_64 for the emulator
```

This makes `work\android\tavern.apk`, about 510 MB, with the game's files inside. It is for your own devices; do not pass it on.

## Try it without StarCraft II

`demo/` holds a small example with made-up units, numbers and script. It checks the script compiler, the virtual machine and the battle simulation, and needs neither the game nor any library. In the project folder, on Linux or on Windows with MinGW:

```sh
mkdir work
g++ -std=c++17 -O2 -w -pthread -o work/demo demo/demo.cpp src/galaxy.cpp src/host.cpp src/host_data.cpp src/battle.cpp src/battle_fx.cpp
work/demo demo
```

Two small teams fight, and the last lines say who won. The same is done for every change by [the workflow](.github/workflows/ci.yml).

## Make the local files from your own install

Everything goes to `work\`, which git ignores. Run these in the project folder:

```powershell
$env:SC2_DIR = "<your StarCraft II folder>"

# the map and what it depends on, from your Battle.net cache
python tools\unpack.py

# data tables, script libraries and texts of the game
python tools\casc.py $env:SC2_DIR get "^(mods/(core|liberty|swarm|void|voidmulti)\.sc2mod|campaigns/(liberty|swarm|void)\.sc2campaign)/(base\.sc2data/(gamedata|triggerlibs)|zhcn\.sc2data/localizeddata)/.*\.(xml|galaxy|txt)$" work\sc2
Copy-Item work\sc2\mods\voidmulti.sc2mod work\voidmulti -Recurse

# optional: the own computer player, adapted to the names in your copy of the map; without it the map's own routine is used
python tools\ai_build.py

# all rules in one file (needed on the Switch, loads faster on the PC)
.\work\test_run.exe work src 1 "save=work\tavern.rules*abil,actor,behavior,effect,mover,requirement,requirementnode,reward,skin,skinpack,targetsort,unit,upgrade,validator,weapon"

# models, textures, interface, fonts and sounds the map uses
python tools\pack.py work\tavern.pak
```

## Play

PC:

```powershell
.\work\tavern.exe work src                 # options: size=1600x900  mute=1  bank=<folder for saves>
```

Switch: `tools\make_card.ps1 <SD card or folder>` puts `tavern.nro`, `tavern.rules` and `tavern.pak` into `switch\tavern`. Start the homebrew menu by holding R while opening an installed game; started from the album it gets too little memory. `log.txt` next to the program tells what happened, and `tools\crash.ps1` turns the addresses in it into functions and lines.

Android: copy `tavern.apk` to the phone and open it there, or run `adb install work\android\tavern.apk`. The app asks for no permissions and does not use the network. `log.txt`, `log_before.txt` and `log_crash.txt` are in `Android/data/io.github.opentavern/files`. `tools\phone_test.ps1` drives the app through `adb` and takes screenshots.

## Test the simulation

No window is needed for these.

```powershell
.\work\test_run.exe work src 300           # runs 300 seconds of game time and reports script errors, missing functions and battle figures
.\work\arena.exe work src 1 4200 1=0001 2=0001 3=0002 4=0002 5=0001 6=0001 7=0001      # a whole match among computer players, seed 1
python tools\arena.py 20 1 "smart=1" "smart=0"                                          # own computer player against the map's routine, 20 matches
```

`tools/armhost/run.sh` starts the real Switch program on a PC, with a stand-in for the console's kernel and graphics chip. It finds crashes and measures memory; it draws nothing.

## Layout

| Place | What |
|---|---|
| `src/galaxy.*` | Galaxy script: compiler and virtual machine |
| `src/host*.cpp` | functions the script calls, data tables, saves |
| `src/battle*.cpp` | units, movement, weapons, abilities, effects |
| `src/scene.*`, `src/render.*`, `src/ui.*`, `src/sound.*` | picture, interface, sound |
| `src/game.*`, `src/main_pc.cpp`, `src/main_nx.cpp`, `src/heap_nx.cpp`, `src/main_android.cpp` | the program, its PC, Switch and Android front ends |
| `android/` | what the Android app needs besides: its page, its manifest, the build file for the program |
| `src/brain.cpp` | a small network as computer player; reads `work/brain.net`, which is not included |
| `src/tavern_ai.txt`, `src/weights.tsv` | own computer player, and what it learned in matches against itself |
| `src/test_run.cpp`, `src/arena.cpp`, `src/test_compile.cpp`, `src/ask.cpp` | programs without pictures, for tests |
| `tools/` | reading your own install, map and replays; making the pack; practice matches |
| `tools/armhost/` | the Switch program under emulation (MIT, see the licence there) |
| `demo/` | example without game content (CC0) |

## Licence

Copyright (C) 2026 WhitePepperLambSoup

GPL-3.0-or-later, see [LICENSE](LICENSE); `tools/armhost` is under the MIT licence, `demo` under CC0-1.0. The licence covers the code in this repository only, not the game, the map, or the files you make from them. Third-party rights and libraries: [NOTICE.md](NOTICE.md).
