// hrvr_xr.cpp: the OpenXR session on a D3D11 device of our own (see hrvr_frame.cpp): one swapchain per eye,
// one projection layer per frame. The loader is hrvr\openxr_loader.dll, loaded at run time.
#include "hrvr.h"
#define XR_USE_GRAPHICS_API_D3D11
#define XR_USE_PLATFORM_WIN32
#define XR_NO_PROTOTYPES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <ctype.h>
#include "begone/jitterlog.h"

#define XRF(name) static PFN_##name name = NULL
XRF(xrGetInstanceProcAddr); XRF(xrCreateInstance); XRF(xrDestroyInstance); XRF(xrGetSystem);
XRF(xrGetD3D11GraphicsRequirementsKHR); XRF(xrCreateSession); XRF(xrDestroySession); XRF(xrBeginSession);
XRF(xrEndSession); XRF(xrPollEvent); XRF(xrCreateReferenceSpace); XRF(xrEnumerateViewConfigurationViews);
XRF(xrEnumerateSwapchainFormats); XRF(xrCreateSwapchain); XRF(xrEnumerateSwapchainImages);
XRF(xrAcquireSwapchainImage); XRF(xrWaitSwapchainImage); XRF(xrReleaseSwapchainImage); XRF(xrWaitFrame);
XRF(xrBeginFrame); XRF(xrEndFrame); XRF(xrLocateViews); XRF(xrGetInstanceProperties); XRF(xrResultToString);

static XrInstance g_inst = XR_NULL_HANDLE;
static XrSystemId g_sys = XR_NULL_SYSTEM_ID;
static XrSession g_sess = XR_NULL_HANDLE;
static XrSpace g_space = XR_NULL_HANDLE;
static XrSessionState g_state = XR_SESSION_STATE_UNKNOWN;
static bool g_running = false;
struct Eye { XrSwapchain sc; ID3D11Texture2D* img[8]; uint32_t n; int w, h; };
static Eye g_eye[2];
static XrFrameState g_fs;
static XrView g_views[2];
static XrView g_submit[2];          // what each eye's picture was rendered with (stereo), else the located view
static bool g_submit_set[2];
static bool g_in_frame = false, g_render = false;
static bool g_submitted[2];
static int g_dbg = 0;   // step lines for the first frames, to see which call blocks
#define STEP(x) do { if (g_dbg < 12) hrvr_log("frame %d: %s", g_dbg, x); } while (0)

static bool ok(XrResult r, const char* what) {
    if (XR_SUCCEEDED(r)) return true;
    char s[XR_MAX_RESULT_STRING_SIZE] = "?";
    if (xrResultToString && g_inst) xrResultToString(g_inst, r, s);
    hrvr_log("OpenXR %s failed: %d %s", what, (int)r, s);
    return false;
}

#define LOADF(name) xrGetInstanceProcAddr(g_inst, #name, (PFN_xrVoidFunction*)&name)

static bool load_loader() {
    char p[MAX_PATH]; wsprintfA(p, "%s\\openxr_loader.dll", hrvr_dir());
    HMODULE h = LoadLibraryA(p);
    if (!h) { hrvr_log("could not load %s (error %lu)", p, GetLastError()); return false; }
    xrGetInstanceProcAddr = (PFN_xrGetInstanceProcAddr)GetProcAddress(h, "xrGetInstanceProcAddr");
    if (!xrGetInstanceProcAddr) return false;
    LOADF(xrCreateInstance);
    return xrCreateInstance != NULL;
}

static DXGI_FORMAT pick_format(DXGI_FORMAT want) {
    int64_t f[64]; uint32_t n = 0;
    xrEnumerateSwapchainFormats(g_sess, 64, &n, f);
    // The eye pictures are copied in, so the swapchain must be in the same format family as the game's picture.
    DXGI_FORMAT twins[2] = { want, want };
    if (want == DXGI_FORMAT_R8G8B8A8_UNORM) twins[1] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    if (want == DXGI_FORMAT_B8G8R8A8_UNORM) twins[1] = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    if (want == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) twins[1] = DXGI_FORMAT_R8G8B8A8_UNORM;
    if (want == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) twins[1] = DXGI_FORMAT_B8G8R8A8_UNORM;
    for (int t = 0; t < 2; t++) for (uint32_t i = 0; i < n; i++) if (f[i] == twins[t]) return twins[t];
    hrvr_log("no swapchain format matches the game's format %d (runtime offers %u formats)", want, n);
    return DXGI_FORMAT_UNKNOWN;
}

// A D3D11 device of our own, on the adapter the runtime asks for. The game's device is never given to the runtime:
// the OpenXR Simulator composites with the app device's immediate context, which from our thread ran into the
// game's frame and crashed it (2026-11-24, build 7).
static ID3D11Device* make_device(LUID want) {
    IDXGIFactory1* f = NULL;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), (void**)&f)) || !f) return NULL;
    IDXGIAdapter1* ad = NULL; ID3D11Device* dev = NULL;
    for (UINT i = 0; f->EnumAdapters1(i, &ad) != DXGI_ERROR_NOT_FOUND; i++) {
        DXGI_ADAPTER_DESC1 d; ad->GetDesc1(&d);
        if (d.AdapterLuid.LowPart == want.LowPart && d.AdapterLuid.HighPart == want.HighPart) {
            D3D_FEATURE_LEVEL fl = D3D_FEATURE_LEVEL_11_0;
            HRESULT hr = D3D11CreateDevice(ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl, 1, D3D11_SDK_VERSION, &dev, NULL, NULL);
            hrvr_log("our D3D11 device on adapter %u: 0x%08lx", i, hr);
            ad->Release();
            break;
        }
        ad->Release();
    }
    f->Release();
    return dev;
}

bool xr_start(ID3D11Device** out_dev, int eye_w, int eye_h, DXGI_FORMAT fmt) {
    ID3D11Device* dev = NULL;
    if (g_sess) return true;
    if (!load_loader()) return false;
    const char* ext[] = { XR_KHR_D3D11_ENABLE_EXTENSION_NAME };
    XrInstanceCreateInfo ci = { XR_TYPE_INSTANCE_CREATE_INFO };
    lstrcpyA(ci.applicationInfo.applicationName, "Hard Reset Redux VR (hrvr)");
    lstrcpyA(ci.applicationInfo.engineName, "Road Hog");
    ci.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    ci.enabledExtensionCount = 1; ci.enabledExtensionNames = ext;
    if (!ok(xrCreateInstance(&ci, &g_inst), "xrCreateInstance")) return false;
    LOADF(xrDestroyInstance); LOADF(xrGetSystem); LOADF(xrGetD3D11GraphicsRequirementsKHR); LOADF(xrCreateSession);
    LOADF(xrDestroySession); LOADF(xrBeginSession); LOADF(xrEndSession); LOADF(xrPollEvent); LOADF(xrCreateReferenceSpace);
    LOADF(xrEnumerateViewConfigurationViews); LOADF(xrEnumerateSwapchainFormats); LOADF(xrCreateSwapchain);
    LOADF(xrEnumerateSwapchainImages); LOADF(xrAcquireSwapchainImage); LOADF(xrWaitSwapchainImage);
    LOADF(xrReleaseSwapchainImage); LOADF(xrWaitFrame); LOADF(xrBeginFrame); LOADF(xrEndFrame); LOADF(xrLocateViews);
    LOADF(xrGetInstanceProperties); LOADF(xrResultToString);
    XrInstanceProperties ip = { XR_TYPE_INSTANCE_PROPERTIES };
    xrGetInstanceProperties(g_inst, &ip);
    hrvr_log("OpenXR runtime: %s %u.%u.%u", ip.runtimeName, XR_VERSION_MAJOR(ip.runtimeVersion),
             XR_VERSION_MINOR(ip.runtimeVersion), XR_VERSION_PATCH(ip.runtimeVersion));
    {   // jitter recorder: "openxr-<runtime name>", spaces as dashes ("sim" in it marks the simulator)
        char rn[96] = "openxr-"; size_t k = 7;
        for (const char* c = ip.runtimeName; *c && k < sizeof rn - 1; c++) rn[k++] = (*c == ' ') ? '-' : (char)tolower((unsigned char)*c);
        rn[k] = 0;
        jl_init("hard-reset-vr", rn);
    }
    XrSystemGetInfo sg = { XR_TYPE_SYSTEM_GET_INFO }; sg.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!ok(xrGetSystem(g_inst, &sg, &g_sys), "xrGetSystem")) return false;
    XrGraphicsRequirementsD3D11KHR req = { XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR };
    if (!ok(xrGetD3D11GraphicsRequirementsKHR(g_inst, g_sys, &req), "graphics requirements")) return false;
    dev = make_device(req.adapterLuid);
    if (!dev) { hrvr_log("no D3D11 device on the runtime's adapter"); return false; }
    *out_dev = dev;
    XrGraphicsBindingD3D11KHR gb = { XR_TYPE_GRAPHICS_BINDING_D3D11_KHR }; gb.device = dev;
    XrSessionCreateInfo sc = { XR_TYPE_SESSION_CREATE_INFO }; sc.next = &gb; sc.systemId = g_sys;
    if (!ok(xrCreateSession(g_inst, &sc, &g_sess), "xrCreateSession")) return false;
    XrReferenceSpaceCreateInfo rs = { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
    rs.referenceSpaceType = cfg_int("stage_space", 0) ? XR_REFERENCE_SPACE_TYPE_STAGE : XR_REFERENCE_SPACE_TYPE_LOCAL;
    rs.poseInReferenceSpace.orientation.w = 1;
    if (!ok(xrCreateReferenceSpace(g_sess, &rs, &g_space), "reference space")) return false;
    XrViewConfigurationView vv[2] = { { XR_TYPE_VIEW_CONFIGURATION_VIEW }, { XR_TYPE_VIEW_CONFIGURATION_VIEW } };
    uint32_t nv = 0;
    xrEnumerateViewConfigurationViews(g_inst, g_sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &nv, vv);
    hrvr_log("runtime recommends %ux%u per eye; using %dx%d", vv[0].recommendedImageRectWidth,
             vv[0].recommendedImageRectHeight, eye_w, eye_h);
    DXGI_FORMAT f = pick_format(fmt);
    if (f == DXGI_FORMAT_UNKNOWN) return false;
    for (int e = 0; e < 2; e++) {
        XrSwapchainCreateInfo ci2 = { XR_TYPE_SWAPCHAIN_CREATE_INFO };
        ci2.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
        ci2.format = f; ci2.sampleCount = 1; ci2.width = eye_w; ci2.height = eye_h;
        ci2.faceCount = 1; ci2.arraySize = 1; ci2.mipCount = 1;
        if (!ok(xrCreateSwapchain(g_sess, &ci2, &g_eye[e].sc), "xrCreateSwapchain")) return false;
        XrSwapchainImageD3D11KHR im[8];
        for (int i = 0; i < 8; i++) { im[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR; im[i].next = NULL; }
        xrEnumerateSwapchainImages(g_eye[e].sc, 8, &g_eye[e].n, (XrSwapchainImageBaseHeader*)im);
        for (uint32_t i = 0; i < g_eye[e].n; i++) g_eye[e].img[i] = im[i].texture;
        g_eye[e].w = eye_w; g_eye[e].h = eye_h;
    }
    hrvr_log("OpenXR session ready: format %d, %u images per eye", f, g_eye[0].n);
    return true;
}

static void poll() {
    XrEventDataBuffer ev = { XR_TYPE_EVENT_DATA_BUFFER };
    while (xrPollEvent(g_inst, &ev) == XR_SUCCESS) {
        if (ev.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            g_state = ((XrEventDataSessionStateChanged*)&ev)->state;
            hrvr_log("session state -> %d", (int)g_state);
            if (g_state == XR_SESSION_STATE_READY) {
                XrSessionBeginInfo bi = { XR_TYPE_SESSION_BEGIN_INFO };
                bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                g_running = ok(xrBeginSession(g_sess, &bi), "xrBeginSession");
                if (g_running) jl_vr_on();
            } else if (g_state == XR_SESSION_STATE_STOPPING) {
                jl_vr_off();
                xrEndSession(g_sess); g_running = false;
            }
        }
        ev = { XR_TYPE_EVENT_DATA_BUFFER };
    }
}

bool xr_running() { return g_sess && g_running; }

bool xr_begin_frame(XrEyeView out[2]) {
    g_in_frame = g_render = false;
    if (!g_sess) return false;
    poll();
    if (!g_running) return false;
    g_fs = { XR_TYPE_FRAME_STATE };
    XrFrameWaitInfo wi = { XR_TYPE_FRAME_WAIT_INFO };
    STEP("xrWaitFrame ...");
    if (!ok(xrWaitFrame(g_sess, &wi, &g_fs), "xrWaitFrame")) return false;
    STEP("xrBeginFrame ...");
    XrFrameBeginInfo bi = { XR_TYPE_FRAME_BEGIN_INFO };
    if (!ok(xrBeginFrame(g_sess, &bi), "xrBeginFrame")) return false;
    g_in_frame = true;
    g_submitted[0] = g_submitted[1] = false;
    if (!g_fs.shouldRender) return false;
    XrViewLocateInfo li = { XR_TYPE_VIEW_LOCATE_INFO };
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = g_fs.predictedDisplayTime; li.space = g_space;
    XrViewState vs = { XR_TYPE_VIEW_STATE };
    g_views[0] = { XR_TYPE_VIEW }; g_views[1] = { XR_TYPE_VIEW };
    uint32_t n = 0;
    if (!ok(xrLocateViews(g_sess, &li, &vs, 2, &n, g_views), "xrLocateViews") || n != 2) return false;
    for (int e = 0; e < 2; e++) {
        const XrPosef& p = g_views[e].pose;
        out[e].pos[0] = p.position.x; out[e].pos[1] = p.position.y; out[e].pos[2] = p.position.z;
        out[e].quat[0] = p.orientation.x; out[e].quat[1] = p.orientation.y;
        out[e].quat[2] = p.orientation.z; out[e].quat[3] = p.orientation.w;
        out[e].fov[0] = g_views[e].fov.angleLeft; out[e].fov[1] = g_views[e].fov.angleRight;
        out[e].fov[2] = g_views[e].fov.angleUp;   out[e].fov[3] = g_views[e].fov.angleDown;
    }
    {   // jitter recorder: the pose READ from the runtime (left eye orientation, eye midpoint)
        const XrPosef& a = g_views[0].pose; const XrPosef& b = g_views[1].pose;
        jl_pose_q(a.orientation.x, a.orientation.y, a.orientation.z, a.orientation.w,
                  0.5f * (a.position.x + b.position.x), 0.5f * (a.position.y + b.position.y), 0.5f * (a.position.z + b.position.z));
    }
    g_render = true;
    return true;
}

void xr_submit_eye(int eye, ID3D11DeviceContext* ctx, ID3D11Texture2D* src) {
    if (!g_render || eye < 0 || eye > 1 || !src) return;
    Eye& E = g_eye[eye];
    uint32_t idx = 0;
    XrSwapchainImageAcquireInfo ai = { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
    STEP("acquire ...");
    if (!ok(xrAcquireSwapchainImage(E.sc, &ai, &idx), "acquire")) return;
    STEP("wait image ...");
    XrSwapchainImageWaitInfo wi = { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO }; wi.timeout = XR_INFINITE_DURATION;
    xrWaitSwapchainImage(E.sc, &wi);
    D3D11_TEXTURE2D_DESC d; src->GetDesc(&d);
    D3D11_BOX box = { 0, 0, 0, (UINT)((int)d.Width < E.w ? (int)d.Width : E.w), (UINT)((int)d.Height < E.h ? (int)d.Height : E.h), 1 };
    ctx->CopySubresourceRegion(E.img[idx], 0, 0, 0, 0, src, 0, &box);
    XrSwapchainImageReleaseInfo ri = { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
    xrReleaseSwapchainImage(E.sc, &ri);
    g_submitted[eye] = true;
}

void xr_end_frame() {
    if (!g_in_frame) return;
    g_in_frame = false;
    XrCompositionLayerProjectionView pv[2];
    XrCompositionLayerProjection layer = { XR_TYPE_COMPOSITION_LAYER_PROJECTION };
    const XrCompositionLayerBaseHeader* layers[1] = { (XrCompositionLayerBaseHeader*)&layer };
    XrFrameEndInfo ei = { XR_TYPE_FRAME_END_INFO };
    ei.displayTime = g_fs.predictedDisplayTime;
    ei.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    if (g_render && g_submitted[0] && g_submitted[1]) {
        for (int e = 0; e < 2; e++) {
            pv[e] = { XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW };
            const XrView& sv = g_submit_set[e] ? g_submit[e] : g_views[e];
            pv[e].pose = sv.pose; pv[e].fov = sv.fov;
            pv[e].subImage.swapchain = g_eye[e].sc;
            pv[e].subImage.imageRect.extent = { g_eye[e].w, g_eye[e].h };
        }
        layer.space = g_space; layer.viewCount = 2; layer.views = pv;
        ei.layerCount = 1; ei.layers = layers;
    }
    STEP("xrEndFrame ...");
    ok(xrEndFrame(g_sess, &ei), "xrEndFrame");
    if (ei.layerCount) jl_present();   // jitter recorder: a picture went out
    STEP("frame done");
    g_dbg++;
    g_render = false;
    g_submit_set[0] = g_submit_set[1] = false;
}

void xr_set_submit_view(int eye, const XrEyeView& v) {
    if (eye < 0 || eye > 1) return;
    XrView& o = g_submit[eye];
    o.pose.position = { v.pos[0], v.pos[1], v.pos[2] };
    o.pose.orientation = { v.quat[0], v.quat[1], v.quat[2], v.quat[3] };
    o.fov = { v.fov[0], v.fov[1], v.fov[2], v.fov[3] };
    g_submit_set[eye] = true;
}

void xr_shutdown() {
    if (g_sess) { xrDestroySession(g_sess); g_sess = XR_NULL_HANDLE; }
    if (g_inst) { xrDestroyInstance(g_inst); g_inst = XR_NULL_HANDLE; }
}
