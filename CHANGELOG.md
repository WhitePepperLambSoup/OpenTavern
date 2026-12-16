# Changelog

## Unreleased

- `demo/`: an example with made-up units and script, which checks a build without any game files.
- A workflow that builds the parts without graphics on Linux and runs the example.

## 0.1.0 - 2026-12-17

First public version.

- Compiler and virtual machine for Galaxy script; host functions, data tables and local saves for the map 星际酒馆.
- Battle simulation from the game's data files. The winner agrees with the original in about 85 % of 534 recorded battles.
- OpenGL renderer, interface, sound; mouse, touch and gamepad.
- PC version, and Switch version with log and crash reports. One full match played on a real Switch: about 55 frames per second early, 8 to 12 in late fights.
- Own computer player that learns card values from matches against itself.
- Tools that read the user's own install, map cache and replays, and make the local pack.
- `tools/armhost`: runs the Switch program on a PC.
