// hrvr_main.cpp: start-up (DPI awareness), the log, and hrvr\hrvr.ini.
#include "hrvr.h"
#include <stdio.h>
#include <stdarg.h>
#define JITTERLOG_IMPLEMENTATION
#include "begone/jitterlog.h"   // BeG0nE Camera Jitter recorder (PROTOCOL 18): writes only while VR is on

static char g_dir[MAX_PATH];
static char g_ini[MAX_PATH];
static HANDLE g_log = INVALID_HANDLE_VALUE;
static CRITICAL_SECTION g_log_cs;

const char* hrvr_dir() { return g_dir; }

void hrvr_log(const char* fmt, ...) {
    if (g_log == INVALID_HANDLE_VALUE) return;
    char buf[1024];
    SYSTEMTIME t; GetLocalTime(&t);
    int n = snprintf(buf, sizeof buf, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt);
    n += vsnprintf(buf + n, sizeof buf - n - 2, fmt, a);
    va_end(a);
    if (n > (int)sizeof buf - 2) n = sizeof buf - 2;
    buf[n++] = '\r'; buf[n++] = '\n';
    EnterCriticalSection(&g_log_cs);
    DWORD w; WriteFile(g_log, buf, n, &w, NULL);
    LeaveCriticalSection(&g_log_cs);
}

int cfg_int(const char* key, int def) { return (int)GetPrivateProfileIntA("hrvr", key, def, g_ini); }
float cfg_float(const char* key, float def) {
    char b[64]; GetPrivateProfileStringA("hrvr", key, "", b, sizeof b, g_ini);
    return b[0] ? (float)atof(b) : def;
}
void cfg_str(const char* key, const char* def, char* out, int n) { GetPrivateProfileStringA("hrvr", key, def, out, n, g_ini); }

// Windows display scaling: Redux is not DPI-aware, so a 175% desktop blows its window up 1.75x and off the
// screen. Declaring the process DPI-aware before the window exists makes r_win_width/height real pixels.
static void make_dpi_aware() {
    HMODULE u = GetModuleHandleA("user32.dll");
    if (!u) u = LoadLibraryA("user32.dll");
    typedef BOOL (WINAPI *SetCtx)(HANDLE);
    SetCtx f = u ? (SetCtx)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
    BOOL ok = f ? f((HANDLE)-4 /* PER_MONITOR_AWARE_V2 */) : FALSE;
    hrvr_log("DPI awareness per-monitor v2: %s (error %lu)", ok ? "set" : "NOT set", ok ? 0 : GetLastError());
}

extern "C" void hrvr_on_attach(HINSTANCE self) {
    (void)self;
    InitializeCriticalSection(&g_log_cs);
    char exe[MAX_PATH]; GetModuleFileNameA(NULL, exe, MAX_PATH);
    char* slash = strrchr(exe, '\\'); if (slash) *slash = 0;
    snprintf(g_dir, sizeof g_dir, "%s\\hrvr", exe);
    snprintf(g_ini, sizeof g_ini, "%s\\hrvr.ini", g_dir);
    CreateDirectoryA(g_dir, NULL);
    char logp[MAX_PATH]; snprintf(logp, sizeof logp, "%s\\hrvr.log", g_dir);
    g_log = CreateFileA(logp, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    hrvr_log("=== hrvr attached, PID %lu ===", GetCurrentProcessId());
    if (cfg_int("dpi_aware", 1)) make_dpi_aware();
    hrvr_window_install();
    if (cfg_int("vr", 1) && cfg_int("stereo", 1)) stereo_install();
    // The OpenXR loader reads XR_RUNTIME_JSON when the instance is made; an ini value points one game at a
    // runtime (the OpenXR Simulator) without changing the PC-wide active runtime.
    char raw[MAX_PATH], rt[MAX_PATH]; cfg_str("runtime_json", "", raw, sizeof raw);
    ExpandEnvironmentStringsA(raw, rt, sizeof rt);   // the ini says %LOCALAPPDATA%\..., never a home-folder path
    // env=NAME=VALUE;NAME=VALUE sets variables for this process only, before the OpenXR loader starts: used to
    // switch off one implicit OpenXR layer (each names its own disable variable in its json) without touching
    // the PC-wide layer list.
    char env[1024]; cfg_str("env", "", env, sizeof env);
    for (char* tok = strtok(env, ";"); tok; tok = strtok(NULL, ";")) {
        char* eq = strchr(tok, '=');
        if (!eq) continue;
        *eq = 0; SetEnvironmentVariableA(tok, eq + 1);
        hrvr_log("env %s=%s", tok, eq + 1);
    }
    if (rt[0]) { SetEnvironmentVariableA("XR_RUNTIME_JSON", rt); hrvr_log("XR_RUNTIME_JSON set from the ini: %s", raw); }
}
