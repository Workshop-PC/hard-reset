// hrvr_frame.cpp: the hand-over between the game's frames and the OpenXR frames.
//
// Two devices, two threads (settled 2026-11-24 after builds 3-8):
//  * OpenXR on the game's render-job thread deadlocks: the runtime's window (the simulator's preview) lives on
//    that thread, its activation sends synchronous messages to the game's main window, and the main thread is
//    waiting for the render job (builds 3, 4, 5, 8: hung inside xrWaitFrame/xrEndFrame).
//  * OpenXR on a thread of ours but with the GAME's device crashes: the runtime composites with that device's
//    immediate context, in the middle of the game's frame (build 7: access violation in d3d11.dll).
// So the XR thread (ours, pumps messages) runs the session on a device of its own. The game's render thread, at
// each Present, copies each eye picture into a shared texture (keyed mutex); the XR thread copies the newest one
// into the OpenXR swapchain at its own pace. Neither thread ever waits long for the other.
#include "hrvr.h"

static const unsigned kLogEveryXrFrames = 900;  // one status line every 900 XR frames (15 s at 60 Hz)
static const DWORD kIdleSleepMs = 20;            // XR thread rest while the session is not running
static const DWORD kXrEyeWaitMs = 8;             // longest the XR thread waits for an eye texture the game holds

static ID3D11Device* g_gdev = NULL;          // the game's device and context (render thread only)
static ID3D11DeviceContext* g_gctx = NULL;
static ID3D11Device* g_xdev = NULL;          // ours (XR thread only)
static ID3D11DeviceContext* g_xctx = NULL;
struct Shared { ID3D11Texture2D* g; IDXGIKeyedMutex* gkm; ID3D11Texture2D* x; IDXGIKeyedMutex* xkm; };
static Shared g_eye[2];
// The XR thread's own last good copy of each eye, with the view it was rendered with. Submitting from these
// means a busy shared texture never drops the projection layer (a black flash) for a frame.
static ID3D11Texture2D* g_last[2] = { NULL, NULL };
static XrEyeView g_last_view[2];
static bool g_last_has_view[2] = { false, false };
static bool g_last_ok[2] = { false, false };
static volatile LONG g_ready = 0;            // 1 once the session and the shared textures exist
static volatile LONG g_have_picture = 0;
static bool g_tried = false;
static unsigned g_frames = 0, g_skipped = 0;

static CRITICAL_SECTION g_view_cs;
static XrEyeView g_latest[2];
static volatile LONG g_have_views = 0;

bool hrvr_latest_views(XrEyeView out[2]) {
    if (!g_have_views) return false;
    EnterCriticalSection(&g_view_cs);
    out[0] = g_latest[0]; out[1] = g_latest[1];
    LeaveCriticalSection(&g_view_cs);
    return true;
}

static bool make_shared(int w, int h, DXGI_FORMAT f) {
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = w; td.Height = h; td.MipLevels = 1; td.ArraySize = 1; td.Format = f; td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    td.MiscFlags = D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
    for (int e = 0; e < 2; e++) {
        Shared& S = g_eye[e];
        if (FAILED(g_gdev->CreateTexture2D(&td, NULL, &S.g))) { hrvr_log("shared texture failed"); return false; }
        S.g->QueryInterface(__uuidof(IDXGIKeyedMutex), (void**)&S.gkm);
        IDXGIResource* r = NULL; HANDLE hnd = NULL;
        S.g->QueryInterface(__uuidof(IDXGIResource), (void**)&r);
        if (r) { r->GetSharedHandle(&hnd); r->Release(); }
        if (!hnd || FAILED(g_xdev->OpenSharedResource(hnd, __uuidof(ID3D11Texture2D), (void**)&S.x)) || !S.x) {
            hrvr_log("opening the shared texture on our device failed"); return false;
        }
        S.x->QueryInterface(__uuidof(IDXGIKeyedMutex), (void**)&S.xkm);
        if (!S.gkm || !S.xkm) { hrvr_log("no keyed mutex"); return false; }
        D3D11_TEXTURE2D_DESC ld = td; ld.MiscFlags = 0;
        if (FAILED(g_xdev->CreateTexture2D(&ld, NULL, &g_last[e]))) { hrvr_log("last-good texture failed"); return false; }
    }
    return true;
}

// Render thread, game context: one eye's finished picture (stereo). Never waits: a busy texture skips this copy.
void stereo_capture_eye(int eye, ID3D11Texture2D* src) {
    if (!g_ready || eye < 0 || eye > 1 || !src) return;
    Shared& S = g_eye[eye];
    if (S.gkm->AcquireSync(0, 0) != S_OK) { g_skipped++; return; }
    D3D11_TEXTURE2D_DESC sd, dd; src->GetDesc(&sd); S.g->GetDesc(&dd);
    D3D11_BOX box = { 0, 0, 0, sd.Width < dd.Width ? sd.Width : dd.Width, sd.Height < dd.Height ? sd.Height : dd.Height, 1 };
    g_gctx->CopySubresourceRegion(S.g, 0, 0, 0, 0, src, 0, &box);
    stereo_capture_commit(eye);          // the view goes with the picture, under the same mutex
    S.gkm->ReleaseSync(0);
    InterlockedExchange(&g_have_picture, 1);
}

static void xr_one_frame() {
    static unsigned n = 0;
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
    XrEyeView v[2];
    if (xr_begin_frame(v)) {
        EnterCriticalSection(&g_view_cs);
        g_latest[0] = v[0]; g_latest[1] = v[1];
        LeaveCriticalSection(&g_view_cs);
        InterlockedExchange(&g_have_views, 1);
        if (g_have_picture)
            for (int e = 0; e < 2; e++) {
                if (g_eye[e].xkm->AcquireSync(0, kXrEyeWaitMs) == S_OK) {   // the game may be writing
                    g_xctx->CopyResource(g_last[e], g_eye[e].x);
                    XrEyeView sv[2];
                    g_last_has_view[e] = stereo_views_for_submit(sv);   // under the mutex: matches the picture
                    if (g_last_has_view[e]) g_last_view[e] = sv[e];
                    g_last_ok[e] = true;
                    g_eye[e].xkm->ReleaseSync(0);
                }
                if (!g_last_ok[e]) continue;
                if (g_last_has_view[e]) xr_set_submit_view(e, g_last_view[e]);
                xr_submit_eye(e, g_xctx, g_last[e]);
            }
        if (++n % kLogEveryXrFrames == 0)
            hrvr_log("XR frame %u, game frame %u (%u game frames skipped a busy eye): head L(%.3f %.3f %.3f) q(%.3f %.3f %.3f %.3f)",
                     n, g_frames, g_skipped, v[0].pos[0], v[0].pos[1], v[0].pos[2], v[0].quat[0], v[0].quat[1], v[0].quat[2], v[0].quat[3]);
    } else if (!xr_running()) {
        Sleep(kIdleSleepMs);
    }
    xr_end_frame();
}

struct StartArgs { int w, h; DXGI_FORMAT f; };
static DWORD WINAPI xr_thread(void* p) {
    StartArgs* a = (StartArgs*)p;
    if (!xr_start(&g_xdev, a->w, a->h, a->f)) { hrvr_log("VR start FAILED (flat only from here)"); return 0; }
    g_xdev->GetImmediateContext(&g_xctx);
    if (!make_shared(a->w, a->h, a->f)) { hrvr_log("VR off: no shared eye textures"); return 0; }
    hrvr_log("VR start: ok (XR thread %lu, own device)", GetCurrentThreadId());
    InterlockedExchange(&g_ready, 1);
    for (;;) xr_one_frame();
}

void hrvr_on_present(IDXGISwapChain* sc) {
    g_frames++;
    if (!g_tried) {
        g_tried = true;
        if (!cfg_int("vr", 1)) return;
        InitializeCriticalSection(&g_view_cs);
        if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&g_gdev)) || !g_gdev) { hrvr_log("no D3D11 device"); return; }
        g_gdev->GetImmediateContext(&g_gctx);
        DXGI_SWAP_CHAIN_DESC d; sc->GetDesc(&d);
        static StartArgs a; a.w = d.BufferDesc.Width; a.h = d.BufferDesc.Height; a.f = d.BufferDesc.Format;
        CloseHandle(CreateThread(NULL, 0, xr_thread, &a, 0, NULL));
    }
    if (!g_ready) return;
    // Stereo: the eyes were already captured inside the render (stereo_capture_eye). Otherwise (no pose yet, stereo
    // off, a loading screen) the game's finished picture goes to both eyes.
    if (stereo_took_frame()) return;
    ID3D11Texture2D* bb = NULL;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb)) || !bb) return;
    // The backbuffer can change size later (vid_restart after a window resize): copy the overlapping part only.
    D3D11_TEXTURE2D_DESC sd, dd; bb->GetDesc(&sd); g_eye[0].g->GetDesc(&dd);
    D3D11_BOX box = { 0, 0, 0, sd.Width < dd.Width ? sd.Width : dd.Width, sd.Height < dd.Height ? sd.Height : dd.Height, 1 };
    for (int e = 0; e < 2; e++) {
        if (g_eye[e].gkm->AcquireSync(0, 0) != S_OK) { g_skipped++; continue; }   // never make the game wait
        g_gctx->CopySubresourceRegion(g_eye[e].g, 0, 0, 0, 0, bb, 0, &box);
        g_eye[e].gkm->ReleaseSync(0);
    }
    bb->Release();
    InterlockedExchange(&g_have_picture, 1);
}
