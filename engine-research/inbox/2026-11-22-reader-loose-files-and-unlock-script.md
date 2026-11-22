# Reader drop 2026-11-22 (2): loose files and the unlock script

Read-only look at hardreset.exe (EE 1.51). The game was not started and no game file was changed.
MEASURED = seen in the code or files. INFERRED = worked out from it. UNKNOWN = not settled.

## 1. Does the game read loose files?

- MEASURED: yes, before the archives. The general file-open routine (0x75DE10) tries three places in order:
  (a) an in-memory "virtual" file table;
  (b) the same path on disk, through the class `CFileWin32` (0x774890 -> 0x7746B0, `CreateFileA` with GENERIC_READ and OPEN_EXISTING; "is open" means handle != -1);
  (c) only if (b) fails, the packed archives (`CFilePacked`).
- MEASURED: no "mod" or "override" cvar exists. The archives are mounted from `data` + name + `.bin` (0x762220). Their entries are stored as `data/...`, so lookups use relative `data/...` paths.
- INFERRED: a relative path resolves from the working folder. That is the game folder when the game is started from its own folder, which is how it is started (see KNOWN).
- MEASURED: the script loader accepts both text and compiled scripts. It checks for a UTF-8/UTF-16 byte-order mark and the 0xFAFA bytecode mark (0x5470D0), and the Squirrel compiler is built in.

## 2. Where `sqrun` looks

- MEASURED: `sqrun <name>` builds `gameplay/debug/<name>.nut` and puts a prefix in front (0x78A720). The prefix is the value of `s_scripts_compiled_dir` (`data/scriptsbin/`) when `s_scripts_compiled_use` is on, otherwise `data/scripts/`. INFERRED: `s_scripts_compiled_use` is on by default (default "1"). The file is then opened through the disk-first routine above (0x405130 -> 0x75DE10).
- So the file would have to be at: `<game folder>\data\scriptsbin\gameplay\debug\unlockall.nut`. The `gameplay\debug` folders do not exist; they would have to be made. The console line is `sqrun unlockall`. INFERRED as a whole; it has not been tried live.

## 3. The draft script

- Written to the reader's scratchpad only (`unlock_draft\unlockall.nut`), not to the game folder or this repo.
- It calls `::q_World.GetUser()`. For each of the 45 ids (`kin`, `el`, `misc` × rows 0-4 × tiers 0-2, tiers in order so each "Required" upgrade comes first), it skips the id if `IsUpgradeActive(id)` is already true, otherwise it calls `BuyUpgrade(id, true)`. It can also call `AddXP(n, n, false)` first. It prints a count to the console.
- MEASURED from the compiled scripts: the signatures are `AddXP(xp, origXP, fromMonster)`, `BuyUpgrade(id, force)`, `IsUpgradeActive(id)` and `CanBuyUpgrade(id)`. INFERRED: `force` skips the points and level checks.
- UNKNOWN: whether buying an upgrade outside the upgrade machine also turns on the weapon mode right away, and whether it is kept in a save.
- Putting the file in place means changing the game folder. That is VR Workshop's decision; the reader did not do it.

## 4. Password check

- MEASURED: neither inbox file contains the archive password. The first file gives only its offset in the exe.
