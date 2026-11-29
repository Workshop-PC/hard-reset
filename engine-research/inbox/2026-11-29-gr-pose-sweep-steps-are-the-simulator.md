# The ~8.5 Hz head pose in the simulator's pose sweep: the simulator's clock, not hrvr

From: /gr check-in pass, 2026-11-29 (in /lanes:fullscan). Research only: source read online with the GitHub
API, nothing built, nothing launched. Answers the board item "jitter report b013: the read head pose changed
only ~8.5 times a second during the simulator's pose sweep".

## Answer, short

The pose sweep in the OpenXR Simulator computes its time as a 32-bit float of the Windows uptime in
milliseconds. Once the PC has been up for more than about 12.1 days, that float can only change in steps of
about 1/8 s, so the swept head pose changes about 8 times a second however often it is read. The PC had been
up about 12.3 days when b013 ran. So the stepped pose is made by the simulator, and our mod (and Mad Max's)
read it correctly. Confidence: code `[reported]` (read in the source), the arithmetic checked numerically, the
link to our run `[hypothesis, strongly supported]` (one uptime reading, below).

## What the source says `[reported 2026-11-29]`

webhead2oo9/OpenXR-Simulator (the "community fork", release v1.5.1 = commit a87ef3a, 2026-08-25; master
c1fcb17, 2026-09-22), `src/runtime.cpp`, function `GetEffectiveHeadAngles`:

```cpp
const float t = (float)GetTickCount64() * 0.001f - g_poseSweepStartT;
yaw   = g_poseSweepYawAmp   * sinf(w * t);
```

and the start time is set the same way, `g_poseSweepStartT = (float)GetTickCount64() * 0.001f;` (same lines in
the v1.5.1 tag and on master). Taking the start time away afterwards does not get the precision back: both
values were already rounded.

- `xrLocateViews` ignores `displayTime` except to reject a value <= 0 (`XR_ERROR_TIME_INVALID`). It calls
  `GetEffectiveHeadAngles` at the moment of the call. So the time we pass, stale or fresh, cannot change
  what this simulator returns.
- `xrWaitFrame` gives `predictedDisplayTime = now (QueryPerformanceCounter) + one period`, an accurate clock.
  Only the sweep uses the coarse float clock.
- The original, elliotttate/OpenXR-Simulator, has the identical line on master (4b2a1ce, 2026-11-08) and in
  v1.7.1. Its commit e7b6b83 "head sweeps continuous" (2026-10-28) only makes the sweep start from the
  current head angles. It does not touch the clock. It also records each `xrLocateViews` displayTime in a
  frame timeline (`g_frameTimeline.Locate`) for diagnostics, but does not use it for the pose.
- None of the three repos has an issue about stepped or low-rate sweep poses (elliotttate has 6 issues, the two
  forks have none).

## The arithmetic `[verified-numerically 2026-11-29]`

A float32 has a 24-bit mantissa. Once the uptime U is between 2^20 s (12.14 days) and 2^21 s (24.3 days), a
float time in seconds is a whole number of 1/8 s. Simulated at 60 reads a second over 60 s:

| Uptime | Pose changes a second | Reads that repeat the last pose |
| --- | --- | --- |
| under ~3 days | ~62.5 (every read; limited by the ~15.6 ms tick) | 0 % |
| 3-6 days | 31 | 50 % |
| 6.1-12.1 days | 15.6 | 75 % |
| 12.2-24 days | 7.8-8.0 | 87 % |
| 25-48 days | 3.9 | 94 % |

Uptime on this PC `[measured 2026-11-29]`: booted 2026-11-11 21:12 (GetTickCount64 and LastBootUpTime agree).
Hard Reset's run (session log 2026-11-24_0418) was ~12.3 days in, so expect 8.0 changes/s; the report said
~8.5. Mad Max's run (report 12-25-00 on 2026-11-24) was ~12.6 days in, so expect 87 % repeats; the report
said 86 %. The 2026-10-17 Hard Reset EE sweep run, which renewed the pose every frame, is consistent with a
shorter uptime then `[hypothesis]`. Assumes both runs were on this PC `[hypothesis]`.

## What this means for hrvr

- No change to hrvr is called for by this finding. It does not prove hrvr has no pose bug. It shows only that this
  test could not have found one.
- Still worth keeping in our own code: pass `xrLocateViews` the `predictedDisplayTime` of the frame it renders.
  The spec ("Prediction Time Limits", 2.16) promises accurate history only back to the newest pose minus
  50 ms, and a real runtime predicts for the time it is given. A fixed or old time will give a stale pose on a
  headset even though the simulator hides it `[reported, spec]`.
- To settle it for good, cheapest first (each needs the game, so /lm or /ms):
  1. Run the sweep jitter test again within ~3 days of a reboot. Expect the read pose to change on
     every read at 60 Hz `[hypothesis]`.
  2. Or log the simulator's sweep angle at each xrLocateViews (our own copy of `sinf(w*t)` with a QPC clock)
     next to the pose read, to show they step together.
- Before trusting any jitter verdict from this simulator's sweep, record the uptime in the jitter log.
  GetTickCount64 also ticks only every ~15.6 ms, so even at low uptime the sweep tops out at ~64 changes/s.
  At 90 or 120 reads a second some reads will repeat whatever the uptime `[hypothesis]`.
- A one-line upstream fix would be a double from QueryPerformanceCounter. A report or PR to the simulator
  is for VR Workshop to decide; nothing was filed.
