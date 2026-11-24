# Reader drop: Redux x64 render path, camera, stereo (2026-11-24)

Source: a static read of `hr.x64.exe` and `hr.x64.pdb`. Nothing was run, attached or changed in the game folder.
Build: PE TimeDateStamp 0x579719BE, SHA-256 `311012fe...2dc958`. Image base 0x140000000. **All addresses below are RVAs.**
Tags: MEASURED = read from the symbols, types or disassembly. INFERRED = worked out from that. UNKNOWN = not established.

Tools and dumps are in `~/github-backups/staging/hard-reset/` (they are big, so they stay out of the repo):
- `pub.txt`, `procs.txt` (35k functions with sizes) and `datas.txt`.
- `types.txt`, plus `ty.py <Class> [-m]` to print a class layout and its methods, and `en.py <Enum>` for enums.
- `hrdis.py [-c] <func|rva>` (a symbolised disassembler) and `xr.py <name|rva[:span]>` (xrefs).
- `dispscan.py` (finds field-offset users).
- `cvars.txt` (591 cvars, with descriptions and defaults) and `commands.txt` (102 console commands).
- `hr_redux_x64_offsets.h`: every RVA and offset below as constants. It passes a clang syntax check.

## Headline
**The Redux renderer already has a complete two-pass stereo path, and it is dead code.** (MEASURED)
- It was built for NVIDIA 3D Vision, but `CRender::InitStereo` (0x13C3B0) is a lone `ret`, so the NVAPI handle stays null.
- Nearly every render function takes an `EStereoEye` (`ESE_Left=0`, `ESE_Right=1`).
- There are separate right-eye targets: `ERT_DepthRight=5`, `ERT_NormalsRight=9` and `ERT_LightingRight=11`.
- The camera builds Left, Right and Mono projection matrices every frame.
- `RenderCameraView` loops the whole scene for `eye = m_stereoPassStart .. m_stereoPassNum-1`.

Turning the path on is a cvar plus one 3-byte patch (see section 3). That gives true per-eye rendering with no reprojection.

## 1. Per-frame flow (MEASURED)
Main thread:
- `WinMain` 0x7E8BD0 loops `CInput::Frame` 0xABBB0, then `CSystem::Frame` 0x89690.
- `CSystem::Frame` 0x89690 runs, in order:
  - `CSystem::EventLoop`
  - `CClient::Frame` 0x9E890 (input)
  - `CWorld::Tick` 0x1C5600, which ticks the entities and the camera. `CEntityCamera::TransformUpdateCamera` 0x1D1670 is virtual: `CEntityCamera` vtable 0x8692C8, slot 26 (+0xD0).
  - `CSystem::RenderScene` 0x8B1B0, which gathers render lists. That includes `CEntityCamera::GatherRenderListPerChunk` 0x1D1CB0 (vtable slot 32), which copies the matrices and the stereo flag into the gather list.
  - `CGameMenuManager::Render`
  - `CEntityCamera::RenderFade`
  - `CRender::DrawScene(bool)` 0x13E2A0. It waits for the previous render job, `ToggleRenderFrame` 0x13E200 swaps the two `CRenderList`s, and then it pushes `CRender::m_renderJob`.

Render job (job-system thread, one frame behind gather):
- `CRenderJob::Process` 0x13AB10 calls `CRender::DrawFrame()` 0x13E4C0, which runs, in order:
  - `CGFXDriverW32::BeginFrame` 0x348AD0
  - `CRender::SetupFrameState` 0x143F90. This copies the viewport sizes, runs `CFrameState::UpdateRenderView` 0x139D20, sets `m_stereoPassStart=0` and `m_stereoPassNum = 1 + renderList.m_stereoEnabled`, then tail-jumps to `UpdateStereo`.
  - `PrepareFragments` 0x143B90
  - `CRender::RenderCameraView(unsigned flags)` 0x147A70 (called at 0x13E631; flags are 0xFFFF, or 0xFFFE when `r_draw_weapon=0`)
  - `CGFXDriverW32::EndFrame` 0x348B50. This calls `IDXGISwapChain::Present(r_vsync, 0)` at 0x348B73 (`call [rax+0x40]`).
  - `ProcessPostDrawCmdBuf`
  - `++m_frameId` (CRender+0x1282760)

Inside `RenderCameraView`:
- For each eye:
  - `SetTargets(Normals*, Depth[4+eye])`
  - Clear
  - `NvAPI_Stereo_SetActiveEye`, only when there is more than one pass
- `GBufferNormalPass(flags, eye)` 0x3393F0, for each eye.
- `DLighting()` 0x339B70, which loops the eyes itself.
- Then for each eye, in order:
  1. `SetGlobalCB(eye, Camera)` 0x1455A0
  2. `PPSSAO(eye)` 0x3448C0
  3. `SetTargets(ERT_MainTarget, Depth[eye])`
  4. `GBufferCompose(flags, eye)` 0x339790
  5. `ResolveDepthToTexture`
  6. Occlusion queries (`DrawSortList(ESG_OcclusionQueries)`)
  7. `DrawTranslucents(flags, eye)` 0x1468E0
  8. `DrawSunShafts(eye)`
  9. `SetTargets(ERT_Final)`
  10. `PostProcess(flags, eye)` 0x341B30. This covers glow, blur, tonemap/adaptation, DOF, FXAA, CA, radial blur, outlines, lens flares and screen blur.
  11. Debug overlay
  12. **`StretchBlit(ERT_Final -> ERT_BackBuffer)` at 0x148043**
  13. `SetTargets(BackBuffer)` and the HUD viewport
  14. `DrawHUD(eye)` 0x147090, called at 0x148171
  15. Console (`ESG_HUDConsole`)
  16. `RenderBackbufferCopy` 0x149120, called at 0x1481FA

## 2. Camera and matrices (MEASURED unless tagged)
- **`CEntityCamera`** (sizeof 0x9F0):
  - `m_fov[2]` +0x50: radians, **vertical** FOV, for the camera and the weapon.
  - `m_fov_multNormalized[2]` +0x58, `m_aspect` +0x60.
  - `m_nearZ` +0x64 and `m_farZ` +0x68, copied each update from `r_nearZ` (0.1) and `r_farZ` (3000).
  - `m_worldToCamera` +0x70 (Matrix) and `m_cachedWorldPosition` +0xB0.
  - `m_cameraMatrices[2]` +0xE0, stride 0x3C0, for the camera and the weapon. Each has `Matrix[3]` arrays indexed by `EStereoMatrix` (0 Left, 1 Right, 2 Mono): screenToCamera +0, screenToCamera_fovMult +0xC0, screenToWorld +0x180, cameraToScreen +0x240, worldToScreen +0x300.
  - `m_stereoEnabled` +0x9BF, `m_separation` +0x9C0, `m_convergence` +0x9C4.
- **Where the matrices are built:** `CEntityCamera::TransformUpdateCamera` 0x1D1670 builds all of them every frame. It takes worldToCamera from `GTransformManager`, and the aspect from the HUD viewport height/width. In the menu, FOV comes from `r_menu_fov`.
- **Projection** is D3DXMatrixPerspectiveFovRH-style:
  - A00 = cot(fov/2)·H/W, A11 = cot(fov/2)
  - A22 = f/(n−f), A23 = −1, A32 = n·f/(n−f), A33 = 0
  - So: **row-major storage, row vectors (v·M), right-handed (camera looks down −Z), standard D3D 0..1 depth (not reversed).**
  - `MatMulFull(out, A, B)` 0x1D0AB0 computes out = B·A, and worldToScreen = worldToCamera·cameraToScreen.
- **Stereo matrices** differ only by A20 = −s and A30 = −s·conv, where s = ±separation (left −, right +). That is the NVIDIA formula x' = x + s(w − conv). There is no per-eye view matrix: worldToCamera is shared.
- **The world is Z-up** (MEASURED from the player yaw quaternion (W,X,Y,Z) = (cos y/2, 0, 0, sin y/2)).
- **Render-thread copies:**
  - `CRenderList` (2 of them at CRender+0x127F250, stride 0xA80): `m_cameraOptions[2]` +0x2C0 (stride 0x190, each with cameraToScreen[3] and worldToScreen[3]), `m_worldToCamera` +0x5E0, near/far at +0x6F4 and +0x6F8, `m_stereoEnabled` +0x7A8, separation +0x7AC, convergence +0x7B0.
  - `CFrameState` (CRender+0x1280AE0) holds `SRenderView m_renderView[6]` (Camera, CameraDecal, CameraOrtho, Weapon, WeaponDecal, Mirror), stride 0x380. Each has worldToScreen[3] +0, cameraToScreen[3] +0xC0, screenToCamera[3] +0x180, screenToWorld[3] +0x240, worldToCamera +0x300 and cameraToWorld +0x340.
- **Shader constants:** `SGlobalCB` sits at CRender+0x1282500: worldToScreen +0, cameraToScreen +0x40, worldToCamera (3x4) +0x80, `m_hudStereoParams` +0xB0 (x = −1 or +1 per eye when stereo is on), cameraPosWS +0xE0. It is filled by `UpdateGlobalCBCamera(ERenderView, EStereoMatrix)` 0x145730, which reads `m_renderView[view].worldToScreen[esm]`.
- **Culling** (INFERRED): streaming and frustum culling use the Mono matrix. `TickCullingAndSteaming` builds its frustum from `m_renderView[0].worldToScreen[2]`. For VR, the Mono matrix should be set to a frustum that covers both eyes.

## 3. Rendering the scene twice: the native route
1. **Enable the pass loop** (MEASURED logic). `TransformUpdateCamera` sets `m_stereoEnabled = r_stereo_enable && |r_stereo_convergence| > tiny` (the convergence default is 0.35), and separation = `r_stereo_separation * r_stereo_eye_separation` (both default 0.0). That flag flows through the gather list into `m_stereoPassNum = 2`.
   - `UpdateStereo` returns early when `NvAPI_Stereo_IsActivated` fails. INFERRED: harmless with a null handle.
   - `NvAPI_Stereo_SetActiveEye` gets called with a null handle and will fail (INFERRED: harmless). It is at 0x147ACE and 0x147EB2 if you want it NOPed.
   - Alternative: force CRender+0x12820CC to 2 after `SetupFrameState`.
2. **The engine never feeds the right-eye matrix to the shaders.** (MEASURED) `SetGlobalCB` always calls `UpdateGlobalCBCamera(view, 0)`. At 0x1455BF it executes `xor r8d,r8d` before the call, so every pass uses the *Left* matrices. 3D Vision Automatic did the per-eye shift in the driver.
   - **3-byte patch:** at RVA 0x1455BF, change `45 33 C0` to `44 8B C5` (`mov r8d, ebp`; ebp holds the eye there). Then each eye uses `worldToScreen[eye]`.
   - Or hook `SetGlobalCB` (eye in edx) and write our own per-eye matrices into `m_globalCB` after the original runs. UNKNOWN: whether some fragment paths set constants without going through SetGlobalCB. This needs checking in a capture.
3. **Where to inject the VR eye matrices.** Hook `CEntityCamera::TransformUpdateCamera` (vtable slot 26, at 0x8692C8+0xD0).
   - After the original runs, overwrite `m_cameraMatrices[k].{cameraToScreen, worldToScreen, screenToCamera, screenToWorld}[0/1]`. Use the head pose times the eye offset folded into an asymmetric projection (P' = EyeOffset·Proj) for the camera (k=0) and the weapon (k=1).
   - Set Mono [2] to a covering frustum and set `m_stereoEnabled`=1.
   - INFERRED: keeping one shared worldToCamera with the eye offset folded into cameraToScreen keeps lighting and SSAO consistent. That is how the engine's own stereo works.
4. **Grabbing each eye before the HUD:**
   - Either hook the call at 0x148043 (`StretchBlit(Final→BackBuffer)`) and copy `m_renderTargets[ERT_Final]` (CRender+0x127EA30; `CRenderTargetW32`: m_texture +0x10, RTV +0x20, SRV +0x38) once per eye.
   - Or hook `DrawHUD(eye)` 0x147090 and copy the backbuffer at entry. The backbuffer is `GGFXDriver+0x5C0`.
   - With the HUD included: hook `RenderBackbufferCopy` 0x149120, which is the last call of each eye iteration.
   - The second eye overwrites the backbuffer, so the desktop mirror shows the right eye (INFERRED).
5. **Global state per eye**, and what may break (INFERRED unless tagged):
   - Render targets come from the scene viewport, which is the window size × `r_resolution_scale`/100 (MEASURED). No branch on stereo support was seen in `InitRenderTargets`, which creates about 27 targets.
   - SSAO temporal history is a single `m_ssaoPrevWorldToScreen` (CRender+0x1282790, MEASURED). It is off by default (`r_ssao_temporal_enabled 0`). Keep it off.
   - Occlusion queries are issued once per eye into the same manager. Flare and lens-flare occlusion (`DrawLensFlares()` takes no eye argument) may flicker or be wrong in one eye.
   - Eye adaptation in `PPToneMapping` may step twice per frame.
   - Screen-space water and refraction (`UpdateRefractionTexture` takes an eye argument) should be fine. The mirror view (`r_draw_mirror` 0) is not used.
   - `m_frameId` is incremented once per frame (MEASURED), so per-frame counters are not doubled.
   - Expect a GPU cost of nearly 2× for the scene. Culling and gather happen once.

## 4. Swapchain and window (MEASURED)
- **Device:** `CGFXDriverW32::Init` 0x3476B0 calls `D3D11CreateDevice` (not the AndSwapChain variant).
- **Swapchain:** `CGFXDriverW32::SetMode` 0x347A50 builds the `DXGI_SWAP_CHAIN_DESC`:
  - format R8G8B8A8_UNORM (0x1C), usage 0x30, 2 buffers (3 with `r_tripple_buffering`), DISCARD, windowed = !fullscreen.
  - If a swapchain already exists for the same window, it calls `ResizeBuffers`. Otherwise it calls `IDXGIFactory1::CreateSwapChain` (vtbl +0x50) and `MakeWindowAssociation(hwnd, 3)`.
  - Then `GetBuffer`, and `CreateRenderTargetView` into `m_backBufferColorView` (+0x5C8).
- **Driver fields:** m_dev +0, m_ctx +8, m_factory +0x18, m_swapChain +0x20, desc +0x28.
- **Callers of SetMode:** `CRender::SetMode` 0x143220, `CRender::VideoModeRestart` 0x13B660 and `DrawScene`.
- **Present:** `EndFrame` 0x348B50.
- **Window size:** windowed size is `r_win_width` and `r_win_height` (defaults 1280x720) with `r_win_fixed_size 1`. `CRender::UpdateViewport` 0x13BEC0 reads them. The scene viewport is that size × `r_resolution_scale`/100; the HUD viewport is the window size.
  - On WM_SIZE, `MainWndProc` 0x7E8230 calls `AfterWindowSizeChanged` 0x7E89F0. That calls GetClientRect, writes `r_win_width` and `r_win_height`, then runs `vid_restart` when the size is fixed, or calls `UpdateViewport` when it is not.
  - So 1280x720 works with `r_fullscreen "0"`, `r_win_width "1280"`, `r_win_height "720"`.

## 5. Settings (MEASURED)
- **Profile folder:** `Documents\Hard Reset Redux\` (from SHGetSpecialFolderPathA(CSIDL_PERSONAL) plus "\Hard Reset Redux", gated by `s_use_my_documents 1`; the fallback is "local").
  - `profiles.cfg` sets `active_profile = <name>`. Per profile: `profiles\<name>\config.cfg`, `binds.cfg` and `profile.bin`. The format is `name "value"`.
  - A profile `vr` exists there now. `autoexec.cfg` and `-autoexec:` are also read.
- **Cvars:**
  - Window: `r_fullscreen`, `r_win_width`, `r_win_height`, `r_win_pos_x`, `r_win_pos_y`, `r_win_fixed_size`, `r_resolution_scale`, `r_vsync`.
  - Audio: music `s_sound_musicvolume` (0.7), sfx `s_sound_volume`, VO `s_sound_VOvolume`.
  - Intro: `s_skip_logo` (0), `d_skip_all_cutscenes`.
  - Motion blur / radial blur: `pp_radial_blur_enable`. Blur: `pp_blur_enable`, `pp_screen_blur_enable` (INFERRED: this is the damage blur).
  - DOF `pp_dof_enable`, film grain `pp_film_grain_enable`, chromatic aberration `pp_ca_enable` (and `pp_ca_force_val`).
  - Lens flares `r_draw_lens_flares` and `r_draw_flares`, sun shafts `pp_sun_shafts_enable`, glow `pp_glow_enable`, sharpen `pp_sharpen_enable`, all PP `pp_enable`.
  - Screen shake `s_camera_shake` (0.35).
  - FOV: `r_fov` (65, vertical), `r_weapon_fov` (50), `r_menu_fov`.
  - HUD: `s_hud_visible`, `r_draw_hud`, crosshair `s_hud_crosshair`.
  - Stereo: `r_stereo_enable`, `r_stereo_separation`, `r_stereo_eye_separation`, `r_stereo_convergence`.
- **Vignette:** UNKNOWN as a cvar. It is a `CVignetteParams` in the render list (+0x948), probably set by scripts or levels.
- **Low-health / damage effects:** UNKNOWN as a cvar. They are probably scripted through the `CBlinkParams`/`r_blink_*` cvars, screen blur and CA.
- **Console commands** (102, in `commands.txt`): `imbad` (god), `sqrun`, `quit`, `map`, `exec`, `bind`, `vid_restart`, `r_screenshot_3d`, `s_time_multiplier`, `toggle`, `start_level`, `quicksave`, and others.
- The console toggle key: UNKNOWN (not checked).

## 6. Player look input (MEASURED)
- **Accumulation:** `CClient::MouseMove` 0x9F1A0 builds `GClient(0xD29550)`'s `m_angleDelta` at +0x1B0A0 (Vec3, radians; x = pitch delta, y = yaw delta). It uses `m_mouseDelta` +0x282C × `s_mouse_sensitivity`, adds the gamepad `m_lookDelta` (`GGamepadInput`+0x14C, filled in `CGamepadInput::Update` 0xABF60), and adds `+look_*`/`+rotate_*` keys.
- **Application:** `CPlayerMoveBehavior::PlayerControl(CClient*)` 0x3D9060 applies the delta:
  - yaw `m_controlledOrientation` (+0xC0, wrapped to ±π) −= delta.y × input mult (+0xF8) × rotation speed mult (+0xFC)
  - pitch `m_aimPitch` (+0xC4) −= delta.x, clamped to ±`g_player_maxpitch` (80°)
  - then it writes the owner `CMoveAgent` orientation (+0x30) as a yaw quaternion about Z.
- **Hook points for controller or HMD aim:** write `m_angleDelta`, or post-patch +0xC0 and +0xC4 of the player's move behavior.

## What I would look at next
- Find whether any draw path sets view/projection constants outside `SetGlobalCB`: weapon views 3 and 4, decals, particles, `SetFragmentConstants` 0x14A660. Confirm it with one capture after the 3-byte patch.
- Read `CFrameState::UpdateRenderView` 0x139D20 in detail, to confirm the index mapping L, R, Mono and how the weapon and decal views are derived.
- Check `PPToneMapping` adaptation, the lens-flare occlusion buffer and `COcclusionQueryManager` for per-eye double updates.
- Check `DrawHUD` and how `m_hudStereoParams` shifts the HUD. It may be useful for placing the HUD in VR.
