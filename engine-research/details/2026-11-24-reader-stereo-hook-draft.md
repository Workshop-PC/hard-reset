# Reader drop: the true-stereo hook draft for Hard Reset Redux x64 (2026-11-24)

**Build.** GOG `hr.x64.exe`, TimeDateStamp 0x579719BE, image base 0x140000000. Every address below is an RVA, read from the PDB and the disassembly. The game was not launched and nothing in the game folder was touched.

**Tags.** MEASURED means read from the code. INFERRED means reasoned from the code but not run. UNKNOWN means not determined.

**The draft.** `~/github-backups/staging/hard-reset/hrvr_stereo_draft/hrvr_stereo.cpp`. It includes `hrvr.h` and compiles with llvm-mingw using `-fsyntax-only -Wall -Wextra -I<hrvr src> -I<hrvr third_party>`, with no warnings. A math check of the projection, edges, depth, eye offset, canted eyes and inverses (`test/mathtest.cpp`, run off-game) passes. The draft has never been run in the game.

## 0. A correction to my earlier drop (2026-11-24-reader-redux-render-path)

That drop said the engine's own stereo works with the cvar and a 3-byte patch. **That is wrong (MEASURED).** The built-in interleaved loop (`m_stereoPassNum = 2`) cannot produce two correct eyes without the 3D Vision driver, for three reasons:

- **The right-eye targets are never created.** `InitRenderTargets` creates ERT 0, 1, 2, 3, 4, 6, 7, 10, 12–27 and 29. It never creates 5 (DepthRight), 9 (NormalsRight) or 11 (LightingRight). Those entries are reached only through computed indices (`eye+4`, `eye+0xA`, …). So eye 1 uses empty targets. `ClearTargets` null-checks them, so this does not crash; it just goes wrong.
- **The G-buffer is shared.** `GBufferNormalPass` always draws into Normals (7) and Depth (4). All eyes' normal passes run before lighting and the per-eye compose, so eye 1's G-buffer overwrites eye 0's.
- **InitStereo cannot help.** `InitStereo` is an empty `ret`, and the only `NvAPI_Stereo_SetActiveEye` calls (0x147ACE, 0x147EB2) are for the driver path.

**Recommended route instead: "sequential stereo".** Run the whole single-eye `RenderCameraView` twice per frame, once per eye, with the pass range limited to that eye, and leave `m_stereoEnabled` at 0. Section 3 has the details.

## 1. Every path that writes view or projection constants (MEASURED unless tagged)

`CFrameState::UpdateRenderView` (0x139D20) runs on the render thread, called from SetupFrameState. For each slot m = 0 Left, 1 Right, 2 Mono, it copies the slots one-to-one:

| SRenderView (stride 0x380) | worldToScreen[m] / cameraToScreen[m] come from |
|---|---|
| 0 Camera | `CRenderList.cameraOptions[0]` (+0x2C0): the camera's `m_cameraMatrices[0]` |
| 3 Weapon (+0xA80) | `cameraOptions[1]` (+0x450): the camera's `m_cameraMatrices[1]` |
| 1 CameraDecal / 4 WeaponDecal | cameraToScreen[m] of 0 / 3 with an r_decals_zbias (or _weapon) depth bias; worldToScreen = worldToCamera · that |
| 2 CameraOrtho (+0x700) | a built orthographic matrix, the same in all slots |
| 5 Mirror (+0x1180) | the render list's mirror matrices, the same in all slots |

- `worldToCamera` is one matrix for every view: `CRenderList +0x5E0`, taken from the camera's `+0x70`.
- At the end, for all 6 views, it recomputes `cameraToWorld = inv(worldToCamera)`, `screenToCamera[m] = inv(cameraToScreen[m])` and `screenToWorld[m] = inv(worldToScreen[m])`. **So the camera's own screenTo* matrices are never used for rendering.** The draft still writes them, because GetRay and other gameplay code use them.

**SetGlobalCB** (0x1455A0) is the only writer of the camera fields of the global constant buffer, through `UpdateGlobalCBCamera` (0x145730).

- Every caller passes the eye in edx: DrawOverlay, DrawTranslucents, DrawHUD, DrawHUDConsole, RenderCameraView, SetLightSharedState, GBufferNormalPass, GBufferCompose and PostProcess.
- SetGlobalCB itself zeroes the matrix index at **0x1455BF**: `45 33 C0` (xor r8d,r8d). The patch to `44 8B C5` (mov r8d,ebp) makes it equal the eye. That patch is still required.
- DrawSortList, AnimatixPrepare and AnimatixText only re-upload the buffer.

**UpdateGlobalCBPosDecoding** (0x145E90) reads only elements A00, A11, A20, A23, A30 and A33 of `screenToCamera[eye]`. This sets three hard limits:

- The vertical FOV must be symmetric, because A21 and A31 are dropped.
- The eye offset can only be along x.
- Canted eyes have to be folded into a wider parallel frustum.

The draft follows all three and reports the FOV it actually rendered.

**Other paths:**

- **SetFragmentConstants (0x14A660)** is not a view path. It copies only per-fragment data: one 64-byte object matrix, Vec4s and the refraction rectangle.
- **Eye-indexed CPU readers** pick the right slot automatically: DrawSunShafts, DrawParticleLights, PPSSAOCalculation, DrawOutlines, TranslucentCompose and UpdateRefractionTexture.
- **Readers of slot 0 only** (SSAO DownsampleDepth/Temporal/Upsample, and the temporal history). They use only A23/A33, which are the same for both eyes with the T(−e)·P scheme, so they are fine.
- **Readers of the Mono slot (2) only:**
  - Lens flares: PrepareLensFlares, DrawFlareOcclusionQuad, DrawFlareQuad and CreateFlareFragments. INFERRED: flares will sit wrong in stereo; suggest `r_draw_flares 0` and `r_draw_lens_flares 0`.
  - Culling: TickCullingAndSteaming.
- **Lights and shadows** use the shared worldToCamera/cameraToWorld, or light and CSM matrices. These are the same for both eyes, so they are fine.
- **Gameplay readers of the camera's Mono slot:**
  - GetRay (`cam+0x2E0`)
  - ProjectToScreen (`cam+0x460`)
  - UpdateMirror (`cam+0x3A0`)
  - RunUpdateOccludersJobs (both)

  So Mono must be a frustum centred on the head that covers both eyes, and aiming becomes head-gaze aiming.

## 2. Timing (MEASURED)

**Frame order:**

1. On the main thread, `CWorld::Tick` (0x1C5600) calls `m_camera->vtbl[26]` (TransformUpdateCamera 0x1D1670) at 0x1C5E1C. `CSystem::Frame` (0x89F50) and PausedTick also call it.
2. After that come the mirror, CSM, UpdateMirror, occluders, and visibility jobs (0x1C5F8E).
3. Then `CSystem::RenderScene` runs gather. `CEntityCamera::GatherRenderListPerChunk` (0x1D1CB0) copies these camera fields into `renderList[m_currentGatherId]`:
   - cameraToScreen[m] and worldToScreen[m] for k = 0, 1
   - fov
   - worldToCamera
   - mirror matrices
   - near/far, separation, convergence, and `m_stereoEnabled` (+0x9BF → +0x7A8)
4. `DrawScene` waits for the previous render job, then `ToggleRenderFrame` swaps the gather and render ids, then it pushes DrawFrame on `renderList[m_currentRenderId]`.

**Answer: overwriting the camera's matrices right after the original TransformUpdateCamera is enough.** The render-list copy does not need a patch.

- TransformUpdateCamera rebuilds from the transform manager each call, so the overwrite does not accumulate.
- Only one vtable in the exe holds 0x1D1670 (RVA 0x869398 = 0x8692C8 + 0xD0), so no camera subclass bypasses the hook.

**Optional late-latch (INFERRED):** at DrawFrame entry, before SetupFrameState, rewrite `rl[renderId] +0x2C0` (cameraOptions) and `+0x5E0` (worldToCamera). UpdateRenderView recomputes all the inverses, so the late-latch needs only those writes.

**Pose bookkeeping in the draft:**

- The main thread stores the views it used in `slot[gatherId & 1]`.
- The render thread reads `slot[renderId & 1]`.

So the views given to OpenXR match the frame that was rendered, even with one frame of pipelining.

## 3. The draft: what `stereo_install()` does

1. **Exe check.** It checks the module's TimeDateStamp (0x579719BE) and refuses on any other build.
2. **SetGlobalCB patch.** At 0x1455BF it verifies `45 33 C0`, then writes `44 8B C5` with VirtualProtect and FlushInstructionCache. If the bytes are different it logs and refuses. If the patch is already there, it logs that and carries on.
3. **Camera hook.** It verifies that vtable 0x8692C8 slot 26 equals base + 0x1D1670, then swaps in `hook_tuc`.
4. **Sequential stereo** (config `stereo`, default 1). At 0x13E631 in DrawFrame it verifies `E8 rel32` → RenderCameraView (0x147A70), then redirects it through a 14-byte jump stub (`FF 25 00000000` + abs64) allocated within ±2 GB of the exe, to `rcv_wrapper`.

**`hook_tuc`** (main thread):

1. It calls the original, and continues only when the camera is `GWorld->m_camera`.
2. It calls `stereo_latest_views()`. If the views are invalid (|quat|² < 0.25 or a bad FOV), it leaves the engine's mono matrices alone.
3. It takes the head as the midpoint of the eye positions, with orientation = the normalised sum of the eye quaternions (sign-aligned).
4. It applies an optional recentre (`stereo_recenter()`; on by default at the first pose): a yaw and position reference.
5. It sets `worldToCamera_head = worldToCamera_game · inv(HeadPose_rel)`.

   **Axis mapping:** OpenXR's view and LOCAL axes (+x right, +y up, −z forward) are the engine's camera-space axes (row vectors, right-handed, looks down −z, A23 = −1, depth 0..1). So LOCAL space is treated as the game camera's frame and no axis swap is needed. The engine's Z-up world matters only if the headset should one day drive the player's world yaw (about +Z).
6. **Per eye:**
   - It rotates the 4 corners and 4 edge midpoints of the eye's FOV into the head frame, giving l, r and t (with b = −t, vertically symmetric).
   - `ex` = the eye offset along head +x.
   - `cameraToScreen = T(−ex·scale, 0, 0) · P(l, r, b, t, n, f)`, where P has A00 = 2/(r−l), A11 = 2/(t−b), A20 = (r+l)/(r−l), A22 = f/(n−f), A23 = −1, A32 = nf/(n−f).
   - `worldToScreen = W2C_head · cameraToScreen`.
   - The screenTo* matrices are the inverses, and the fovMult variant equals screenToCamera.
7. **Mono:** a symmetric frustum (tx = max |l|, |r|; ty = max t), with its apex moved back by s = max|ex|/tx so that it contains both eyes' frustums.
8. It writes `m_cameraMatrices[0]` and `[1]`: the weapon gets the same per-eye projection. INFERRED: the gun is then in correct stereo but loses its own weapon FOV, so it may clip into walls.
9. It writes worldToCamera back to `cam+0x70`.
10. It records the views each eye was rendered with: head orientation, position = head + ex·headX, and the FOV angles of the parallel frustum.

**`rcv_wrapper`** (render thread):

1. It aliases targets 5←4, 9←7 and 11←10. It copies the 0x48-byte CRenderTargetW32 and AddRefs its 7 interface pointers. This is re-checked each frame, so it survives InitRenderTargets. `CRenderTargetW32::Destroy` (0x334980) Releases and NULLs every pointer, so the counts stay balanced.
2. For eye 0, then eye 1, it sets `m_stereoPassStart = eye` and `m_stereoPassNum = eye + 1`, calls the original RenderCameraView, and copies the backbuffer (`GGFXDriver +0x5C0`) into its own eye texture.
3. It restores start/num.
4. HUD: flags bits 2 and 4 (overlay+HUD, console) are cleared when `stereo_hud_in_eyes = 0`. The default is 1, because menus are HUD.
5. `m_stereoEnabled` stays 0. That means no NVAPI calls, no HUD ±1 shift, and `num − start == 1`, so SetActiveEye is never reached.

**Calls the rest of hrvr makes:**

- `stereo_install()` once, at attach.
- At Present:
  - `stereo_frame_ready()`
  - `stereo_eye_texture(eye)`: the same size and format as the backbuffer.
  - `stereo_rendered_views(out)`
- `stereo_recenter()` when the player asks to recentre.

**Required change in hrvr_xr.cpp.** `xr_end_frame` must submit `stereo_rendered_views()` (pose and FOV) in place of `g_views[e]`. Otherwise the vertical-symmetric and canted adjustments put the picture in the wrong place. The coordinator owns that file; I did not touch it.

**Config keys:** `stereo` (1), `stereo_hud_in_eyes` (1), and `world_scale` (1.0: game units per metre). Units are INFERRED to be metres: CMoveAgent DEFAULT_HEIGHT is 2.0 and r_nearZ is 0.1. The keys are read once at install, because `cfg_*` reads the ini file on every call.

**INFERRED risks:**

- Occlusion queries are issued twice per frame.
- Tone-map adaptation steps twice per frame. It may need halving.
- The CSM shadow map and other view-independent work are done twice. This only costs time.
- Anything inside RenderCameraView that keeps a frame history (temporal SSAO, which is off by default) sees the eyes alternate.

**UNKNOWN until a run:**

- Whether the backbuffer (`GGFXDriver +0x5C0`) holds the finished eye picture when RenderCameraView returns. PostProcess (0x341B30) runs the post chain (glow, tone map, DOF, FXAA, chromatic aberration, radial blur, then outlines, lens flares and screen blur), but which render target it writes last was not traced. If it is not the backbuffer, `capture_eye` must copy that target instead.
- Whether any per-frame counter inside RenderCameraView misbehaves when the function is called twice.

## 4. Cvars and render targets

- **With the recommended sequential design, no cvars are needed.** `m_stereoEnabled` is never set.
- **Only for the built-in loop, which is broken** (`kNativeLoop = true` in the draft, documented as such):
  - It needs `r_stereo_enable 1` and |`r_stereo_convergence`| > FLT_MIN. The default 0.35 already qualifies.
  - The engine's separation is `r_stereo_separation × r_stereo_eye_separation`, both 0 by default. The draft does not use it, because the eye offset is baked into the projections.
  - The options menu only registers the cvar; I saw no forced reset.
- **InitStereo** is an empty `ret`, so no patch is needed there.
- **InitRenderTargets** needs no patch if the targets are aliased (as in the draft). The alternative is to create real 5/9/11 targets, but the sequential design never needs separate right-eye storage, because each eye is fully composed before the next starts.
- **Suggested for stereo:** `r_draw_flares 0` and `r_draw_lens_flares 0`, because flares read the Mono slot (INFERRED).

**Byte checks done by the draft (MEASURED in the file):**

| RVA | Bytes | What |
|---|---|---|
| 0x1455BF | `45 33 C0` | patched to `44 8B C5` |
| 0x13E631 | `E8 3A 94 00 00` | call RenderCameraView |
| vtable 0x8692C8 slot 26 | → 0x1D1670 | TransformUpdateCamera |

**Other bytes for reference (MEASURED; not patched):**

| RVA | Bytes |
|---|---|
| 0x13C3C0 | `48 89 5C 24 18` (UpdateStereo) |
| 0x147ACE | `e8 6d 15 62 00` (SetActiveEye call) |
| 0x147EB2 | `e8 89 11 62 00` (SetActiveEye call) |
| 0x14569E | `74 2D` (HUD stereo-params branch) |
