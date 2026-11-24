// hrvr_stereo.cpp: true-stereo rendering for Hard Reset Redux x64 (written by the session reader 2026-11-24 from the PDB; first run 2026-11-24).
// (GOG hr.x64.exe, PE TimeDateStamp 0x579719BE). It has been compile-checked only and never run.
//
// WHAT THIS DOES
//   1. A 3-byte patch makes CRender::SetGlobalCB pass the eye as the matrix index:
//      RVA 0x1455BF  45 33 C0 (xor r8d,r8d)  ->  44 8B C5 (mov r8d,ebp ; ebp = EStereoEye)
//      Without it every pass reads SRenderView::worldToScreen[0] (the Left slot).
//   2. A vtable hook on CEntityCamera slot 26 (TransformUpdateCamera, vtable RVA 0x8692C8 + 0xD0).
//      After the original runs, it rebuilds the Left[0], Right[1] and Mono[2] matrices of
//      m_cameraMatrices[0] (camera) and [1] (weapon) from the headset views, plus m_worldToCamera.
//   3. "Sequential" stereo: the call to RenderCameraView in DrawFrame (RVA 0x13E631) is redirected
//      to rcv_wrapper. rcv_wrapper runs the original RenderCameraView twice, with the pass range
//      limited to eye 0 and then eye 1. After each run it hands that eye's finished picture to
//      stereo_capture_eye() (hrvr_frame.cpp), which copies it into the keyed-mutex shared texture.
//
// WHY THERE IS NO "JUST SET m_stereoEnabled" STEP (MEASURED, see the inbox note 2026-11-24-reader-stereo-hook-draft)
//   m_stereoEnabled (camera +0x9BF, copied to CRenderList +0x7A8) only does three things:
//     - It sets m_stereoPassNum = 2 for the built-in interleaved loop.
//     - It writes the HUD +-1 constant.
//     - It drives the dead NVAPI path.
//   The built-in loop is not usable without the 3D Vision driver:
//     - GBufferNormalPass always draws into ERT_Normals (7) and ERT_Depth (4), for both eyes.
//     - Every eye's normal pass runs before any eye is composed, so eye 1 overwrites eye 0's G-buffer.
//     - InitRenderTargets never creates ERT_DepthRight (5), ERT_NormalsRight (9) or ERT_LightingRight (11),
//       so the eye-1 compose has no depth buffer.
//   So here m_stereoEnabled stays 0. This keeps NVAPI and the HUD shift out of the picture.
//   One full single-eye RenderCameraView runs per eye instead. Targets 5, 9 and 11 are aliased (with AddRef)
//   to 4, 7 and 10, so code that indexes "target + eye" still lands on a real target.
//
// MATRIX CONVENTIONS (MEASURED from TransformUpdateCamera 0x1D1670 and Math::MatMulFull 0x1D0AB0)
//   - Row-major storage, row vectors: p' = p * M. worldToScreen = worldToCamera * cameraToScreen.
//   - Camera space is right-handed: +x right, +y up, the camera looks down -z.
//   - Clip w = -z, and depth is D3D 0..1 (near -> 0, far -> 1), not reversed.
//   - The world is Z-up. That does not matter here: everything is done in camera space.
//
// AXIS MAPPING (DERIVED)
//   OpenXR view and LOCAL space use +x right, +y up, -z forward. The engine's camera space uses the same axes
//   (A00 > 0 so +x maps to screen right, A11 > 0 so +y maps to screen up, A23 = -1 so forward is -z).
//   So we treat LOCAL space as "the game camera's frame". The game camera includes mouse/stick yaw and pitch,
//   so the headset moves the view relative to the game camera.
//   Head-relative poses need no axis swap. They are plugged straight into camera space:
//       worldToCamera_head = worldToCamera_game * inverse(HeadPose_in_LOCAL)
//   The engine's Z-up world only matters if you later want the headset to drive the player's world yaw.
//   In that case: world up = +Z, and player yaw rotates about +Z (CMoveAgent quaternion (cos y/2, 0, 0, sin y/2)).
//
// WHY THE EYE OFFSET IS NOT IN worldToCamera
//   The render list carries ONE worldToCamera (CRenderList +0x5E0) for both eyes. Lights, cameraToWorld and the
//   camera position are all built from it. Per-eye data lives only in cameraToScreen[eye] and worldToScreen[eye].
//   So the head pose goes into worldToCamera, and each eye's head-to-eye offset goes into its projection:
//       cameraToScreen[eye] = T(-eyeOffset) * P_eye       worldToScreen[eye] = worldToCamera_head * cameraToScreen[eye]
//   That is the same structure the engine's own stereo used.
//
// LIMITS FORCED BY THE G-BUFFER POSITION DECODER (MEASURED: UpdateGlobalCBPosDecoding 0x145E90)
//   The decoder reads only screenToCamera[eye] elements A00, A11, A20, A23, A30 and A33 into the global
//   constant buffer. It ignores A21 and A31 (vertical off-centre) and A22 and A32. So:
//     - Horizontal asymmetric FOV and a horizontal eye offset are fine.
//     - The vertical FOV must be symmetric. We use max(up, down) and tell OpenXR the FOV we actually rendered.
//     - Eye offsets must lie along head +x. The y and z parts are dropped.
//     - Eye rotation relative to the head (canted displays) is folded into a wider parallel frustum.
//   stereo_rendered_views() returns the pose and FOV each eye was really rendered with.
//   The projection layer MUST submit those, not the raw xrLocateViews result.
//
// TIMING (MEASURED)
//   Main thread, frame N:
//     CWorld::Tick 0x1C5600 calls m_camera->TransformUpdateCamera at 0x1C5E1C. Our hook runs there.
//     Then the visibility jobs run, which use the Mono matrices.
//     Then CSystem::RenderScene runs. CEntityCamera::GatherRenderListPerChunk 0x1D1CB0 copies these camera fields
//     into renderList[m_currentGatherId]:
//       cameraToScreen[m] and worldToScreen[m] for k = 0, 1; m_worldToCamera; near/far; the stereo fields.
//     Then CRender::DrawScene swaps the gather and render ids and pushes the render job.
//   Render thread:
//     DrawFrame -> SetupFrameState -> CFrameState::UpdateRenderView copies those slots one-to-one into
//     SRenderView[] and rebuilds every screenTo* matrix by inversion.
//   So writing the camera after the original TransformUpdateCamera is enough. The render list is not touched here.
//
// WHAT HOLDS THE FINISHED PICTURE (MEASURED, RenderCameraView 0x147A70, per eye iteration)
//   PostProcess 0x341B30 draws into ERT_Final (target 2). The overlay sort lists 0x25/0x26 go into Final too,
//   gated by flags bit 2 and r_draw_overlay. StretchBlit 0x148043 (dst = ERT_BackBuffer, src = ERT_Final) then
//   copies it to the backbuffer. DrawHUD (bit 2) and the console (bit 4, r_draw_hud_console) draw into
//   ERT_BackBuffer. Last comes RenderBackbufferCopy 0x149120, which does nothing in play
//   (m_backbufferCopyMode 0; 1 or 2 only on loading-screen freeze frames).
//   ERT_BackBuffer.m_texture is the swapchain buffer, the same pointer as GGFXDriver +0x5C0
//   (CreateBackBuffer 0x3348E0).
//   So when RenderCameraView returns:
//     GGFXDriver +0x5C0 (backbuffer) = the eye picture with HUD and console (HUD-viewport size, swapchain format)
//     ERT_Final m_texture            = the same picture before the HUD (scene-viewport size, engine format 13)
//   stereo_capture_source picks which one is handed over: 0 = backbuffer (default), 1 = Final.
//   With 1, the flat window keeps its HUD while the eyes get none (for a separate HUD layer later).
//
// INTERFACE WITH hrvr_frame.cpp / hrvr_xr.cpp (the two-device design)
//   in:  bool hrvr_latest_views(XrEyeView out[2])   newest views the XR thread located (hrvr.h)
//   out: void stereo_capture_eye(int eye, ID3D11Texture2D* src)   YOU implement it. The render thread calls it
//        once per eye, right after that eye was rendered, on the game's immediate context.
//        Copy src into g_eye[eye].g under its keyed mutex (AcquireSync(0,0); skip if busy). After a successful
//        copy and BEFORE ReleaseSync, call stereo_capture_commit(eye). Calling it under the mutex is what makes
//        the picture and its views match exactly.
//   bool stereo_views_for_submit(XrEyeView out[2])   XR thread: the pose and FOV each eye's newest picture in the
//        shared texture was rendered with. Call it while you hold that eye's keyed mutex, then submit out[eye]
//        in XrCompositionLayerProjectionView (pose + fov) instead of the located view.
//   If stereo_capture_commit is never called, the views are committed after stereo_capture_eye returns. That is
//   right unless the copy was skipped.
//
// Other calls:
//   stereo_install()     once, at attach (before the game's first frame)
//   stereo_took_frame()  at Present (render thread): true when this frame's eyes went through stereo_capture_eye.
//                        Then skip the mono "backbuffer to both eyes" copy. Otherwise (no pose yet, stereo off) keep it.
//   stereo_recenter()    request a recentre on the next camera update

#include "hrvr.h"
#include <math.h>
#include <string.h>
#include <stdint.h>
#include "begone/jitterlog.h"

extern void stereo_capture_eye(int eye, ID3D11Texture2D* src);   // hrvr_frame.cpp (render thread)

bool stereo_install();
void stereo_capture_commit(int eye);              // call inside stereo_capture_eye, after the copy, under the mutex
bool stereo_views_for_submit(XrEyeView out[2]);   // XR thread
bool stereo_took_frame();                         // render thread, at Present
void stereo_recenter();

// ------------------------------------------------------------------ build constants (MEASURED)
namespace rva {
const uint32_t kTimeDateStamp       = 0x579719BE;
const uint32_t GRender              = 0x00D67CD0;
const uint32_t GGFXDriver           = 0x00C88C90;
const uint32_t GWorld_ptr           = 0x00CC2000;   // CWorld*
const uint32_t VtblCEntityCamera    = 0x008692C8;
const uint32_t TransformUpdateCamera= 0x001D1670;   // vtable slot 26
const uint32_t RenderCameraView     = 0x00147A70;   // void CRender::RenderCameraView(unsigned flags)
const uint32_t Site_DrawFrame_RCV   = 0x0013E631;   // E8 3A 94 00 00 : call RenderCameraView
const uint32_t Patch_SetGlobalCB    = 0x001455BF;   // 45 33 C0 -> 44 8B C5
}
namespace off {
// CWorld
const uint32_t World_camera         = 0xF90;
// CEntityCamera
const uint32_t Cam_nearZ            = 0x064;
const uint32_t Cam_farZ             = 0x068;
const uint32_t Cam_worldToCamera    = 0x070;
const uint32_t Cam_matrices         = 0x0E0;  // SCameraMatrices[2], stride 0x3C0
const uint32_t CamM_stride          = 0x3C0;
const uint32_t CamM_screenToCamera  = 0x000;  // Matrix[3] (Left, Right, Mono)
const uint32_t CamM_screenToCamFov  = 0x0C0;  // screenToCamera_fovMultNormalized
const uint32_t CamM_screenToWorld   = 0x180;
const uint32_t CamM_cameraToScreen  = 0x240;
const uint32_t CamM_worldToScreen   = 0x300;
const uint32_t Cam_stereoEnabled    = 0x9BF;
// CRender
const uint32_t R_renderTargets      = 0x127E9A0;  // CRenderTargetW32[30], stride 0x48
const uint32_t R_gatherId           = 0x1280AC0;
const uint32_t R_renderId           = 0x1280AC4;
const uint32_t R_passStart          = 0x12820C8;  // CFrameState::m_stereoPassStart
const uint32_t R_passNum            = 0x12820CC;  // CFrameState::m_stereoPassNum (loop END, exclusive)
const uint32_t R_renderList         = 0x127F250;  // CRenderList[2], stride 0xA80
const uint32_t RL_stride            = 0xA80;
const uint32_t RL_gameTimeDelta     = 0x704;      // m_gameOrEngineTimeDelta (read in RCV only by PPSSAOTemporal)
const uint32_t RL_engineTimeDelta   = 0x70C;      // m_engineTimeDelta (read in RCV only by the video players)
const uint32_t RT_Final             = 2;          // ERT_Final
// CRenderTargetW32: +0x10 texture, +0x18 textureDepthRead, +0x20 RTV, +0x28 DSV(read), +0x30 DSV(write), +0x38 SRV, +0x40 stencil SRV
const uint32_t RT_size              = 0x48;
// CGFXDriverW32
const uint32_t Gfx_backBuffer       = 0x5C0;
}
// Choose the stereo method. false = sequential (recommended). true = the built-in interleaved loop, which is
// broken (see the header comment). It is kept only to show where m_stereoEnabled is set.
static const bool kNativeLoop = false;

// ------------------------------------------------------------------ small 4x4 math (row vectors)
struct M4 { float m[4][4]; };

static M4 m4_identity() { M4 r; memset(&r, 0, sizeof r); r.m[0][0] = r.m[1][1] = r.m[2][2] = r.m[3][3] = 1.f; return r; }

// C = A * B, so that p * C == (p * A) * B.
static M4 m4_mul(const M4& a, const M4& b) {
    M4 c;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            c.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
    return c;
}

// General inverse (Gauss-Jordan, partial pivoting). Projection matrices are not rigid, so this is needed.
static bool m4_inverse(const M4& in, M4& out) {
    float a[4][8];
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { a[i][j] = in.m[i][j]; a[i][j + 4] = (i == j) ? 1.f : 0.f; }
    for (int c = 0; c < 4; c++) {
        int p = c; float best = fabsf(a[c][c]);
        for (int r = c + 1; r < 4; r++) if (fabsf(a[r][c]) > best) { best = fabsf(a[r][c]); p = r; }
        if (best < 1e-12f) return false;
        if (p != c) for (int j = 0; j < 8; j++) { float t = a[c][j]; a[c][j] = a[p][j]; a[p][j] = t; }
        float inv = 1.f / a[c][c];
        for (int j = 0; j < 8; j++) a[c][j] *= inv;
        for (int r = 0; r < 4; r++) if (r != c) {
            float f = a[r][c];
            if (f != 0.f) for (int j = 0; j < 8; j++) a[r][j] -= f * a[c][j];
        }
    }
    for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) out.m[i][j] = a[i][j + 4];
    return true;
}

struct V3 { float x, y, z; };
static V3 v3(float x, float y, float z) { V3 r = { x, y, z }; return r; }
static V3 v3_sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static float v3_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// Rotation rows of a unit quaternion (x y z w). With row vectors, row i is the image of basis vector e_i.
// So row 0 is the rotated +x axis, row 1 the rotated +y axis, row 2 the rotated +z axis.
static void quat_rows(const float q[4], V3 row[3]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    row[0] = v3(1 - 2 * (y * y + z * z), 2 * (x * y + w * z),     2 * (x * z - w * y));
    row[1] = v3(2 * (x * y - w * z),     1 - 2 * (x * x + z * z), 2 * (y * z + w * x));
    row[2] = v3(2 * (x * z + w * y),     2 * (y * z - w * x),     1 - 2 * (x * x + y * y));
}
static void quat_norm(float q[4]) {
    float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (l < 1e-6f) { q[0] = q[1] = q[2] = 0; q[3] = 1; return; }
    for (int i = 0; i < 4; i++) q[i] /= l;
}

// Rigid pose matrix (row vectors): p_parent = p_local * M, with M = [R ; t].
static M4 pose_matrix(const V3 r[3], V3 t) {
    M4 m = m4_identity();
    m.m[0][0] = r[0].x; m.m[0][1] = r[0].y; m.m[0][2] = r[0].z;
    m.m[1][0] = r[1].x; m.m[1][1] = r[1].y; m.m[1][2] = r[1].z;
    m.m[2][0] = r[2].x; m.m[2][1] = r[2].y; m.m[2][2] = r[2].z;
    m.m[3][0] = t.x;    m.m[3][1] = t.y;    m.m[3][2] = t.z;
    return m;
}
// Inverse of a rigid [R ; t] is [R^T ; -t * R^T].
static M4 pose_inverse(const M4& p) {
    M4 r = m4_identity();
    for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r.m[i][j] = p.m[j][i];
    for (int j = 0; j < 3; j++)
        r.m[3][j] = -(p.m[3][0] * r.m[0][j] + p.m[3][1] * r.m[1][j] + p.m[3][2] * r.m[2][j]);
    return r;
}

// Off-axis perspective in the engine's convention: row vectors, right-handed, looks down -z, depth 0..1.
// l, r, b, t are TANGENTS of the frustum edges (l < 0 < r, b < 0 < t); n and f are the near and far distances.
//   clip.x = A00*x + A20*z         ndc.x = clip.x / (-z) = A00*(x/-z) - A20
//     We need ndc.x = -1 at x/-z = l and +1 at x/-z = r, which gives A00 = 2/(r-l), A20 = (r+l)/(r-l).
//   The same reasoning on y gives A11 = 2/(t-b), A21 = (t+b)/(t-b).
//   clip.z = A22*z + A32,  clip.w = -z (A23 = -1). Depth 0 at z = -n and 1 at z = -f gives
//     A22 = f/(n-f), A32 = n*f/(n-f).
//   This is D3DXMatrixPerspectiveOffCenterRH in tangent form, the same layout TransformUpdateCamera writes.
static M4 proj_offcenter(float l, float r, float b, float t, float n, float f) {
    M4 p; memset(&p, 0, sizeof p);
    p.m[0][0] = 2.f / (r - l);
    p.m[1][1] = 2.f / (t - b);
    p.m[2][0] = (r + l) / (r - l);
    p.m[2][1] = (t + b) / (t - b);
    p.m[2][2] = f / (n - f);
    p.m[2][3] = -1.f;
    p.m[3][2] = n * f / (n - f);
    return p;
}
// Translation (row vectors): p' = p + d.
static M4 translate(float dx, float dy, float dz) { M4 m = m4_identity(); m.m[3][0] = dx; m.m[3][1] = dy; m.m[3][2] = dz; return m; }

// ------------------------------------------------------------------ state
static uint8_t* g_base = NULL;
typedef void (*TucFn)(void* cam);
typedef void (*RcvFn)(void* render, unsigned flags);
static TucFn g_orig_tuc = NULL;
static RcvFn g_orig_rcv = NULL;
static bool  g_installed = false, g_sequential = false;
// Config, read once at install (cfg_* calls GetPrivateProfile*, a file read, so not per frame).
static float g_world_scale = 1.0f;      // world_scale: game units per metre
static bool  g_hud_in_eyes = true;      // stereo_hud_in_eyes
static int   g_capture_src = 0;         // stereo_capture_source: 0 backbuffer, 1 ERT_Final

// Headset-pose bookkeeping. Each render-list slot (gather id 0 or 1) gets the views it was built with.
// The main thread writes slot[gatherId]; the render thread reads slot[renderId]. The ids differ while both run.
struct Slot { XrEyeView view[2]; bool valid; };
static Slot g_slot[2];
static volatile LONG g_recenter = 1;            // recentre on the first valid pose
static M4 g_ref_inv = { { {1,0,0,0},{0,1,0,0},{0,0,1,0},{0,0,0,1} } };   // inverse of the recentre reference pose

// Views for submission. Render thread: g_pending[eye] is set before stereo_capture_eye(eye). stereo_capture_commit
// moves it to g_committed[eye]. XR thread: stereo_views_for_submit reads g_committed. All of it is under g_view_lock
// (an SRW lock; static init, nothing to create or free).
static SRWLOCK g_view_lock = SRWLOCK_INIT;
static XrEyeView g_pending[2], g_committed[2];
static bool g_committed_valid[2] = { false, false };
static volatile LONG g_commit_seen = 0;         // 1 once hrvr_frame.cpp calls stereo_capture_commit at all
static bool g_took_frame = false;               // render thread only: set by rcv_wrapper, cleared at Present

template <class T> static T* at(void* p, uint32_t o) { return (T*)((uint8_t*)p + o); }

static bool write_code(void* dst, const void* src, size_t n) {
    DWORD old;
    if (!VirtualProtect(dst, n, PAGE_EXECUTE_READWRITE, &old)) return false;
    memcpy(dst, src, n);
    DWORD tmp; VirtualProtect(dst, n, old, &tmp);
    FlushInstructionCache(GetCurrentProcess(), dst, n);
    return true;
}

// Executable memory within +-2 GB of the exe, so a rel32 call can reach a jump stub there.
static uint8_t* alloc_near(uint8_t* target, size_t size) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity;
    uintptr_t lo = (uintptr_t)target > 0x70000000u ? (uintptr_t)target - 0x70000000u : gran;
    uintptr_t hi = (uintptr_t)target + 0x70000000u;
    for (uintptr_t a = ((uintptr_t)target & ~(gran - 1)); a > lo; a -= gran) {
        void* p = VirtualAlloc((void*)a, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (p) return (uint8_t*)p;
    }
    for (uintptr_t a = ((uintptr_t)target & ~(gran - 1)) + gran; a < hi; a += gran) {
        void* p = VirtualAlloc((void*)a, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (p) return (uint8_t*)p;
    }
    return NULL;
}

// ------------------------------------------------------------------ per-eye frustum from an XrEyeView
// Re-expresses one eye's FOV in the HEAD orientation and makes it vertically symmetric
// (the G-buffer decoder cannot do vertical off-centre; see the header).
// Canted eyes: the four edge directions are rotated into the head frame, giving a parallel frustum that contains them.
struct EyeFrustum { float l, r, b, t; float ex; };   // tangents, plus the eye offset along head +x (metres)

static EyeFrustum eye_frustum(const XrEyeView& e, const V3 head_rows[3], V3 head_pos) {
    EyeFrustum f;
    float tl = tanf(e.fov[0]), tr = tanf(e.fov[1]), tu = tanf(e.fov[2]), td = tanf(e.fov[3]);
    V3 er[3]; float q[4] = { e.quat[0], e.quat[1], e.quat[2], e.quat[3] }; quat_norm(q); quat_rows(q, er);
    // Edge direction in eye space, d_eye = (x, y, -1); in LOCAL space d = x*er0 + y*er1 - er2;
    // in head space d_head = (d.hx, d.hy, d.hz) with d.hx = dot(d, head_row0), and so on.
    // Sample the 4 corners and the 4 edge midpoints. Once the frustum is rotated, a corner can lie
    // further out than any midpoint, so all eight are taken into the min/max.
    float edge[8][2] = { { tl, tu }, { tr, tu }, { tl, td }, { tr, td }, { tl, 0 }, { tr, 0 }, { 0, tu }, { 0, td } };
    float minx = 1e9f, maxx = -1e9f, miny = 1e9f, maxy = -1e9f;
    for (int i = 0; i < 8; i++) {
        V3 d = v3(edge[i][0] * er[0].x + edge[i][1] * er[1].x - er[2].x,
                  edge[i][0] * er[0].y + edge[i][1] * er[1].y - er[2].y,
                  edge[i][0] * er[0].z + edge[i][1] * er[1].z - er[2].z);
        float hx = v3_dot(d, head_rows[0]), hy = v3_dot(d, head_rows[1]), hz = v3_dot(d, head_rows[2]);
        if (hz > -1e-3f) hz = -1e-3f;                    // guard: edge behind the head (absurd FOV)
        float X = hx / -hz, Y = hy / -hz;
        if (X < minx) minx = X; if (X > maxx) maxx = X;
        if (Y < miny) miny = Y; if (Y > maxy) maxy = Y;
    }
    float ty = fmaxf(fabsf(miny), fabsf(maxy));          // vertical symmetric
    f.l = minx; f.r = maxx; f.b = -ty; f.t = ty;
    V3 rel = v3_sub(v3(e.pos[0], e.pos[1], e.pos[2]), head_pos);
    f.ex = v3_dot(rel, head_rows[0]);                    // keep only the offset along head +x
    return f;
}

static bool views_valid(const XrEyeView v[2]) {
    for (int e = 0; e < 2; e++) {
        float l = v[e].quat[0] * v[e].quat[0] + v[e].quat[1] * v[e].quat[1] + v[e].quat[2] * v[e].quat[2] + v[e].quat[3] * v[e].quat[3];
        if (l < 0.25f) return false;
        if (!(v[e].fov[1] > v[e].fov[0]) || !(v[e].fov[2] > v[e].fov[3])) return false;
    }
    return true;
}

// Writes Matrix[slot] of one SCameraMatrices block.
static void put(void* camM, uint32_t field, int slot, const M4& m) { memcpy(at<uint8_t>(camM, field + slot * 0x40), &m, 64); }

// ------------------------------------------------------------------ the TransformUpdateCamera hook (main thread)
static void hook_tuc(void* cam) {
    g_orig_tuc(cam);                                     // the engine builds its mono and stereo matrices first
    if (!g_installed) return;
    uint8_t* world = *(uint8_t**)(g_base + rva::GWorld_ptr);
    if (!world || *(void**)(world + off::World_camera) != cam) return;   // only the world's active camera
    uint8_t* render = g_base + rva::GRender;
    uint32_t gid = *at<uint32_t>(render, off::R_gatherId) & 1;

    XrEyeView v[2]; memset(v, 0, sizeof v);
    // Newest views the XR thread located, predicted for ITS frame's display time. The game shows this frame
    // a little later. That is fine: we submit exactly the pose we rendered with, and the runtime reprojects
    // the difference.
    if (!hrvr_latest_views(v) || !views_valid(v)) { g_slot[gid].valid = false; return; }   // leave the engine's mono matrices alone

    const float scale = g_world_scale;   // game units per metre (INFERRED ~1: player height 2.0, near 0.1)
    const float n = *at<float>(cam, off::Cam_nearZ), f = *at<float>(cam, off::Cam_farZ);

    // Head frame = midpoint of the eyes, orientation = normalised mean of the two eye quaternions.
    float hq[4];
    float sgn = (v[0].quat[0] * v[1].quat[0] + v[0].quat[1] * v[1].quat[1] + v[0].quat[2] * v[1].quat[2] + v[0].quat[3] * v[1].quat[3]) < 0 ? -1.f : 1.f;
    for (int i = 0; i < 4; i++) hq[i] = v[0].quat[i] + sgn * v[1].quat[i];
    quat_norm(hq);
    V3 hr[3]; quat_rows(hq, hr);
    V3 hp = v3(0.5f * (v[0].pos[0] + v[1].pos[0]), 0.5f * (v[0].pos[1] + v[1].pos[1]), 0.5f * (v[0].pos[2] + v[1].pos[2]));

    // Recentre: the reference is the current head yaw (about LOCAL +y) and position. Pitch and roll stay absolute.
    if (InterlockedExchange(&g_recenter, 0)) {
        float fx = -hr[2].x, fz = -hr[2].z;              // head forward (-z axis) projected on the floor plane
        float yaw = atan2f(-fx, -fz);                    // angle about +y, from -z towards -x
        float c = cosf(yaw), s = sinf(yaw);
        V3 rr[3] = { v3(c, 0, -s), v3(0, 1, 0), v3(s, 0, c) };   // rotation about +y by yaw (row form)
        g_ref_inv = pose_inverse(pose_matrix(rr, v3(hp.x * scale, hp.y * scale, hp.z * scale)));
        hrvr_log("stereo: recentred (yaw %.1f deg)", yaw * 57.29578f);
    }

    // HeadPose relative to the reference, in game-camera space (same axes, see the header).
    M4 head = m4_mul(pose_matrix(hr, v3(hp.x * scale, hp.y * scale, hp.z * scale)), g_ref_inv);
    M4 w2c_game; memcpy(&w2c_game, at<uint8_t>(cam, off::Cam_worldToCamera), 64);
    // p_head = p_gameCam * inverse(head), so worldToCamera_head = worldToCamera_game * inverse(head).
    M4 head_inv; if (!m4_inverse(head, head_inv)) return;
    M4 w2c = m4_mul(w2c_game, head_inv);

    EyeFrustum ef[2] = { eye_frustum(v[0], hr, hp), eye_frustum(v[1], hr, hp) };

    // Mono slot: culling (visibility, occluders, streaming), GetRay (aim), ProjectToScreen, mirror and lens flares.
    // It uses a symmetric frustum covering both eyes, with its apex pulled back by s along +z so that the
    // eyes' side planes (offset +-ex) are inside it: tx * s >= |ex|  ->  s = max|ex| / tx.
    float tx = 0, ty = 0, exmax = 0;
    for (int e = 0; e < 2; e++) {
        tx = fmaxf(tx, fmaxf(fabsf(ef[e].l), fabsf(ef[e].r)));
        ty = fmaxf(ty, ef[e].t);
        exmax = fmaxf(exmax, fabsf(ef[e].ex) * scale);
    }
    float s_back = exmax / tx;
    M4 c2s_mono = m4_mul(translate(0, 0, -s_back), proj_offcenter(-tx, tx, -ty, ty, n, f));

    M4 c2s[3], w2s[3];
    for (int e = 0; e < 2; e++) {
        // The eye sits at +ex along head +x, so p_eye = p_head - (ex, 0, 0).
        c2s[e] = m4_mul(translate(-ef[e].ex * scale, 0, 0), proj_offcenter(ef[e].l, ef[e].r, ef[e].b, ef[e].t, n, f));
        w2s[e] = m4_mul(w2c, c2s[e]);
    }
    c2s[2] = c2s_mono; w2s[2] = m4_mul(w2c, c2s_mono);

    // Write both SCameraMatrices (k = 0 camera, k = 1 weapon). The weapon gets the same per-eye projection so
    // the gun is in correct stereo. The engine's separate r_weapon_fov is dropped (INFERRED: the gun may clip into walls).
    for (int k = 0; k < 2; k++) {
        void* cm = at<uint8_t>(cam, off::Cam_matrices + k * off::CamM_stride);
        for (int m = 0; m < 3; m++) {
            M4 s2c, s2w;
            if (!m4_inverse(c2s[m], s2c) || !m4_inverse(w2s[m], s2w)) return;
            put(cm, off::CamM_cameraToScreen, m, c2s[m]);
            put(cm, off::CamM_worldToScreen,  m, w2s[m]);
            put(cm, off::CamM_screenToCamera, m, s2c);
            put(cm, off::CamM_screenToCamFov, m, s2c);
            put(cm, off::CamM_screenToWorld,  m, s2w);
        }
    }
    memcpy(at<uint8_t>(cam, off::Cam_worldToCamera), &w2c, 64);   // copied to CRenderList +0x5E0 by the gather
    if (kNativeLoop) *at<uint8_t>(cam, off::Cam_stereoEnabled) = 1;   // the "official" switch (see the header: broken)

    // Remember what each eye is rendered with: orientation = head, position = eye on the head +x axis,
    // FOV = the parallel, vertically symmetric frustum.
    for (int e = 0; e < 2; e++) {
        XrEyeView& o = g_slot[gid].view[e];
        o.pos[0] = hp.x + hr[0].x * ef[e].ex; o.pos[1] = hp.y + hr[0].y * ef[e].ex; o.pos[2] = hp.z + hr[0].z * ef[e].ex;
        for (int i = 0; i < 4; i++) o.quat[i] = hq[i];
        o.fov[0] = atanf(ef[e].l); o.fov[1] = atanf(ef[e].r); o.fov[2] = atanf(ef[e].t); o.fov[3] = atanf(ef[e].b);
    }
    g_slot[gid].valid = true;
    jl_camera_q(hq[0], hq[1], hq[2], hq[3], hp.x, hp.y, hp.z);   // jitter recorder: the pose the camera was WRITTEN with
}

// ------------------------------------------------------------------ right-eye target aliases (render thread)
// Targets 5, 9 and 11 are never created (MEASURED, InitRenderTargets 0x13C790), but RenderCameraView, DLighting,
// GetDepthStencil and others index "target + eye". Each frame we make 5/9/11 a copy of 4/7/10, AddRef'ing
// every view. CRenderTargetW32::Destroy (0x334980) Releases and NULLs each pointer per entry, so
// DestroyRenderTargets stays balanced. After InitRenderTargets the aliases are empty, and this re-creates them.
static void alias_right_targets(uint8_t* render) {
    static const int pairs[3][2] = { { 5, 4 }, { 9, 7 }, { 11, 10 } };
    uint8_t* rt = render + off::R_renderTargets;
    for (int i = 0; i < 3; i++) {
        uint8_t* dst = rt + pairs[i][0] * off::RT_size;
        uint8_t* src = rt + pairs[i][1] * off::RT_size;
        if (*(void**)(dst + 0x10) == *(void**)(src + 0x10)) continue;          // already aliased (or both empty)
        for (uint32_t o = 0x10; o <= 0x40; o += 8) { IUnknown* u = *(IUnknown**)(dst + o); if (u) u->Release(); }
        memcpy(dst, src, off::RT_size);
        for (uint32_t o = 0x10; o <= 0x40; o += 8) { IUnknown* u = *(IUnknown**)(dst + o); if (u) u->AddRef(); }
    }
}

// The eye's finished picture, chosen by stereo_capture_source (see the header).
static ID3D11Texture2D* eye_picture(uint8_t* render) {
    ID3D11Texture2D* bb = *(ID3D11Texture2D**)(g_base + rva::GGFXDriver + off::Gfx_backBuffer);
    if (g_capture_src != 1) return bb;
    ID3D11Texture2D* fin = *(ID3D11Texture2D**)(render + off::R_renderTargets + off::RT_Final * off::RT_size + 0x10);
    if (!fin || !bb) return bb;
    // Final is in the engine's format 13 at the scene-viewport size. The shared textures use the swapchain's format.
    // CopySubresourceRegion needs the same format group, so fall back to the backbuffer when they differ.
    static int checked = 0;   // 0 = unknown, 1 = Final usable, 2 = not (render thread only)
    if (!checked) {
        D3D11_TEXTURE2D_DESC a, b; fin->GetDesc(&a); bb->GetDesc(&b);
        checked = (a.Format == b.Format && a.SampleDesc.Count == 1) ? 1 : 2;
        hrvr_log("stereo: ERT_Final %ux%u fmt %d, backbuffer %ux%u fmt %d -> capturing %s", a.Width, a.Height, (int)a.Format,
                 b.Width, b.Height, (int)b.Format, checked == 1 ? "Final (pre-HUD)" : "the backbuffer (format differs)");
    }
    return checked == 1 ? fin : bb;
}

// Render thread: record the views this eye was rendered with, then hand the picture over.
static void hand_over(int eye, uint8_t* render, const XrEyeView& view) {
    AcquireSRWLockExclusive(&g_view_lock);
    g_pending[eye] = view;
    ReleaseSRWLockExclusive(&g_view_lock);
    ID3D11Texture2D* src = eye_picture(render);
    if (!src) return;
    stereo_capture_eye(eye, src);
    if (!g_commit_seen) stereo_capture_commit(eye);   // fallback for a stereo_capture_eye that never commits
}

// ------------------------------------------------------------------ RenderCameraView wrapper (render thread)
// flags (from DrawFrame): 0xFFFF, or 0xFFFE when r_draw_weapon = 0. Bit 1 (2) = overlay, video and HUD;
// bit 2 (4) = console. stereo_hud_in_eyes = 0 clears both, giving HUD-free eye pictures. Menus are HUD, so
// they vanish too; keep 1 until the HUD gets its own layer.
static void rcv_wrapper(void* render_v, unsigned flags) {
    uint8_t* render = (uint8_t*)render_v;
    uint32_t rid = *at<uint32_t>(render, off::R_renderId) & 1;
    if (!g_sequential || !g_slot[rid].valid || kNativeLoop) { g_orig_rcv(render, flags); return; }
    alias_right_targets(render);
    uint32_t* start = at<uint32_t>(render, off::R_passStart);
    uint32_t* num   = at<uint32_t>(render, off::R_passNum);
    uint32_t s0 = *start, n0 = *num;
    unsigned f = g_hud_in_eyes ? flags : (flags & ~6u);
    // Time deltas. RenderCameraView reads them only for:
    //   - video playback (m_engineTimeDelta): CVideoPlayerInstance::Draw advances the clip clock and the fade timers
    //     by dt on EVERY call (MEASURED 0x1607A0);
    //   - the SSAO temporal fade (m_gameOrEngineTimeDelta), off by default.
    // Eye 1 gets dt = 0, so videos and fades run at normal speed, not 2x.
    uint8_t* rl = render + off::R_renderList + rid * off::RL_stride;
    float* dtEngine = at<float>(rl, off::RL_engineTimeDelta);
    float* dtGame   = at<float>(rl, off::RL_gameTimeDelta);
    const float dtE0 = *dtEngine, dtG0 = *dtGame;
    for (uint32_t eye = 0; eye < 2; eye++) {
        // Range [eye, eye+1): every loop in RenderCameraView and DLighting runs once, for this eye only.
        // (num - start) == 1, so NvAPI_Stereo_SetActiveEye is never called.
        *start = eye; *num = eye + 1;
        if (eye == 1) { *dtEngine = 0.f; *dtGame = 0.f; }
        g_orig_rcv(render, f);
        hand_over((int)eye, render, g_slot[rid].view[eye]);
    }
    *dtEngine = dtE0; *dtGame = dtG0;
    *start = s0; *num = n0;
    g_took_frame = true;
}

// ------------------------------------------------------------------ install
bool stereo_install() {
    if (g_installed) return true;
    g_base = (uint8_t*)GetModuleHandleA(NULL);
    IMAGE_DOS_HEADER* dos = (IMAGE_DOS_HEADER*)g_base;
    IMAGE_NT_HEADERS64* nt = (IMAGE_NT_HEADERS64*)(g_base + dos->e_lfanew);
    if (nt->FileHeader.TimeDateStamp != rva::kTimeDateStamp) {
        hrvr_log("stereo: wrong exe build (TimeDateStamp %08lx, want %08x); not installing",
                 (unsigned long)nt->FileHeader.TimeDateStamp, rva::kTimeDateStamp);
        return false;
    }

    g_world_scale = cfg_float("world_scale", 1.0f);
    if (!(g_world_scale > 0.01f && g_world_scale < 100.f)) g_world_scale = 1.0f;
    g_hud_in_eyes = cfg_int("stereo_hud_in_eyes", 1) != 0;
    g_capture_src = cfg_int("stereo_capture_source", 0);

    // 1. SetGlobalCB: use the eye as the matrix slot.
    {
        uint8_t* p = g_base + rva::Patch_SetGlobalCB;
        static const uint8_t want[3] = { 0x45, 0x33, 0xC0 }, put3[3] = { 0x44, 0x8B, 0xC5 };
        if (memcmp(p, put3, 3) == 0) hrvr_log("stereo: SetGlobalCB patch already present");
        else if (memcmp(p, want, 3) != 0) {
            hrvr_log("stereo: bytes at RVA %06x are %02x %02x %02x, expected 45 33 C0; refusing", rva::Patch_SetGlobalCB, p[0], p[1], p[2]);
            return false;
        } else if (!write_code(p, put3, 3)) { hrvr_log("stereo: VirtualProtect failed on the SetGlobalCB patch"); return false; }
    }

    // 2. CEntityCamera vtable slot 26.
    {
        // The only vtable in the exe holding TransformUpdateCamera is this one (RVA 0x869398, MEASURED), so no subclass bypasses it.
        void** slot = (void**)(g_base + rva::VtblCEntityCamera + 26 * 8);
        void* expect = g_base + rva::TransformUpdateCamera;
        if (*slot != expect) { hrvr_log("stereo: vtable slot 26 is %p, expected %p; refusing", *slot, expect); return false; }
        g_orig_tuc = (TucFn)expect;
        void* mine = (void*)&hook_tuc;
        if (!write_code(slot, &mine, sizeof mine)) { hrvr_log("stereo: VirtualProtect failed on the vtable"); return false; }
    }

    // 3. Sequential stereo: redirect DrawFrame's call to RenderCameraView through a jump stub near the exe.
    g_orig_rcv = (RcvFn)(g_base + rva::RenderCameraView);
    if (cfg_int("stereo", 1) && !kNativeLoop) {
        uint8_t* site = g_base + rva::Site_DrawFrame_RCV;
        int32_t rel; memcpy(&rel, site + 1, 4);
        if (site[0] != 0xE8 || site + 5 + rel != g_base + rva::RenderCameraView) {
            hrvr_log("stereo: call site %06x is not 'call RenderCameraView'; sequential stereo off", rva::Site_DrawFrame_RCV);
        } else {
            uint8_t* stub = alloc_near(site, 64);
            if (!stub) hrvr_log("stereo: no memory near the exe for the jump stub; sequential stereo off");
            else {
                // FF 25 00000000 <abs64> : jmp [rip+0] -> rcv_wrapper
                uint64_t abs = (uint64_t)(uintptr_t)&rcv_wrapper;
                stub[0] = 0xFF; stub[1] = 0x25; memset(stub + 2, 0, 4); memcpy(stub + 6, &abs, 8);
                FlushInstructionCache(GetCurrentProcess(), stub, 14);
                int32_t nrel = (int32_t)(stub - (site + 5));
                uint8_t call[5] = { 0xE8 }; memcpy(call + 1, &nrel, 4);
                if (write_code(site, call, 5)) g_sequential = true;
                else hrvr_log("stereo: VirtualProtect failed on the call site");
            }
        }
    }
    g_installed = true;
    hrvr_log("stereo: installed (SetGlobalCB eye patch, camera hook, sequential=%d)", (int)g_sequential);
    return true;
}

// Render thread, from inside stereo_capture_eye, after a successful copy and before ReleaseSync.
void stereo_capture_commit(int eye) {
    if (eye != 0 && eye != 1) return;
    g_commit_seen = 1;
    AcquireSRWLockExclusive(&g_view_lock);
    g_committed[eye] = g_pending[eye];
    g_committed_valid[eye] = true;
    ReleaseSRWLockExclusive(&g_view_lock);
}

// XR thread. Returns false until both eyes have a committed picture. Call it while holding the eye's keyed
// mutex and use out[eye]: that is exactly the view the picture in the shared texture was rendered with.
bool stereo_views_for_submit(XrEyeView out[2]) {
    AcquireSRWLockShared(&g_view_lock);
    bool ok = g_committed_valid[0] && g_committed_valid[1];
    if (ok) { out[0] = g_committed[0]; out[1] = g_committed[1]; }
    ReleaseSRWLockShared(&g_view_lock);
    return ok;
}
bool stereo_took_frame() { bool t = g_took_frame; g_took_frame = false; return t; }
void stereo_recenter() { InterlockedExchange(&g_recenter, 1); }
