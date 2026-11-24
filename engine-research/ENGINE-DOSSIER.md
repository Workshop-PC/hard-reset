# hard-reset: engine dossier

Every claim carries a tag saying how well it is known: [verified-live YYYY-MM-DD, n=K], [measured YYYY-MM-DD],
[verified-numerically YYYY-MM-DD, n=K], [compile-verified YYYY-MM-DD], [inferred-static], [reported],
[hypothesis], [disproved YYYY-MM-DD]. Untagged means [hypothesis].

The reader's full drops are kept word for word in `details/` (named by date); this page holds what each one
established, and what the live sessions checked.

## 1. What it is

- **Hard Reset Redux**, GOG copy, `hr.x64.exe` (64-bit; `hr.Win32.exe` also ships). Road Hog engine v2 (Flying Wild
  Hog), D3D11. **The full PDB ships** (`hr.x64.pdb`), so every function and class has its real name. [measured 2026-11-24]
- Started from its own folder, no launcher, no GOG Galaxy. [verified-live 2026-11-24, n=6]
- The older **Hard Reset Extended Edition** (Steam, `hardreset.exe` 1.51, 32-bit, D3D9) is a different binary; the
  2026-10 work and the 2026-11-22 drops are about that one. Nothing in §3 carries over to it. [measured 2026-11-22]

## 2. How it is built (Redux x64)

- **Units: 1 game unit = 1 metre.** Gravity 9.81 in CPhysicsWorld's constructor (0x197550); player height 2.0,
  `g_player_speed` 6.6, `r_nearZ` 0.1. [inferred-static, 2026-11-24 reader job 4]
- **Matrices:** row-major, row vectors, right-handed camera looking down −z, depth 0..1; world is Z-up. [measured 2026-11-24]
- **Frame order, all on the main thread** (reader job 4) [measured 2026-11-24]:
  CClient::Frame (0x9E890) → PlayerControl (CPlayerMoveBehavior 0x3D9060, vtable slot 22) → CWorld::Tick:
  PrePhysicsTick (0x3D8070, calls the physics character's slot 14 = CPlayerPhysicsCharacter::PrePhysicsTick
  0x3F0B70) → Havok step → PostPhysicsTick → TransformUpdateCamera (0x1C5E1C) → rendering.
- **A complete two-pass stereo path (3D Vision) exists and is dead:** InitStereo is a bare `ret` and the right-eye
  render targets (5, 9, 11) are never created. [verified 2026-11-24: InitStereo read in the binary; targets
  measured in InitRenderTargets 0x13C790]
- **Weapon fire is scripted** (Squirrel; ray via SquirrelBind::CPhysicsManager::Trace 0x4E7160) and aims from the
  body yaw/pitch, not from the render matrices. So a head turn applied only in the camera hook does not move the
  aim. [inferred-static 2026-11-24; which node the script reads is UNKNOWN until logged live]
- **First-person weapon:** a list of FOV-corrected skeletons on the camera (cam+0x9D0 data, +0x9D8 count); the
  weapons are attachments on the skeleton (array skeleton+0x20, count +0x28, stride 0x70: name String +0, bone
  +0x10, bone-from-attachment matrix +0x20, transform id +0x60, FOV-correction flag +0x64). UpdateAttachments
  (0x38BA20) runs inside TransformUpdateCamera and writes GTransformManager transforms[id] (+0x80 position, +0x90
  quaternion W-first, local to the parent). [measured-static 2026-11-24; which attachment is the gun: UNKNOWN]
- **The game pauses when its window loses focus**; it still renders (the VR picture keeps going). [verified-live 2026-11-24]

## 3. Where things are (hr.x64.exe GOG, RVAs)

| What | Where | Tag |
| --- | --- | --- |
| SetGlobalCB passes 0 as the matrix index | 0x1455BF `45 33 C0` (patched to `44 8B C5` = eye) | verified-live 2026-11-24 (b012) |
| CEntityCamera vtable / slot 26 TransformUpdateCamera | 0x8692C8 / 0x1D1670 | verified-live 2026-11-24 (b012) |
| DrawFrame's call to RenderCameraView | call at 0x13E631 → 0x147A70 | verified-live 2026-11-24 (b012) |
| InitRenderTargets | 0x13C790 | measured 2026-11-24 |
| GClient / CClient::GetCharacter | 0xD29550 / 0x9FA10 | inferred-static 2026-11-24 |
| CMoveAgent | +0x10 mesh, +0x18 CPlayerMoveBehavior, +0x20 position (Z up, feet), +0x30 quaternion (W first), +0x44 capsule radius | inferred-static 2026-11-24 |
| CPlayerMoveBehavior | +0x40 control state (3 = player), +0x68 physics character, +0xC0 yaw (rad), +0xC4 pitch, +0xC8 local move | inferred-static 2026-11-24 |
| Look input deltas | client +0x1B0A4 yaw, +0x1B0A0 pitch (× multipliers at +0xF8/+0xFC) | inferred-static 2026-11-24 |
| Player physics character vtable, slot 14 | 0x880D98 +0x70 (player only; NPCs 0x881708) | inferred-static 2026-11-24 |
| CWorld physics delta / inverse | +0x9C / +0xA0 | inferred-static 2026-11-24 |

All offsets, as compile-checked constants: staging `hrvr_stereo_draft/hr_redux_x64_offsets.h` and
`hr_player_offsets.h`.

## 4. Settings and switches

- Profile: `~\Documents\Hard Reset Redux\profiles\vr\config.cfg` (profile "VR"). The game rewrites it and drops
  values that equal the default. Backup of the original: `config.cfg.orig-2026-11-24`. [verified-live 2026-11-24]
- Effects off for VR (all held) [verified-live 2026-11-24]: `pp_dof_enable`, `pp_film_grain_enable`,
  `pp_ca_enable`, `pp_blur_enable`, `pp_radial_blur_enable`, `pp_screen_blur_enable`, `r_draw_lens_flares`,
  `s_camera_shake` = 0; `s_sound_musicvolume "0"`, `s_skip_logo "1"`.
- **Window:** Redux ignores `r_win_width/height` and opens nearly screen-sized; the mod forces the client area to
  `window_w`×`window_h` (hrvr.ini) through the game's own CreateWindowExA / SetWindowPos / ShowWindow imports, and
  makes the process DPI-aware. Measured 1280×720 client. [verified-live 2026-11-24]
- The mod: `dxgi.dll` proxy in the game folder plus `hrvr\` (hrvr.ini, hrvr.log, openxr_loader.dll). The ini's
  `runtime_json` points this one game at the OpenXR Simulator; `env=` switches off implicit layers for this
  process only. [verified-live 2026-11-24]
- Older EE (hardreset.exe 1.51) facts, from the 2026-11-22 drops: loose files are read before the archives;
  `sqrun <name>` runs `data/scriptsbin/gameplay/debug/<name>.nut`; console `imbad` = god mode; no unlock-all
  command (45 upgrades `kin/el/misc_r_t`, `AddXP`, `BuyUpgrade(id, true)`); archives are ZipCrypto zips.
  [measured-static 2026-11-22; the unlock script was never tried live]

## 5. How the VR frame works (hrvr, builds b009–b013)

- **Two devices, two threads.** The OpenXR session runs on a D3D11 device of ours, on a thread of ours that
  pumps messages. The game's render thread copies each eye into a keyed-mutex shared texture and never waits;
  the XR thread submits its last good copy with the exact view it was rendered with. [verified-live 2026-11-24, b009–b013]
- **True stereo ("sequential stereo"):** RenderCameraView runs once per eye per frame with
  m_stereoPassStart/Num = eye/eye+1; the camera hook writes a per-eye off-axis projection (eye offset in the
  projection, head pose in worldToCamera, a covering frustum for the mono slot used by culling and aim); right-eye
  targets 5/9/11 are aliased to 4/7/10 each frame; eye 1 runs with dt = 0. [verified-live 2026-11-24, b012:
  disparity far +215 px, middle +251 px, near −345 px; head yaw/pitch/roll followed]
- **Jitter recorder** (BeG0nE jitterlog.h): pose at xrLocateViews, camera at the end of the camera hook, present
  at xrEndFrame. First report (simulator pose sweep): 60 pictures/pose reads a second, but the read pose changed
  only ~8.5 times a second. [measured 2026-11-24, b013; cause INFERRED to be the simulator's sweep, untested]

- **Room-scale and head-aim draft (not run yet):** staging `hrvr_stereo_draft/hrvr_roomscale.cpp` +
  `hrvr_stereo_v2.cpp`, every hook behind an ini key that defaults off (`player_log`, `vm_fov_fix`,
  `body_follows_head`, `roomscale`, and their settings). PlayerControl pre-hook (vtable 0x87F0D8 slot 22) sets body
  yaw/pitch from the head; slot-14 hook adds the head's horizontal step as velocity (the call site passes a stack
  temporary, so it does not build up); camera rotation built from scratch. Live test order and the exact log lines:
  `details/2026-11-24-reader-roomscale-draft.md`. [compile-verified 2026-11-24; maths test passes]

## 6. Dead ends

- **OpenXR on the game's render thread** deadlocks: the simulator's preview window is created on the thread that
  calls xrWaitFrame/xrEndFrame and sends synchronous messages to the game's main thread, which is waiting for the
  render job. [disproved 2026-11-24, builds b003, b004, b005, b008 hung]
- **OpenXR on our thread with the GAME's device** crashes: the runtime composites with that device's immediate
  context in the middle of the game's frame (access violation in d3d11.dll). [disproved 2026-11-24, b007]
- **Hooking every swapchain's Present** hangs: the simulator's preview makes its own swapchain through the same
  hooked factory; only the first (the game's) may be treated as the game. [disproved 2026-11-24, b002]
- **Turning on the built-in 3D Vision loop** (m_stereoEnabled) does nothing useful: InitStereo is `ret` and the
  right-eye targets do not exist. [inferred-static 2026-11-24]
- **SetWorldPositionContinuous (0x3EEC80) for room-scale**: switches the body to keyframed movement (meant for
  animation); it would not stop at walls. Use the slot-14 velocity instead. [inferred-static 2026-11-24]
- **Pausing the game in the ghidrust debugger** leaves the process frozen after detach, unkillable while the
  debugger server lives (PIDs 12524 and 26412 on 2026-11-24). [verified-live 2026-11-24]
