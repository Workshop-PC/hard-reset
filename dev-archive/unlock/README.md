# Unlock-everything draft (2026-11-22, NOT TESTED)

`unlockall.nut` force-buys all 45 upgrades (kin/el/misc, rows 0-4, tiers 0-2) for the console command `sqrun unlockall`.

- Where it would go: `data\scriptsbin\gameplay\debug\unlockall.nut` under the game folder. The game reads a plain file
  before its packed archives (MEASURED by the reader from the exe), so this should be found. INFERRED, not tried.
- Then in the game: Ctrl + the key left of 1, Backspace twice, `sqrun unlockall`, Enter.
- God mode needs no file: `imbad` in the console (MEASURED by name and help text, not tried).
- Unknown: whether the weapon modes switch on at once, and whether they stay in a save.
- Putting the file in the game folder is a new numbered build (builds.py snap) once tested.
