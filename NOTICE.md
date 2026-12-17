# Notice

## Rights of others

StarCraft II, its name and trademarks, and its art, models, sounds, texts, scripts and data belong to Blizzard Entertainment, Inc. Nintendo Switch is a trademark of Nintendo. Android is a trademark of Google LLC. OpenTavern is not affiliated with, endorsed by or supported by any of these companies.

The design and content of the arcade map 星际酒馆 belong to its author(s) and/or Blizzard Entertainment, according to Blizzard's policy for custom games.

The screenshots in `docs` show the program at work with art of the game and the map. They are there only to show what the project does, are not covered by the licence of this repository, and will be taken down if a rights holder asks for it.

Nothing else of this material is part of this repository. Names of functions, cards, units and data entries appear in the code where it has to refer to them, and the map is named only to say what the program is compatible with.

The licence in [LICENSE](LICENSE) covers the code in this repository and nothing else. It does not cover files made on your PC from your own copy of the game and the map (`work/`, `tavern.pak`, `tavern_phone.pak`, `tavern.rules`, `tavern.apk`); they contain material of the rights holders above. Keep them to yourself.

Rights holders can reach the owner of this project through a GitHub Issue.

## Code and knowledge from others

- `tools/armhost` comes from [sts2-switch](https://github.com/WhitePepperLambSoup/sts2-switch) and stays under the MIT licence, see [tools/armhost/LICENSE](tools/armhost/LICENSE).
- The table of particle fields in `tools/m3_fx.py` (order, sizes, versions) follows `structures.xml` of [m3addon](https://github.com/SC2Mapster/m3addon) by Florian Köberle and others, which is licensed under the GNU GPL, version 2 or later. The credits for the research into the m3 format are listed in that file.
- The readers for CASC, MPQ, replay and m3 files in `tools/` are own code. These formats were worked out and described in public by others before, among them the authors of [CascLib](https://github.com/ladislav-zezula/CascLib), [StormLib](https://github.com/ladislav-zezula/StormLib), [s2protocol](https://github.com/Blizzard/s2protocol) and m3addon.
- Everything in `demo` (units, numbers, names, script) was made up for this project and is dedicated to the public domain under CC0-1.0, see [demo/LICENSE](demo/LICENSE).

## Libraries

Not included here, but linked into the programs you build:

| Library | Licence | PC | Switch | Android |
|---|---|---|---|---|
| [FreeType](https://freetype.org) | FreeType License or GPL-2.0 | x | x | x |
| [HarfBuzz](https://github.com/harfbuzz/harfbuzz) | MIT (old style) | x | x | |
| [libpng](http://www.libpng.org/pub/png/libpng.html) | libpng License | x | x | |
| [zlib](https://zlib.net) | zlib License | x | x | the system's |
| [bzip2](https://sourceware.org/bzip2/) | bzip2 License (BSD style) | x | x | |
| GCC runtime (libstdc++, libgcc) | GPL-3.0 with GCC Runtime Library Exception | x | x | |
| [LLVM](https://llvm.org) runtime (libc++, libunwind, compiler-rt) | Apache-2.0 with LLVM Exceptions | | | x |
| MinGW-w64 runtime, winpthreads | ZPL-2.1, MIT, BSD and public domain | x | | |
| [libnx](https://github.com/switchbrew/libnx) | ISC | | x | |
| [newlib](https://sourceware.org/newlib/) | BSD style, several authors | | x | |
| [Mesa](https://mesa3d.org) (EGL, glapi), libdrm_nouveau | MIT | | x | |

Portions of this software are copyright of The FreeType Project (www.freetype.org). All rights reserved.

The tools use [NumPy](https://numpy.org) (BSD-3-Clause) and [Pillow](https://python-pillow.org) (MIT-CMU), for phones also [astc-encoder-py](https://pypi.org/project/astc-encoder-py/) with Arm's [astcenc](https://github.com/ARM-software/astc-encoder) (Apache-2.0), and start [FFmpeg](https://ffmpeg.org) as a separate program.

The picture in `src/notice.inc` was drawn by `tools/notice.py` with Noto Sans SC (SIL Open Font License 1.1). The font itself is not included.
