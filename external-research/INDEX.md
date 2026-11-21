# hard-reset: what others have published

One line per lead: what it is, where it is (a link), when it was checked, and its status
(`new` / `tried, worked` / `tried, did not work` / `not for us`). Only /gr edits this file.

Last swept: 2026-11-21 (FULL, first pass, by /gr in /lanes:fullscan). Assumed Hard Reset Redux (the Steam edition). PCGamingWiki and Nexus refused the reader (403). Every web line is `[reported]`: it is what a published page says, not something we measured.

## Engine and modding
- Steam page (Redux, 2016-06-03): "Updated visuals on the RoadHog engine", minimum DirectX 9.0c, no VR - https://store.steampowered.com/app/407810/ - checked 2026-11-21 - new - [reported]
- PCGamingWiki: microstutter above 120 FPS (workaround), HDMI refresh-rate fix, RenoDX for HDR - https://www.pcgamingwiki.com/wiki/Hard_Reset_Redux - checked 2026-11-21 - new - [reported]
- Road Hog Engine is shared by Hard Reset, Redux, Shadow Warrior (2013) and Shadow Warrior 2 - https://www.pcgamingwiki.com/wiki/Engine:Road_Hog_Engine - checked 2026-11-21 - new - [reported]
- Redux moved to "RoadHog v2" (SSAO instead of baked AO) - https://www.pcgamer.com/hard-reset-studio-addresses-redux-graphics-complaints - checked 2026-11-21 - new - [reported]
- Redux ships a 32-bit and an x64 exe; a reviewer says it "can't be modded" - https://www.gog.com/en/game/hard_reset_redux?page=2 - checked 2026-11-21 - new - [reported]
- A GOG DXVK thread advises dxgi/d3d11 files, which suggests a D3D11 renderer despite Steam's DX9.0c line - https://gog.com/forum/hard_reset_redux/hard_reset_redux_on_wine_via_dxvk - checked 2026-11-21 - new - [reported] (the thread says so); D3D11 itself [hypothesis]

## Stereo and VR
- The ORIGINAL Hard Reset got native NVIDIA 3D Vision in patch 1.2 (crosshair and HUD reworked for stereo) - https://store.steampowered.com/news/6830 - checked 2026-11-21 - new - [reported]
- Engine sibling Shadow Warrior 2 has a HelixMod 3Dmigoto DX11 stereo fix (4everAwake, 2021); the same shader approach may carry over - https://helixmod.blogspot.com/2021/03/shadow-warrior-2.html - checked 2026-11-21 - new - [reported], carry-over [hypothesis]

## Searched, nothing found (2026-11-21)
VorpX profile; Flat2VR; Luke Ross; a HelixMod Hard Reset post; Geo-11 or 3Dmigoto for Hard Reset; Cheat Engine, FOV or free-camera tools; WidescreenFixesPack; Nexus or ModDB mods for Redux.

## Best first step [hypothesis]
Confirm the API and bitness from the Redux exe's imports. If it is DX11 x64: 3Dmigoto / Geo-11 for stereo, with the Shadow Warrior 2 fix as a template, then find the camera and FOV in memory for 6DOF.
