# Reader drop 2026-11-22: unlocking, config, switches, logs

From a read-only look at hardreset.exe (Extended Edition 1.51, "Final", built Apr 26 2012), its data\*.bin archives, and an older profile folder that had been set aside. The game was not started.
MEASURED = seen in the files. INFERRED = worked out from what was seen. UNKNOWN = not settled.

## 1. Unlocking

- MEASURED: the console has a god-mode command, `imbad`. Help text: "Makes player immortal." Type: Ctrl + the key left of 1, Backspace twice, `imbad`, Enter. INFERRED: `imbad 0` turns it off. It takes an optional true/false and runs the script function `immortal(b)` -> `q_World.GetPC().SetImmortal(b)`.
- MEASURED: there is no give-all, unlock-all or points command, and no cvar that grants points. Upgrades are 45 entries in the player template (`kin_0_0`..`kin_4_2`, `el_0_0`..`el_4_2`, `misc_0_0`..`misc_4_2`). Each has `Active`, `Required` and `LevelRestrict`, and costs `SkillPoints`. Script functions: `q_World.GetUser().AddXP(n)` (levels you up and grants SkillPoints) and `BuyUpgrade(id, force)`.
- MEASURED: `sqrun <file>` runs `gameplay/debug/<file>.nut` from the script folder. No debug scripts ship. INFERRED: a small .nut file that calls `AddXP` or `BuyUpgrade(id,true)` for every id would unlock everything. UNKNOWN: whether the game reads loose files from outside its archives. This route means adding a file under the game folder, which is VR Workshop's call.
- MEASURED: `menu_upgrades` (opens the upgrade screen from anywhere, INFERRED), `start_level <name>` (names: level2, low3, low3b, low4, level11, mid1, mid3, dlc1_crusher, dlc1_junkyard, dlc1_factory, dlc1_factory_inside, dlc1_boss_arena), and the cvars `d_enable_level_select` ("Allow level select menu"), `d_force_enable_heroic`, `g_damage_to_enemies_multiplier`, `g_radar_shows_all` and `s_fly_mode`.
- MEASURED: saves are plain zips (`meta` XML plus `bin`, a tagged binary table), and the cvar `g_binary_saves` exists. INFERRED: with `g_binary_saves 0`, saves may come out as editable text.
- MEASURED: the archives are ZipCrypto zips. Their password is a plain string at file offset 0x68346C in hardreset.exe. The scripts are compiled Squirrel (RIQS), so their names can be read.
- Note: patch 1.0 said console commands were "removed for the time being". MEASURED: the command table is still in 1.51, and the dispatcher had no gate in front of `sqrun` or `imbad`. UNKNOWN until tried live.

## 2. Config and saves

- MEASURED: `~\Documents\Hard Reset Extended\profiles.cfg` (`active_profile = <name>`) and `profiles\<name>\config.cfg`, `binds.cfg`, `profile.bin` and `save_<hash>.bin`. Cvar `s_use_my_documents`. The current folder holds only `cache\`: no profile yet.
- MEASURED cvar names (form `name "value"`): `s_sound_musicvolume "0"`, `r_fullscreen "0"`, `r_win_width "1280"` and `r_win_height "720"` (these are the defaults), `r_win_pos_x/y`, `r_fullscreen_modes "1280x720"` (fullscreen only), and `s_skip_logo "1"` (skips the intro films).

## 3. Command line

- MEASURED: `-benchmark` or `/benchmark` only, and it is compared against the whole command line. No `-window`, `+exec`, `+map` or `-dev` strings. INFERRED: there are no other switches. `autoexec.cfg` is run at start (where it is looked for is UNKNOWN).

## 4. Logs

- MEASURED: no log file name in normal runs. `s_logs_enabled` and `s_console_show_custom_logs` send logs to the console. `crash.txt` and `crash.dmp` are written on a crash. INFERRED: they go to the working folder (the game folder). `benchmark_results.txt` and `navmesh_errors.log` also exist.
