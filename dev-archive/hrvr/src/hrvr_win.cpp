// hrvr_win.cpp: the game window's size. Redux makes its window nearly as big as the screen whatever the profile's
// r_win_width/height say (measured 2026-11-24: 1920x1044 client with the config at 1280x720, DPI-aware or not).
// We patch the game's own imports of CreateWindowExA and SetWindowPos (its import table, not the system DLLs):
// both are logged, and with window_w/window_h in hrvr.ini the main window's client area is forced to that size.
#include "hrvr.h"

static const int kLogFirstCalls = 20;   // log only the first calls of each hooked window function

static int g_w = 0, g_h = 0;

static bool patch_import(const char* dll, const char* fn, void* mine, void** orig) {
    HMODULE exe = GetModuleHandleA(NULL);
    BYTE* base = (BYTE*)exe;
    IMAGE_NT_HEADERS* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (IMAGE_IMPORT_DESCRIPTOR* d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dd.VirtualAddress); d->Name; d++) {
        if (lstrcmpiA((char*)(base + d->Name), dll)) continue;
        IMAGE_THUNK_DATA* names = (IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk);
        IMAGE_THUNK_DATA* addrs = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, addrs++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME* ibn = (IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData);
            if (lstrcmpA((char*)ibn->Name, fn)) continue;
            DWORD prot;
            VirtualProtect(&addrs->u1.Function, sizeof(void*), PAGE_READWRITE, &prot);
            *orig = (void*)addrs->u1.Function;
            addrs->u1.Function = (ULONG_PTR)mine;
            VirtualProtect(&addrs->u1.Function, sizeof(void*), prot, &prot);
            return true;
        }
    }
    return false;
}

static void client_to_window(DWORD style, DWORD ex, int* w, int* h) {
    RECT r = { 0, 0, g_w, g_h };
    AdjustWindowRectEx(&r, style, FALSE, ex);
    *w = r.right - r.left; *h = r.bottom - r.top;
}

typedef HWND (WINAPI *CreateWindowExAFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
static CreateWindowExAFn o_CreateWindowExA = NULL;
static HWND g_main = NULL;
static HWND WINAPI hk_CreateWindowExA(DWORD ex, LPCSTR cls, LPCSTR name, DWORD style, int x, int y, int w, int h,
                                      HWND parent, HMENU menu, HINSTANCE inst, LPVOID param) {
    int w0 = w, h0 = h;
    bool top = !parent && !(style & WS_CHILD);
    if (top && g_w > 0 && g_h > 0) client_to_window(style, ex, &w, &h);
    HWND hw = o_CreateWindowExA(ex, cls, name, style, x, y, w, h, parent, menu, inst, param);
    hrvr_log("CreateWindowExA '%s' style 0x%08lx at %d,%d size %dx%d -> %dx%d (%p)", name ? name : "", style, x, y, w0, h0, w, h, (void*)hw);
    if (top && !g_main) g_main = hw;
    return hw;
}

typedef BOOL (WINAPI *SetWindowPosFn)(HWND, HWND, int, int, int, int, UINT);
static SetWindowPosFn o_SetWindowPos = NULL;
static BOOL WINAPI hk_SetWindowPos(HWND hw, HWND after, int x, int y, int w, int h, UINT flags) {
    int w0 = w, h0 = h;
    if (hw == g_main && g_w > 0 && g_h > 0 && !(flags & SWP_NOSIZE))
        client_to_window((DWORD)GetWindowLongA(hw, GWL_STYLE), (DWORD)GetWindowLongA(hw, GWL_EXSTYLE), &w, &h);
    static int said = 0;
    if (said++ < kLogFirstCalls) hrvr_log("SetWindowPos %p at %d,%d size %dx%d -> %dx%d flags 0x%x", (void*)hw, x, y, w0, h0, w, h, flags);
    return o_SetWindowPos(hw, after, x, y, w, h, flags);
}

// The game maximises its window with ShowWindow (1920x1044 client = the screen minus the taskbar, 2026-11-24, b010).
typedef BOOL (WINAPI *ShowWindowFn)(HWND, int);
static ShowWindowFn o_ShowWindow = NULL;
static BOOL WINAPI hk_ShowWindow(HWND hw, int cmd) {
    int cmd0 = cmd;
    if (hw == g_main && g_w > 0 && g_h > 0 && cmd == SW_SHOWMAXIMIZED) cmd = SW_SHOWNORMAL;
    static int said = 0;
    if (said++ < kLogFirstCalls) hrvr_log("ShowWindow %p cmd %d -> %d", (void*)hw, cmd0, cmd);
    return o_ShowWindow(hw, cmd);
}

void hrvr_window_install() {
    patch_import("USER32.dll", "ShowWindow", (void*)hk_ShowWindow, (void**)&o_ShowWindow);
    g_w = cfg_int("window_w", 0); g_h = cfg_int("window_h", 0);
    bool a = patch_import("USER32.dll", "CreateWindowExA", (void*)hk_CreateWindowExA, (void**)&o_CreateWindowExA);
    bool b = patch_import("USER32.dll", "SetWindowPos", (void*)hk_SetWindowPos, (void**)&o_SetWindowPos);
    hrvr_log("window hooks: CreateWindowExA %s, SetWindowPos %s; forced client %dx%d", a ? "ok" : "MISSING", b ? "ok" : "MISSING", g_w, g_h);
}
