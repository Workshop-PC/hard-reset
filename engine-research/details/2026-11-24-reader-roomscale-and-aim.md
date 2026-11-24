# Reader drop: room-scale movement, head yaw vs body yaw, and the weapon transform (Hard Reset Redux x64, 2026-11-24)

**Build.** GOG `hr.x64.exe`, TimeDateStamp 0x579719BE. All addresses are RVAs.

**Method.** Static only. Everything comes from the PDB and the disassembly in staging; the game was not launched.

**Tags.**
- MEASURED: read from the code.
- INFERRED: reasoned from the code, not run.
- UNKNOWN: not determined.

**Offsets header.** All offsets below are also in `~/github-backups/staging/hard-reset/hrvr_stereo_draft/hr_player_offsets.h`. It is constexpr only and compile-checked.

## 0. What one frame does, in order (MEASURED)

`CSystem::Frame` (0x89B90) runs these steps on the main thread:

1. **`CClient::Frame` (0x9E890).**
   - At 0x9EB18 it calls `behavior->PlayerControl(client)`, which is vtable slot 22 (+0xB0).
   - For the player this is `CPlayerMoveBehavior::PlayerControl` (0x3D9060), and it turns mouse/stick input into yaw, pitch and a move direction.
2. **`CWorld::Tick` (0x1C5600).**
   - At 0x1C570D, `CMoveAgent::PrePhysicsTick` runs for every agent. The player's `CPlayerMoveBehavior::PrePhysicsTick` (0x3D8070) turns the move direction into a world velocity. At 0x3D8579 it calls `physChar->PrePhysicsTick(&velocity, &jumpVel, jumpButton)`: vtable slot 14 (+0x70) of `CPlayerPhysicsCharacter` (0x3F0B70).
   - At 0x1C5A35 the Havok step runs (`CPhysicsWorld::Tick`); 0x1C5ABD is PostPhysicsTick.
   - At 0x1C5E1C, `m_camera->TransformUpdateCamera` runs. That is our existing stereo hook.
3. **`CSystem::RenderScene`.** Gather, then render.

So input, the velocity request, the physics move and the camera all happen in the same frame, in that order. A velocity added at step 2 has already moved the body by the time our camera hook runs.

## 1. Room-scale movement

### Units (MEASURED: 1 game unit = 1 metre)

- `CPhysicsWorld` constructor (0x197550) sets gravity to `0x411CF5C3` = 9.81.
- The other values fit metres: `CMoveAgent::DEFAULT_HEIGHT` = 2.0, `g_player_speed` = 6.6, `r_nearZ` = 0.1.
- So `world_scale` = 1.0.

### Finding the player (MEASURED)

- The agent: `CClient::GetCharacter(GClient)` (0x9FA10), with GClient at 0xD29550, returns the player's `CMoveAgent*`.
  - Equivalent: `CWorld::GetAgent(*GWorld, GClient.m_characterId)` (0x1C6DB0), where m_characterId is at GClient +0x2840.
- `CMoveAgent` fields:

| Offset | Field |
|---|---|
| +0x10 | entity (the player's CEntitySkinnedMesh) |
| +0x18 | behaviour (CPlayerMoveBehavior) |
| +0x20 | m_position (world Vec3, Z up) |
| +0x30 | orientation quaternion, W first = (cos ψ/2, 0, 0, sin ψ/2) |
| +0x44 | radius |
| +0x48 | height |

- `CPlayerMoveBehavior` fields:

| Offset | Field |
|---|---|
| +0x08 | owner agent |
| +0x40 | control state (3 = player-controlled) |
| +0x68 | CPlayerPhysicsCharacter* |
| +0xC0 | yaw ψ (radians, kept in ±π) |
| +0xC4 | aim pitch |
| +0xC8 | movestate (local; x = right, y = forward) |

- `CMoveAgent::UpdatePosition` (0x239A20) copies the agent's position and orientation into the player entity, through `CEntitySkinnedMesh::SetLocalTransformContinuous`. INFERRED: `m_position` is at the feet.

### How the stick moves the player (MEASURED)

**In PlayerControl:**
- Yaw: `ψ -= inputMult(+0xF8) · client.m_angleDelta.y(+0x1B0A4) · rotSpeedMult(+0xFC)`, then ψ is wrapped to ±π.
- Pitch: `pitch -= client.m_angleDelta.x(+0x1B0A0)`, then clamped to ±g_player_maxpitch (80°) × viewLimitMult(+0x104).
- The agent quaternion is then rewritten from ψ.
- The local move comes from client.m_move: x from +0x1B0AC; y from +0x1B0B4, negated. It is smoothed into +0x118 with g_player_acceleration and scaled by g_player_backward_ratio when moving backwards.

**In the behaviour's PrePhysicsTick (state 3):**
- `velWorld = q · (local.x, local.y, 0) · movementSpeed(+0xD8) · g_player_speed`.
- This is handed to the physics character's slot 14.
- On the ground, slot 14 uses the velocity as given. It adds external force velocity (+0x3C) and stores the result as `m_vLastVelocityInput`. `hkpCharacterRigidBody::setLinearVelocity` then solves the move with collision and stepping.
- In the air the velocity is limited by `g_player_aircontrol` and by `m_fMaxSpeedWhenJump` (+0x150 = 6.6).

**World directions (INFERRED from which axis g_player_backward_ratio applies to):**
- Yaw 0 faces +Y; turning left increases ψ.
- forward = (−sin ψ, cos ψ, 0)
- right = (cos ψ, sin ψ, 0)

### Where to inject (MEASURED target, INFERRED behaviour)

**Hook `CPlayerPhysicsCharacter` vtable slot 14:**
- Vtable at 0x880D98, slot at +0x70.
- Check first that the slot holds base+0x3F0B70.
- Signature: `void(CPlayerPhysicsCharacter* this, Vec3* desiredVelWorld, Vec3* jumpVel, bool jump)`.
- Only the player uses this vtable; NPCs use `CNPCPhysicsCharacter` (0x881708). So no `this` test is needed.
- In the hook:
  - Skip when `GWorld->m_physicsDelta` (CWorld+0x9C) is 0, which means no physics step this frame.
  - Otherwise add `request_xy · m_invPhysicsDelta` (CWorld+0xA0) to `desiredVelWorld->x/y`, then call the original.
- Havok then moves the capsule with full collision, steps and slopes, exactly as with the stick. The engine uses the same `(target − pos) · invPhysicsDelta` pattern for its own scripted moves (0x3D889B, 0x3F0C38).
- Cap the added speed at about 5 m/s, so a recentre or tracking loss is not flung into a wall.

**Do not use `CPhysicsCharacter::SetWorldPositionContinuous`** (0x3EEC80) or `SetWorldPosition`. The first switches the body to keyframed movement, which is used for animation control. INFERRED: keyframed movement pushes through walls rather than stopping at them.

### Per-frame design (INFERRED)

1. **PlayerControl pre-hook** (vtable 0x87F0D8, slot 22 = +0xB0 → 0x3D9060).
   - Sample `hrvr_latest_views` once, and reuse this sample in the camera hook.
   - Head position h is the midpoint of the eyes, in the recentred tracking frame.
   - Δh = h − h_prev, horizontal only (tracking x and z).
   - `request = e + Rz(ψ_base) · (Δh.x, −Δh.z, 0) · world_scale`. Tracking right maps to +X and tracking forward (−z) maps to +Y at yaw 0; e is last frame's residual, below.
   - Also record `B_before = agent.m_position`.
2. **Physics slot-14 hook.**
   - Remember `S = desiredVel_in · m_physicsDelta`; this is the stick part.
   - Add `request · invPhysicsDelta`.
3. **Camera hook, after the original.**
   - `achieved = B_after − B_before`.
   - The shortfall of the room-scale part is `short = request + S − achieved`, projected onto the request direction and floored at 0.
   - `e = clamp(short, capsule radius (agent+0x44))`.
   - The camera position is the game camera position (it already follows the body) plus e horizontally, plus the vertical head offset `(h.y − h_ref.y) · world_scale`.
   - With nothing in the way, e stays near 0. Against a wall, e grows only to the capsule radius, so the head cannot go through the wall; the extra physical motion is dropped and the play space slides.
   - A simpler first version uses e = 0 always, so the camera is always at the body.

**Eye height.** Animation sets it: the camera rides an animated attachment that the scripts set up, so the eye height is not in the exe (UNKNOWN statically). Measure it at runtime as `camera world z − agent.m_position z`. Then calibrate standing height at recentre and pass physical crouching through as vertical camera offset only.

## 2. Head yaw vs body yaw (and why only the camera is not enough)

**Our hook changes only the render matrices.** The TransformUpdateCamera hook rewrites the camera's matrices and its cached worldToCamera (+0x70). It does **not** touch the camera's transform node in GTransformManager, nor the body yaw.

**What sees the head direction (MEASURED):**
- rendering;
- culling, `GetRay` and `ProjectToScreen` (they read the Mono slot);
- the FOV-correction reprojection.

**What sees the old game camera:**
- **Weapon fire is scripted (Squirrel).** The exe has no native projectile or weapon class. The bound ray is `SquirrelBind::CPhysicsManager::Trace` (0x4E7160).
- The scripts take their aim from either the camera entity's transform or a weapon attachment. Both come from the body yaw and pitch through the player skeleton and the look-at blend (`GetLookDirections` 0x3D9CC0 hands +0x108 extraYaw and +0xC4 pitch to `CPlayerBlendTreeController::Update`).
- **So with head yaw only in the camera, you would look one way and shoot along the body/stick direction** (INFERRED).
- Which one the scripts use is UNKNOWN. Runtime test: hook 0x4E7160 and log the ray origin and direction next to the camera node and the attachment positions.

**Recommended: the body follows the head, and the view rotation comes only from the headset (INFERRED).**

- **In the PlayerControl pre-hook, before the original runs:**
  - `ψ_base = (+0xC0 at entry) − ψ_head_sent_last`. This keeps any yaw that scripts, look-at or OnSetOrientation applied since last frame.
  - Write `+0xC0 = ψ_base + ψ_head`. Here ψ_head is the head yaw about tracking +y relative to the recentre reference, = `atan2(−f.x, −f.z)` with f the head forward. It is positive when turning left, matching the world sign.
  - Remember ψ_head_sent.
- **Smooth turn is automatic.** The original then subtracts the stick/mouse yaw as usual, so stick turning moves ψ_base.
- **Snap turn.** Read and zero `client.m_angleDelta.y` (+0x1B0A4) in the pre-hook. When the accumulated stick yaw crosses a threshold, add ±30° to +0xC0.
- **Pitch.**
  - Write `+0xC4 = head pitch` and zero `m_angleDelta.x` (+0x1B0A0), so the mouse does not fight the head.
  - The clamp is ±80° × viewLimitMult.
  - The sign of +0xC4 is UNKNOWN. Log it while looking up.
- **In the camera hook, build the view rotation from scratch instead of `W2C_game · inv(head)`.** Otherwise yaw and pitch are counted twice.
  - `camToWorld rotation = R_head_rel · C · Rz(ψ_base)`, in row-vector form.
  - `ψ_base = (+0xC0 now) − ψ_head_sent`.
  - C maps tracking axes to world axes: x→+X, y→+Z, z→−Y.
  - The position is the game camera's position, from the translation of `inv(W2C_game)`, plus e and the vertical offset from section 1.
  - The game camera's own rotation is discarded. That also removes animation lag and bob from the view rotation, which is better for comfort.
  - Runtime check: with the head straight ahead, the built matrix should equal the game's, apart from pitch and bob.
- **Result.** Aim follows gaze in yaw and pitch. The stick and snap turn rotate the play space. Scripted look-at events (`CLookAt`, +0x130 non-zero) still turn the body, and the view follows them through ψ_base.

## 3. The first-person weapon transform (MEASURED)

**The viewmodel skeletons.**
- The camera keeps a list: `CEntityCamera::m_fovCorrectionSkeletons` (data pointer at cam+0x9D0, count at +0x9D8) of `CAnimAnimatedSkeleton*`.
- Scripts add to it through `SetUseFovCorrection` (0x38AD00, Squirrel-bound) and `CAnimAnimatedSkeleton::Attach`, which both call `RegisterFovCorrectionSkeleton` 0x1D3030.
- These are the first-person arms with the weapons attached. INFERRED: it is the player entity's skeleton, `CEntitySkinnedMesh +0xF8`.

**The weapon meshes are attachments.** Each `CAnimAttachment` (array at skel+0x20, count at +0x28, stride 0x70) has:

| Offset | Field |
|---|---|
| +0x00 | name String; the text is at `*(char**)(*(void**)(att+8) + 0x10)` |
| +0x10 | bone index |
| +0x20 | m_boneFromAttachment matrix |
| +0x60 | transform id |
| +0x64 | may-use-FOV-correction flag |

Which attachment is the gun is UNKNOWN statically: log the names at runtime.

**How the gun gets its transform each frame.** Inside `TransformUpdateCamera`, after the matrices are built (0x1D1B98), `CAnimAnimatedSkeleton::UpdateAttachments` (0x38BA20) runs for each FOV-correction skeleton.
- For each attachment it computes bone model space (`hkaPose::calculateBoneModelSpace`) × boneFromAttachment, in the space of the attachment's parent transform.
- For corrected attachments it also applies the reprojection `screenToWorld_cam[Mono]` (cam+0x2E0) · `worldToScreen_weapon[Mono]` (cam+0x820).
- Then it writes GTransformManager `transforms[id]` (data at TM+0x08, stride 0xA0): `m_localPosition` at +0x80 and `m_localRotation` at +0x90 (quaternion, W first). This happens around 0x38C87D.
- Finally it calls `InvalidateRecursiveMT(id)` (0x1BEEB0) and `ForceUpdateWithAllDescendants(id)` (0x1BEE20).
- These values are local to the attachment's parent: `transformIds[id].m_parentId` (TM+0x18, stride 12) is the skeleton owner's transform, whose `m_worldToLocal` is at +0x40.

**To put the gun on a controller (INFERRED):**
- In our TransformUpdateCamera hook, after the original, take the gun attachment's id.
- Compute `local = (controller pose in world, converted with the same tracking→world mapping as the camera, times a grip offset) · parent.m_worldToLocal`.
- Write +0x80 and +0x90, then call 0x1BEEB0 and 0x1BEE20 on GTransformManager with that id. Muzzle effects parented under the gun follow, because they are its descendants.
- The arms stay where the animation puts them. Either hide them or move the whole arms entity later.

**Fix needed in the stereo draft (INFERRED).**
- The original TransformUpdateCamera runs UpdateAttachments with the engine's matrices, and our hook rewrites them afterwards, so this frame's correction is computed with the old ones.
- In VR the weapon and camera projections are the same, so the correction should be the identity.
- Fix: clear `m_useFovCorrection` (skeleton +0xA9) on every skeleton in cam+0x9D0, or call 0x38BA20 again after the rewrite.

**`m_weaponInFront`** (cam+0x9BD) chooses the separate Weapon render view, which has its own FOV and z-range. Our hook already gives that view the camera's projection, so the gun renders in correct stereo at its 3D position.
