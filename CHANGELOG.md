# Changelog

## Unreleased

- `demo/`: an example with made-up units and script, which checks a build without any game files.
- A workflow that builds the parts without graphics on Linux and runs the example.

From the first match on a real Switch (these changes have been run on the PC and in the simulator so far, not yet on the console):

- Life bars are always shown during a fight. A bar at the top compares the life left in both armies, and every player's life is shown as a number.
- An end page with the ranking, and another match without leaving the program. A match can also be restarted from the keys page.
- Larger cards and buttons; a tap slightly beside a button or a unit still counts.
- Effects attached to units follow the size rules of the data files. Several were drawn far too large.
- Effects that kill without an amount of damage (a stand-in unit that is removed, for example) no longer count as damage dealt.
- Looks and sounds that start with an ability, such as Stimpack, are shown and heard.
- A lasting healing effect is one model on its target, not a new one with every tick.

## 0.1.0 - 2026-12-17

First public version.

- Compiler and virtual machine for Galaxy script; host functions, data tables and local saves for the map 星际酒馆.
- Battle simulation from the game's data files. The winner agrees with the original in about 85 % of 534 recorded battles.
- OpenGL renderer, interface, sound; mouse, touch and gamepad.
- PC version, and Switch version with log and crash reports. One full match played on a real Switch: about 55 frames per second early, 8 to 12 in late fights.
- Own computer player that learns card values from matches against itself.
- Tools that read the user's own install, map cache and replays, and make the local pack.
- `tools/armhost`: runs the Switch program on a PC.
