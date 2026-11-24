# Reader drop: wiring the stereo draft into the two-device frame path (Hard Reset Redux x64, 2026-11-24)

**Build and scope.**
- Build: GOG `hr.x64.exe`, TimeDateStamp 0x579719BE. All addresses are RVAs.
- Method: read from the PDB and the disassembly in staging. The game was not launched and its folder was not touched.

**Tags.** MEASURED means read from the code. INFERRED means reasoned from the code but not run. UNKNOWN means not determined.

**Follows** `2026-11-24-reader-stereo-hook-draft`. This note settles that drop's two UNKNOWNs and corrects two of its INFERRED risks.

**Draft (updated).** `~/github-backups/staging/hard-reset/hrvr_stereo_draft/hrvr_stereo.cpp`.
- The previous version is kept beside it as `hrvr_stereo.v1.cpp`.
- Compile check against the current hrvr `src` (read-only): `-fsyntax-only -Wall -Wextra` and `-c -O2` both pass with no warnings.
- The off-game math test still passes (ALL OK).
- No global symbol in the draft clashes with any hrvr object. Each hrvr object was compiled separately in staging and compared with `llvm-nm`.

## 1. Which texture holds the finished eye picture (MEASURED)

Each eye iteration of `CRender::RenderCameraView` (0x147A70) ends like this:

1. At 0x147ED0, `SetTargets(ERT_Final)`, then `PostProcess` (0x341B30). The whole post chain renders into **ERT_Final** (target 2, CRender +0x127EA30): glow, tone map, DOF, FXAA, chromatic aberration, radial blur, outlines, lens flares and screen blur.
2. At 0x147F79, the overlay sort lists 0x25 and 0x26 are drawn into Final. This is gated by flags bit 2 (`r15d = flags & 2`) and `r_draw_overlay`.
3. At 0x148043, `StretchBlit(dst = ERT_BackBuffer, src = ERT_Final)`. The inner StretchBlit (0x344180) binds the first argument as the render target and the SRV (+0x38) of the third argument as the source.
4. At 0x148061, `SetTargets(ERT_BackBuffer)`. Next comes the fullscreen video overlay, if one is playing, and then `DrawHUD` (0x148171), both gated by bit 2. Then the console (bit 4, `r_draw_hud_console`).
5. At 0x1481FA, `RenderBackbufferCopy`. It does nothing during play. It acts only when `m_backbufferCopyMode` (render list +0x6F0) is 1 or 2, which `CSystem::Frame` sets only while the menu manager is in state 6 (loading). Mode 1 saves the backbuffer into ERT_BackBufferCopy; mode 2 clears the backbuffer and draws that saved copy back.

`ERT_BackBuffer.m_texture` is the swapchain buffer. `CRenderTargetW32::CreateBackBuffer` (0x3348E0) copies it from `GGFXDriver +0x5C0` (RTV from +0x5C8).

**Answer: when RenderCameraView returns, there are two candidates.**

| Texture | What it holds | Size | Format |
|---|---|---|---|
| backbuffer (`GGFXDriver +0x5C0`) | the eye picture with HUD and console | HUD viewport (`CRender +0x8/+0xC`) | swapchain format |
| ERT_Final (`CRender +0x127EA30 +0x10`) | the same picture after post-processing and overlay but **before the HUD** | scene viewport (`CRender +0x0/+0x4`) | engine format 13, the same code CreateBackBuffer gives the backbuffer |

Neither is overwritten later in that eye's iteration.

**The v1 draft captured the backbuffer, which is right for "eyes with HUD".** The new draft keeps that as the default and adds `stereo_capture_source = 1` to hand over ERT_Final instead. With that setting the flat window keeps its HUD while the eyes have none, which suits a separate HUD layer later. If the DXGI format of Final differs from the backbuffer's, the draft logs it once and falls back to the backbuffer.

INFERRED: the sizes are equal unless a scene render scale is in use. Either way, copy the overlapping box, as `hrvr_on_present` already does.

## 2. Per-frame state when RenderCameraView runs twice a frame

**Method.** Two new staging tools:
- `statewalk.py`: lists every store to globals and to large CRender displacements in the call tree, 4 levels deep.
- `reach.py`: lists call paths to named functions, 7–8 levels deep.

Everything reachable from 0x147A70 was checked with both.

| Item | What happens on the second call | Fix |
|---|---|---|
| **Occlusion queries** (COcclusionQueryManager 0x34AAF0/0x34AB30, reached through DrawTranslucents → DrawSortList) | MEASURED: each query slot is a state machine. Begin needs state 0 and End needs state 1, and only QueryUpdate (outside RCV) resets it. So eye 1 draws normally but **does not re-issue** the query, and results come from eye 0. `CGFXDriverW32::OcclusionQueryBegin/End`, called directly in RCV, are empty `ret` stubs. | None. This **corrects the v1 risk "issued twice"**. |
| **Tone-map adaptation** | MEASURED: there is none. PPToneMapping (0x342700) takes exposure and grading from render-list fields, and nothing in the PostProcess subtree stores CPU-side state. No adaptation or exposure cvar exists. | None. This **corrects the v1 risk**. |
| **Video playback** (`CVideoPlayerInstance::Draw` 0x1607A0, reached through `Renderer_DrawFullscreen` in RCV at 0x147D28 and 0x14811C, and through AnimatixVideo for in-world screens) | MEASURED: every call advances the clip clock (+0x13C) and the fade timer (+0x144) by dt, taken from render list `m_engineTimeDelta` (+0x70C). Two calls per frame would play videos and fades at **2x speed**. INFERRED: the audio-synced path is less affected. | **In the draft:** eye 1 runs with `m_engineTimeDelta = 0`, restored afterwards. INFERRED: with dt 0 the same frame index is requested again, which may cost a redundant decode request. |
| **SSAO temporal** (PPSSAOTemporal, `m_ssaoPrevTargetId` +0x1282784, `m_ssaoPrevWorldToScreen` +0x1282790) | MEASURED: it ping-pongs between SSAOCalc0 and SSAOCalc1 and keeps the previous view's matrix, so eye 1 would blend in eye 0's result. It is off by default (`r_ssao_temporal_enabled 0`), and its fade uses `m_gameOrEngineTimeDelta` (+0x704). | Keep it at 0. The draft also sets +0x704 to 0 on eye 1. |
| **Film grain** (PPToneMapping calls the CRT `rand()` twice per call, at 0x342C4F and 0x342C69, for the grain offset) | MEASURED: each eye gets different grain. INFERRED: the two eyes see uncorrelated noise, which is mildly uncomfortable. | Set `pp_film_grain_enable 0`. Matching the grain would mean reseeding the static CRT `rand`; not worth it. |
| **Animatix text and video groups** (`m_animatixTextLastGroupRendered`, frame state +0x15F8, reset in SetupFrameState) | MEASURED: DrawSortList skips the AnimatixText/AnimatixVideo re-render when the group equals the last one rendered. On eye 1 the first group can be skipped, but its target still holds exactly that group. | None. |
| **Sun shafts** (`m_sunShaftsEnabled` +0x15F5) | MEASURED: rebuilt from the render list on every DrawSunShafts call and cleared when the sun is off-screen. | None; it is correct per eye. |
| **`m_offscreenPassId`** (+0x128276C) | MEASURED: incremented per translucent compose. It is used only in a `sprintf_s` debug-marker name and reset in DrawFrame. | None. |
| **`m_refractionSrcRect`** | MEASURED: written per draw by UpdateRefractionTexture and DrawHUD. | None. |
| **Dynamic VB and texture rings** (`CVertexBufferW32::WriteData` uses a 4-buffer ring with `m_frameId`) | MEASURED: no WriteData is reachable from RCV. Vertex data is written before RenderCameraView. | None. |
| **GPU timer and query rings** | MEASURED: no timestamp or disjoint queries are reachable. The driver's query begin/end are stubs. | None. |
| **Lens flares** (DrawLensFlares inside PostProcess) | MEASURED: they draw from fragments prepared once (from the Mono slot), so both eyes get the same screen positions. | As before, `r_draw_lens_flares 0` and `r_draw_flares 0` (INFERRED). |
| **Loading freeze frame** (`m_backbufferCopyMode` 1) | MEASURED: eye 1's RenderBackbufferCopy overwrites eye 0's saved copy, so the frozen loading background is the right-eye picture in both eyes. | None needed. It happens only while loading. |
| **CSM shadows and lighting** | Rendered once per eye. | Costs time only. |

**Suggested ini/cvars for stereo:** `pp_film_grain_enable 0`, `r_ssao_temporal_enabled 0` (the default), `r_draw_lens_flares 0`, `r_draw_flares 0`.

## 3. Integration with the two-thread, two-device frame path

**Changes in the draft:**
- **Views source.** `hook_tuc` now uses `hrvr_latest_views()` from hrvr.h, and `stereo_latest_views` is gone. If it returns false or the views are invalid, the engine's mono matrices are left alone. rcv_wrapper then renders mono and captures nothing.
- **Picture hand-over.** The private eye textures are gone. After each eye's RenderCameraView, the render thread calls the new extern **`void stereo_capture_eye(int eye, ID3D11Texture2D* src)`**, which you implement in hrvr_frame.cpp. It runs on the game's render-job thread, the same thread as `hrvr_on_present`, with the game's immediate context.
- **Exact pose pairing.**
  - The render thread puts the views each eye was rendered with into `pending[eye]`.
  - Your `stereo_capture_eye` calls **`stereo_capture_commit(eye)`** after a successful copy and **before `ReleaseSync`**. That moves `pending` to `committed`, under an SRW lock.
  - The XR thread calls **`bool stereo_views_for_submit(XrEyeView out[2])`** while it holds that eye's keyed mutex, and submits `out[eye]` (pose + fov).
  - Because both the commit and the read happen while that eye's mutex is held, the picture and its views always match, even when a copy is skipped as busy.
  - Fallback: if commit is never called, the draft commits after `stereo_capture_eye` returns. That is right except on skipped copies.
  - `stereo_views_for_submit` returns false until both eyes have been committed once.
- **`bool stereo_took_frame()`**, called at Present on the render thread, returns true when this frame's eyes went through `stereo_capture_eye`. Then skip the mono "backbuffer to both eyes" copy in `hrvr_on_present`; otherwise eye 1's picture, plus the HUD, overwrites both eyes at Present. When it returns false (no pose yet, or stereo off), keep the mono copy.

**Suggested code for your files.** I have not edited them; these are sketches for hrvr_frame.cpp and hrvr_xr.cpp:

```cpp
// hrvr_frame.cpp (render thread)
void stereo_capture_eye(int e, ID3D11Texture2D* src) {
    if (!g_ready || !src) return;
    D3D11_TEXTURE2D_DESC sd, dd; src->GetDesc(&sd); g_eye[e].g->GetDesc(&dd);
    D3D11_BOX box = { 0, 0, 0, sd.Width < dd.Width ? sd.Width : dd.Width, sd.Height < dd.Height ? sd.Height : dd.Height, 1 };
    if (g_eye[e].gkm->AcquireSync(0, 0) != S_OK) { g_skipped++; return; }   // busy: keep the old picture + old views
    g_gctx->CopySubresourceRegion(g_eye[e].g, 0, 0, 0, 0, src, 0, &box);
    stereo_capture_commit(e);                                               // under the mutex
    g_eye[e].gkm->ReleaseSync(0);
    InterlockedExchange(&g_have_picture, 1);
}
// in hrvr_on_present, before the mono copy:   if (stereo_took_frame()) return;   (after g_frames++ / init)

// XR thread, in xr_one_frame, per eye:
//   if (g_eye[e].xkm->AcquireSync(0, 8) == S_OK) {
//       XrEyeView sv[2];
//       if (stereo_views_for_submit(sv)) xr_set_submit_view(e, sv[e]);  // new hrvr_xr.cpp call: overrides pv[e].pose/fov
//       xr_submit_eye(e, g_xctx, g_eye[e].x);
//       g_eye[e].xkm->ReleaseSync(0);
//   }
```

- `xr_set_submit_view` is a hypothetical new function. `xr_end_frame` currently writes `pv[e].pose = g_views[e].pose; pv[e].fov = g_views[e].fov;`, and it must use the override when one is set, converting `XrEyeView` back to `XrPosef`/`XrFovf`. If the override is skipped, the vertically symmetric and canted FOV changes make the picture sit wrong.
- The views from `hrvr_latest_views` are predicted for the XR frame that located them, while the game shows its picture somewhat later. INFERRED: submitting the exact rendered pose lets the runtime reproject the difference, which is the intended behaviour.

**New config keys:**
- `stereo_capture_source`: 0 = backbuffer (default), 1 = ERT_Final, pre-HUD.

**Existing keys:** `stereo`, `stereo_hud_in_eyes`, `world_scale`. All keys are read once, in `stereo_install`.

## 4. Still UNKNOWN until a run

- Whether the redundant decode request in CVideoPlayerInstance::Draw (dt 0 on eye 1) has any visible effect.
- Frame time with two full RenderCameraView passes.
- Whether ERT_Final's DXGI format equals the swapchain's. The draft logs it on the first capture when `stereo_capture_source = 1`.
