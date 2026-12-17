# Contributing

Bug reports and patches are welcome, in English or Chinese.

**Never attach or commit**

- game files or map files (`.SC2Map`, `.SC2Mod`, `.s2ma`, `.m3`, `.dds`, `.ogg`, scripts, data tables, texts), whole or in part,
- anything made from them: `tavern.pak`, `tavern.rules`, `tavern.apk`, the folder `work/`, or builds packed together with them,
- replays, or logs and screenshots that show names of other people.

Describe what you saw in your own words: the round, the cards, what the original does, what OpenTavern does. `log.txt` is fine; look through it first.

**Patches**

- Write the code yourself. Do not paste or translate passages of the map's script or of Blizzard's files. Calling a function of the map by its name is fine.
- Do not put in numbers copied from the game's data; read them at run time from the user's own copy.
- Found something in another project? Name it and its licence in the pull request. It has to be compatible with GPL-3.0-or-later.
- Keep the style of the file: terse, few comments, no new dependencies without need.
- Say how you tested. The example in `demo/` must still build and run (see the README). With the game at hand, `build_pc.ps1` must succeed, and `work\test_run.exe work src 300` should show no new script errors.

By contributing you agree that your work is published under GPL-3.0-or-later (in `tools/armhost`: MIT).
