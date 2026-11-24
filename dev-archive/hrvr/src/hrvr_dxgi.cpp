// hrvr_dxgi.cpp: our CreateDXGIFactory* exports (build.sh points the .def at them), the factory's
// CreateSwapChain hook and the swapchain's Present hook. Vtable patches: every object of that class shares them.
#include "hrvr.h"
#include <dxgi1_2.h>

static HMODULE real_dxgi() {
    static HMODULE h = NULL;
    if (!h) {
        char p[MAX_PATH]; GetSystemDirectoryA(p, MAX_PATH); lstrcatA(p, "\\dxgi.dll");
        h = LoadLibraryA(p);
    }
    return h;
}

static void* patch_vtable(void* obj, int index, void* fn) {
    void** vt = *(void***)obj;
    void* old = vt[index];
    if (old == fn) return NULL;               // already ours
    DWORD prot; VirtualProtect(&vt[index], sizeof(void*), PAGE_READWRITE, &prot);
    vt[index] = fn;
    VirtualProtect(&vt[index], sizeof(void*), prot, &prot);
    return old;
}

// ---- swapchain ----
typedef HRESULT (STDMETHODCALLTYPE *PresentFn)(IDXGISwapChain*, UINT, UINT);
static PresentFn o_Present = NULL;
// The game's own swapchain: the first one made. The OpenXR Simulator makes its preview window's swapchain in
// this same process, through the same (hooked) factory, and shares the vtable: its Present must pass straight
// through, or the VR frame runs inside the runtime's own Present and the game hangs (seen 2026-11-24, build 2).
static IDXGISwapChain* g_game_sc = NULL;
static HRESULT STDMETHODCALLTYPE hk_Present(IDXGISwapChain* sc, UINT sync, UINT flags) {
    if (sc != g_game_sc) return o_Present(sc, sync, flags);
    static bool said = false;
    if (!said) { said = true; hrvr_log("first Present (sync %u flags %u)", sync, flags); }
    hrvr_on_present(sc);
    return o_Present(sc, sync, flags);
}

// ResizeTarget (slot 14) resizes the WINDOW to a display mode. Suspected of undoing the forced window size.
typedef HRESULT (STDMETHODCALLTYPE *ResizeTargetFn)(IDXGISwapChain*, const DXGI_MODE_DESC*);
static ResizeTargetFn o_ResizeTarget = NULL;
static HRESULT STDMETHODCALLTYPE hk_ResizeTarget(IDXGISwapChain* sc, const DXGI_MODE_DESC* m) {
    if (sc != g_game_sc || !m) return o_ResizeTarget(sc, m);
    DXGI_MODE_DESC d = *m;
    int w = cfg_int("window_w", 0), h = cfg_int("window_h", 0);
    BOOL fs = FALSE; sc->GetFullscreenState(&fs, NULL);
    if (w > 0 && h > 0 && !fs) { d.Width = w; d.Height = h; }
    hrvr_log("ResizeTarget %ux%u -> %ux%u (fullscreen %d)", m->Width, m->Height, d.Width, d.Height, fs);
    return o_ResizeTarget(sc, &d);
}

static void hook_swapchain(IDXGISwapChain* sc) {
    if (!g_game_sc) { g_game_sc = sc; hrvr_log("game swapchain %p", (void*)sc); }
    else { hrvr_log("another swapchain %p (not the game's; passed through)", (void*)sc); }
    void* old = patch_vtable(sc, 8, (void*)hk_Present);
    if (old) { o_Present = (PresentFn)old; hrvr_log("Present hooked (vtable slot 8)"); }
    old = patch_vtable(sc, 14, (void*)hk_ResizeTarget);
    if (old) o_ResizeTarget = (ResizeTargetFn)old;
    DXGI_SWAP_CHAIN_DESC d; sc->GetDesc(&d);
    hrvr_log("swapchain %ux%u format %d buffers %u windowed %d swapeffect %d", d.BufferDesc.Width, d.BufferDesc.Height,
             d.BufferDesc.Format, d.BufferCount, d.Windowed, d.SwapEffect);
}

// ---- factory ----
typedef HRESULT (STDMETHODCALLTYPE *CreateSCFn)(IDXGIFactory*, IUnknown*, DXGI_SWAP_CHAIN_DESC*, IDXGISwapChain**);
static CreateSCFn o_CreateSwapChain = NULL;
static HRESULT STDMETHODCALLTYPE hk_CreateSwapChain(IDXGIFactory* f, IUnknown* dev, DXGI_SWAP_CHAIN_DESC* d, IDXGISwapChain** out) {
    HRESULT hr = o_CreateSwapChain(f, dev, d, out);
    hrvr_log("CreateSwapChain -> 0x%08lx", hr);
    if (SUCCEEDED(hr) && out && *out) hook_swapchain(*out);
    return hr;
}

typedef HRESULT (STDMETHODCALLTYPE *CreateSCHwndFn)(IDXGIFactory2*, IUnknown*, HWND, const DXGI_SWAP_CHAIN_DESC1*,
                                                    const DXGI_SWAP_CHAIN_FULLSCREEN_DESC*, IDXGIOutput*, IDXGISwapChain1**);
static CreateSCHwndFn o_CreateSCHwnd = NULL;
static HRESULT STDMETHODCALLTYPE hk_CreateSCHwnd(IDXGIFactory2* f, IUnknown* dev, HWND w, const DXGI_SWAP_CHAIN_DESC1* d,
                                                 const DXGI_SWAP_CHAIN_FULLSCREEN_DESC* fs, IDXGIOutput* o, IDXGISwapChain1** out) {
    HRESULT hr = o_CreateSCHwnd(f, dev, w, d, fs, o, out);
    hrvr_log("CreateSwapChainForHwnd -> 0x%08lx", hr);
    if (SUCCEEDED(hr) && out && *out) hook_swapchain(*out);
    return hr;
}

static void hook_factory(IUnknown* unk) {
    IDXGIFactory* f = NULL;
    if (FAILED(unk->QueryInterface(__uuidof(IDXGIFactory), (void**)&f)) || !f) return;
    void* old = patch_vtable(f, 10, (void*)hk_CreateSwapChain);
    if (old) { o_CreateSwapChain = (CreateSCFn)old; hrvr_log("factory CreateSwapChain hooked"); }
    IDXGIFactory2* f2 = NULL;
    if (SUCCEEDED(unk->QueryInterface(__uuidof(IDXGIFactory2), (void**)&f2)) && f2) {
        old = patch_vtable(f2, 15, (void*)hk_CreateSCHwnd);
        if (old) { o_CreateSCHwnd = (CreateSCHwndFn)old; hrvr_log("factory CreateSwapChainForHwnd hooked"); }
        f2->Release();
    }
    f->Release();
}

typedef HRESULT (WINAPI *CreateFactoryFn)(REFIID, void**);
typedef HRESULT (WINAPI *CreateFactory2Fn)(UINT, REFIID, void**);

extern "C" HRESULT WINAPI hrvr_CreateDXGIFactory(REFIID riid, void** out) {
    CreateFactoryFn f = (CreateFactoryFn)GetProcAddress(real_dxgi(), "CreateDXGIFactory");
    HRESULT hr = f ? f(riid, out) : E_FAIL;
    if (SUCCEEDED(hr) && out && *out) hook_factory((IUnknown*)*out);
    return hr;
}
extern "C" HRESULT WINAPI hrvr_CreateDXGIFactory1(REFIID riid, void** out) {
    CreateFactoryFn f = (CreateFactoryFn)GetProcAddress(real_dxgi(), "CreateDXGIFactory1");
    HRESULT hr = f ? f(riid, out) : E_FAIL;
    hrvr_log("CreateDXGIFactory1 -> 0x%08lx", hr);
    if (SUCCEEDED(hr) && out && *out) hook_factory((IUnknown*)*out);
    return hr;
}
extern "C" HRESULT WINAPI hrvr_CreateDXGIFactory2(UINT flags, REFIID riid, void** out) {
    CreateFactory2Fn f = (CreateFactory2Fn)GetProcAddress(real_dxgi(), "CreateDXGIFactory2");
    HRESULT hr = f ? f(flags, riid, out) : E_FAIL;
    if (SUCCEEDED(hr) && out && *out) hook_factory((IUnknown*)*out);
    return hr;
}
