"""Post key presses straight to the game window (WM_KEYDOWN/WM_KEYUP), no focus needed, and measure that window.

Why: Menu-o-matiC's focus step hangs while the OpenXR Simulator's preview window (on the mod's XR thread) is in
front, and a frozen earlier copy of the game can still own a window with the same title. This always picks the
"Hog Class" window of the NEWEST RESPONDING hr.x64.exe process (frozen copies do not respond).

    python postkey.py keys enter up up enter      (enter esc up down left right space tab, or one letter)
    python postkey.py size                        client size of the newest game window
    python postkey.py pid                         the newest game process id
"""
import ctypes, ctypes.wintypes as w, subprocess, sys, time

ctypes.windll.shcore.SetProcessDpiAwareness(2)
u = ctypes.windll.user32
PS_TIMEOUT_S = 20      # longest wait for PowerShell to name the newest game process
KEY_HOLD_S = 0.05      # time between key down and key up
BETWEEN_KEYS_S = 0.4   # menus need a moment between presses
KEYUP_FLAGS = 0xC0     # WM_KEYUP lParam bits 30-31: key was down, is being released
WM_KEYDOWN, WM_KEYUP = 0x100, 0x101
VK = {"enter": 0x0D, "esc": 0x1B, "up": 0x26, "down": 0x28, "left": 0x25, "right": 0x27, "space": 0x20, "tab": 0x09}


def newest_pid():
    out = subprocess.run(["powershell", "-NoProfile", "-Command",
                          "(Get-Process hr.x64 -ErrorAction SilentlyContinue | Where-Object Responding | Sort-Object StartTime | Select-Object -Last 1).Id"],
                         capture_output=True, text=True, timeout=PS_TIMEOUT_S).stdout.strip()
    return int(out) if out else 0


def window_of(pid, cls_name):
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, w.HWND, w.LPARAM)
    def cb(h, _):
        p = w.DWORD(); u.GetWindowThreadProcessId(h, ctypes.byref(p))
        cls = ctypes.create_unicode_buffer(64); u.GetClassNameW(h, cls, 64)
        if p.value == pid and cls.value == cls_name:
            found.append(h)
        return True
    u.EnumWindows(cb, 0)
    return found[0] if found else 0


PW_RENDERFULLCONTENT = 2   # PrintWindow flag: ask DWM for the composed picture (works for D3D windows on Windows 10)


def print_window(h, width, height):
    """The window's own picture through PrintWindow, so another window on top of it does not matter."""
    from PIL import Image
    g = ctypes.windll.gdi32
    hdc = u.GetWindowDC(h); mdc = g.CreateCompatibleDC(hdc); bmp = g.CreateCompatibleBitmap(hdc, width, height)
    g.SelectObject(mdc, bmp)
    ok = u.PrintWindow(h, mdc, PW_RENDERFULLCONTENT)
    buf = ctypes.create_string_buffer(width * height * 4)
    class BIH(ctypes.Structure):
        _fields_ = [("biSize", w.DWORD), ("biWidth", w.LONG), ("biHeight", w.LONG), ("biPlanes", w.WORD),
                    ("biBitCount", w.WORD), ("biCompression", w.DWORD), ("biSizeImage", w.DWORD),
                    ("biXPelsPerMeter", w.LONG), ("biYPelsPerMeter", w.LONG), ("biClrUsed", w.DWORD), ("biClrImportant", w.DWORD)]
    bi = BIH(ctypes.sizeof(BIH), width, -height, 1, 32, 0, 0, 0, 0, 0, 0)
    g.GetDIBits(mdc, bmp, 0, height, buf, ctypes.byref(bi), 0)
    g.DeleteObject(bmp); g.DeleteDC(mdc); u.ReleaseDC(h, hdc)
    return Image.frombuffer("RGB", (width, height), buf, "raw", "BGRX", 0, 1) if ok else None


def game_window(pid):
    return window_of(pid, "Hog Class")


def main():
    pid = newest_pid()
    hwnd = game_window(pid) if pid else 0
    if not hwnd:
        sys.exit("no game window")
    cmd = sys.argv[1] if len(sys.argv) > 1 else "keys"
    if cmd == "pid":
        print(pid); return
    if cmd in ("shot", "gameshot"):   # shot OUT.png: the simulator preview; gameshot OUT.png: the game window
        from PIL import ImageGrab
        h = window_of(pid, "OpenXR Simulator") if cmd == "shot" else hwnd
        r = w.RECT(); u.GetWindowRect(h, ctypes.byref(r))
        img = print_window(h, r.right - r.left, r.bottom - r.top)   # the window's own picture, even when covered
        if img is None:
            img = ImageGrab.grab(bbox=(r.left, r.top, r.right, r.bottom))   # fallback: whatever is on screen there
        img.save(sys.argv[2])
        print("saved", sys.argv[2]); return
    if cmd == "size":
        r = w.RECT(); u.GetClientRect(hwnd, ctypes.byref(r)); print(f"pid {pid} client {r.right}x{r.bottom}"); return
    for k in sys.argv[2:]:
        vk = VK.get(k.lower(), ord(k.upper()) if len(k) == 1 else None)
        if vk is None:
            sys.exit("unknown key " + k)
        sc = u.MapVirtualKeyW(vk, 0)
        u.PostMessageW(hwnd, WM_KEYDOWN, vk, 1 | (sc << 16))
        time.sleep(KEY_HOLD_S)
        u.PostMessageW(hwnd, WM_KEYUP, vk, 1 | (sc << 16) | (KEYUP_FLAGS << 24))
        time.sleep(BETWEEN_KEYS_S)
        print("posted", k)


if __name__ == "__main__":
    main()
