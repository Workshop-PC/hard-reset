# 2026-11-24: true stereo works in the OpenXR Simulator (Redux, GOG)

**Success.** One hands-off /lm session took Hard Reset Redux from never launched to true stereo VR in the OpenXR
Simulator (no headset on this PC).

- **First steps:** starts from its own folder; music off; screen effects off in the "VR" profile; window held at
  1280×720 by the mod (Redux ignores its own window size settings); posted-key routes to play, to the pause menu,
  quicksave and quit (KNOWN.md).
- **The mod (`dxgi.dll` + `hrvr\`):** an OpenXR session on its own device and thread, fed through keyed-mutex
  shared textures. Four other layouts were tried first and hung or crashed (dossier §6).
- **True stereo (b012):** the game renders the scene twice a frame, once per eye, each with its own off-axis
  projection, by running its own RenderCameraView per eye and patching SetGlobalCB to index the eye. Measured:
  far objects shift +215 px between the eyes, near ones −345 px (a copied picture would shift the same everywhere);
  the view follows head yaw, pitch and roll.
- **Jitter recorder (b013):** wired in. Its first report (simulator sweep) says the head pose changed only ~8.5 times
  a second although it is read 60 times a second; INFERRED to be the simulator's sweep, to be checked.
- **Open:** HUD painted flat into each eye; the gun uses the eye projection (may clip); aim still follows the body,
  not the head (fire is scripted, dossier §2); a "busy eye" skip count that grows over time.
- **Next goal: room-scale and head-driven aim**, from the reader's job-4 plan (dossier §2–3).
