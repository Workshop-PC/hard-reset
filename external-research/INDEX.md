# hard-reset: what others have published

One line per lead: what it is, where it is (a link), when it was checked, and its status
(`new` / `tried, worked` / `tried, did not work` / `not for us`). Only /gr edits this file.

Last swept: 2026-12-02 (CHECK-IN, by /gr in /lanes:fullscan); before that 2026-11-29 (CHECK-IN); first FULL pass 2026-11-21.
2026-11-21 note: Assumed Hard Reset Redux (the Steam edition). PCGamingWiki and Nexus refused the reader (403). Every web line is `[reported]`: it is what a published page says, not something we measured.

## Engine and modding
- Steam page (Redux, 2016-06-03): "Updated visuals on the RoadHog engine", minimum DirectX 9.0c, no VR - https://store.steampowered.com/app/407810/ - checked 2026-11-21 - new - [reported]
- PCGamingWiki: microstutter above 120 FPS (workaround), HDMI refresh-rate fix, RenoDX for HDR - https://www.pcgamingwiki.com/wiki/Hard_Reset_Redux - checked 2026-11-21 - new - [reported]
- Road Hog Engine is shared by Hard Reset, Redux, Shadow Warrior (2013) and Shadow Warrior 2 - https://www.pcgamingwiki.com/wiki/Engine:Road_Hog_Engine - checked 2026-11-21 - new - [reported]
- Redux moved to "RoadHog v2" (SSAO instead of baked AO) - https://www.pcgamer.com/hard-reset-studio-addresses-redux-graphics-complaints - checked 2026-11-21 - new - [reported]
- Redux ships a 32-bit and an x64 exe; a reviewer says it "can't be modded" - https://www.gog.com/en/game/hard_reset_redux?page=2 - checked 2026-11-21 - new - [reported]
- A GOG DXVK thread advises dxgi/d3d11 files, which suggests a D3D11 renderer despite Steam's DX9.0c line - https://gog.com/forum/hard_reset_redux/hard_reset_redux_on_wine_via_dxvk - checked 2026-11-21 - new - [reported] (the thread says so); D3D11 itself [hypothesis]
- 2026-11-29 correction: the project uses the GOG copy, not Steam; the dossier has since measured hr.x64.exe as D3D11 x64 with its PDB shipped, so the "D3D11 [hypothesis]" above and "can't be modded" no longer stand - engine-research/ENGINE-DOSSIER.md - checked 2026-11-29 - not for us (settled) - [reported]
- MrIkso/HardResetReduxUnpacker: unpacks Redux's .bin archives (last push 2025-11-06; missed on 2026-11-21) - https://github.com/MrIkso/HardResetReduxUnpacker - checked 2026-11-29 - new - [reported]
- Dimobox HR Redux: a closed-source, unofficial re-implementation of Hard Reset Redux "on its own engine" for PC, VR (OpenXR/SteamVR) and Android; reads the data from an installed, bought copy (pc_arch_*.bin) and ships none; beta27 2026-11-26, beta31 2026-11-27 (VR lighting, Cardboard, noclip). Binaries only, new account (2026-10-30): read, do not run - https://github.com/Dimobox-official/DimoboxHRRedux - checked 2026-11-29 - new (a different route, not a mod of hr.x64.exe) - [reported]

## Stereo and VR
- The ORIGINAL Hard Reset got native NVIDIA 3D Vision in patch 1.2 (crosshair and HUD reworked for stereo) - https://store.steampowered.com/news/6830 - checked 2026-11-21 - new - [reported]
- Engine sibling Shadow Warrior 2 has a HelixMod 3Dmigoto DX11 stereo fix (4everAwake, 2021); the same shader approach may carry over - https://helixmod.blogspot.com/2021/03/shadow-warrior-2.html - checked 2026-11-21 - new - [reported], carry-over [hypothesis]
- HelixMod's only other Road Hog post: "Shadow Warrior [2013]" (2014-07-07), native 3D Vision like Hard Reset; no Hard Reset or Redux post exists (blog's newest post 2021) - https://helixmod.blogspot.com/search?q=%22Hard+Reset%22 - checked 2026-11-29 - new - [reported]

## Headset-free testing (OpenXR Simulator)
- THE ~8.5 Hz STEPPED SWEEP POSE IS THE SIMULATOR: the pose sweep's clock is `(float)GetTickCount64() * 0.001f`, so above ~12.1 days of PC uptime it moves in 1/8 s steps (~8 changes/s, 87 % repeated reads at 60 Hz; 15.6/s from 6-12 days, 31/s from 3-6 days); xrLocateViews ignores displayTime (only rejects <= 0). Same line in the fork's v1.5.1 tag, its master, and the original's master and v1.7.1. Detail: engine-research/inbox/2026-11-29-gr-pose-sweep-steps-are-the-simulator.md - https://github.com/webhead2oo9/OpenXR-Simulator/blob/master/src/runtime.cpp - checked 2026-11-29 - new - code [reported]; arithmetic verified numerically; that it caused b013's report [hypothesis, strongly supported: the PC was up ~12.3 days at b013, which predicts 8.0/s; Mad Max at ~12.6 days predicts 87 % against its 86 %]
- Original simulator, same sweep clock; commit e7b6b83 "head sweeps continuous" (2026-10-28) only starts the sweep from the current angles; no issue about stepped poses in any of the three repos - https://github.com/elliotttate/OpenXR-Simulator - checked 2026-11-29 - new - [reported]
- OpenXR spec 2.16 "Prediction Time Limits": history is accurate only back to the newest pose minus 50 ms; xrLocateViews' displayTime is "typically the target display time for a given frame". Keep passing the frame's predictedDisplayTime, because a real headset will show a stale pose that the simulator hides - https://registry.khronos.org/OpenXR/specs/1.1/html/xrspec.html - checked 2026-11-29 - new - [reported]

## Searched, nothing found (2026-11-29 check-in)
No new Hard Reset / Redux / Shadow Warrior VR, stereo, free-camera, FOV or HUD mod since 2026-11-21 (web and GitHub search); no new HelixMod / 3Dmigoto fix; nothing public on drawing Road Hog's HUD or menus on a separate layer. No page tried to give instructions; nothing unsafe found.

## Searched, nothing found (2026-11-21)
VorpX profile; Flat2VR; Luke Ross; a HelixMod Hard Reset post; Geo-11 or 3Dmigoto for Hard Reset; Cheat Engine, FOV or free-camera tools; WidescreenFixesPack; Nexus or ModDB mods for Redux.

## Best first step [hypothesis]
Confirm the API and bitness from the Redux exe's imports. If it is DX11 x64: 3Dmigoto / Geo-11 for stereo, with the Shadow Warrior 2 fix as a template, then find the camera and FOV in memory for 6DOF.

## Check-in 2026-12-02
- Dimobox HR Redux: beta32-beta35 all on 2026-12-01 (upgrade terminal for XP, flashlight, small enemies knocked down and getting up, stair stepping reworked against the real floor polygon; beta33/34: HUD anchored to the original weapon points, HUD no longer tilts, subtitles on a fixed screen panel that stays level when the camera turns, terminal panels placed in the world). Still closed source, binaries only (PC, VR, Android zips), still needs an installed copy: read, do not run - https://github.com/Dimobox-official/DimoboxHRRedux/releases - checked 2026-12-02 - new - [reported]. Its HUD choices (weapon-anchored HUD, level subtitle panel) are one reference for the HUD/menus-on-a-layer row; nothing reusable as code - [hypothesis]
- CORRECTION to "Searched, nothing found (2026-11-21): VorpX profile": the VorpX supported-games list names "Hard Reset" (the original, not Redux), and also the engine siblings "Shadow Warrior [2013]" and "Shadow Warrior 2"; it is a plain name list with no profile details - https://www.vorpx.com/supported-games/ - checked 2026-12-02 - new - [reported]
- OpenXR Simulator: no commit, release or issue since 2026-11-29 in either repo (webhead2oo9 v1.5.1, elliotttate v1.7.1, last push 2026-11-08), so the GetTickCount64 sweep clock is unchanged - https://github.com/elliotttate/OpenXR-Simulator - checked 2026-12-02 - [reported]
- MrIkso/HardResetReduxUnpacker unchanged (1.0, 2025-11-06); PCGamingWiki Hard Reset Redux and Road Hog Engine pages unchanged (last edits 2025-12-14 and 2021) - checked 2026-12-02 - [reported]
- Searched again, nothing found: a Hard Reset / Redux / Shadow Warrior VR mod (web search); GitHub repos updated since 2026-11-28 for "Hard Reset VR", "Shadow Warrior VR", "Road Hog engine", "d3d11 openxr quad layer hud" - checked 2026-12-02 - [reported]. No page tried to give instructions.
