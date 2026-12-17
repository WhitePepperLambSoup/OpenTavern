# Changelog

## Unreleased

Android:

- A version for phones and tablets with Android: `build_android.ps1` makes one `.apk` with the program and the files made from your own install. Touch, gamepad and sound work as on the Switch, a match pauses while another app is in front, and `log.txt` tells of crashes.
- `tools/pack_phone.py` turns the pictures of the pack into ASTC, because the graphics chips of phones do not read DXT.
- Tried on the emulator only so far (Android 16): whole matches, other matches after them, tablet shape, gamepad keys, and what happens after a crash. Speed and heat on a real phone are not known yet.
- The interface is sent to the graphics driver once per picture instead of once per piece, on all systems. On the emulator the tavern took 25 to 48 ms per picture before and 8 ms after.

Other things:

- Screenshots on the first page.
- `demo/`: an example with made-up units and script, which checks a build without any game files.
- A workflow that builds the parts without graphics on Linux and runs the example.

From the first match on a real Switch (these changes have been run on the PC and in the simulator so far, not yet on the console):

- An end page with the ranking, and another match without leaving the program. A match can also be restarted from the keys page.
- Larger cards and buttons; a tap slightly beside a button or a unit still counts.
- Effects attached to units follow the size rules of the data files. Several were drawn far too large.
- Effects that kill without an amount of damage (a stand-in unit that is removed, for example) no longer count as damage dealt.
- Looks and sounds that start with an ability, such as Stimpack, are shown and heard.
- A lasting healing effect is one model on its target, not a new one with every tick.
- The two army values above a fight no longer overlap from ten thousand on.

Computer players:

- `src/brain.cpp`: a small network (220,000 numbers, plain C++) can play the shopping phase. It sees what a player sees and acts through the map's own functions. In 20 matches with real fights, four seats each, it came in at 2.75 on average and the written rules at 6.25; all 20 first places were its own.
- The trained numbers are not in this repository: the file holds the names of the map's cards, some of which are names of people. Without `work/brain.net` the written rules play. The training programs need a shortened copy of the map's script and are left out as well.
- A switch between the two on the keys page, when the file is there.

Speed and loading (measured on the PC, the real console is still to be tested):

- Models have up to seven coarser versions for small sizes on the screen (`tools/thin.py`, `tools/thin.cpp`), surfaces seen from behind are left out, and each kind of material has its own small shader. The graphics chip of the test PC needs 20 to 30 % less time in late fights.
- The pack is compressed and lies in the order of loading: 452 MB instead of 675 MB, 214 MB of it read at the start instead of 373 MB. Packs of older versions are refused, make a new one with `tools/pack.py`.
- On the Switch: the official 460.8 MHz mode for handheld play is asked for, and the picture gets simpler in eight steps when the graphics chip cannot keep up.

## 0.1.0 - 2026-12-17

First public version.

- Compiler and virtual machine for Galaxy script; host functions, data tables and local saves for the map 星际酒馆.
- Battle simulation from the game's data files. The winner agrees with the original in about 85 % of 534 recorded battles.
- OpenGL renderer, interface, sound; mouse, touch and gamepad.
- PC version, and Switch version with log and crash reports. One full match played on a real Switch: about 55 frames per second early, 8 to 12 in late fights.
- Own computer player that learns card values from matches against itself.
- Tools that read the user's own install, map cache and replays, and make the local pack.
- `tools/armhost`: runs the Switch program on a PC.
