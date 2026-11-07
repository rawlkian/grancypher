"""量网页弹窗宿主窗口的实际尺寸（物理像素 + 折算 DIP）。

用法：
    python harness/tools/probe_popup_size.py            # 列出所有带 CEF 子窗口的顶层窗口
    python harness/tools/probe_popup_size.py --pid 17340
"""

import ctypes
import ctypes.wintypes
import sys

user32 = ctypes.windll.user32
shcore = ctypes.windll.shcore

try:
    ctypes.windll.kernel32.SetProcessDpiAwarenessContext(-4)
except (AttributeError, OSError):
    try:
        shcore.SetProcessDpiAwareness(2)
    except (AttributeError, OSError):
        ctypes.windll.user32.SetProcessDPIAware()

WM_GETTEXTLENGTH = 0x000E
WM_GETTEXT = 0x000D


def window_text(hwnd):
    n = user32.SendMessageW(hwnd, WM_GETTEXTLENGTH, 0, 0)
    buf = ctypes.create_unicode_buffer(n + 1)
    user32.SendMessageW(hwnd, WM_GETTEXT, n + 1, buf)
    return buf.value


def window_class(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, buf, 256)
    return buf.value


def rect(hwnd):
    r = ctypes.wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return r.left, r.top, r.right - r.left, r.bottom - r.top


def scale(hwnd):
    # DIP 换算系数 = 窗口 DPI / 96。150% 下 GetDpiForWindow 给 144，即 1.5。
    try:
        return user32.GetDpiForWindow(hwnd) / 96.0
    except OSError:
        return 1.0


def children(hwnd):
    out = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)
    def cb(child, _):
        out.append(child)
        return True

    user32.EnumChildWindows(hwnd, cb, 0)
    return out


def top_windows(pid):
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.wintypes.HWND, ctypes.wintypes.LPARAM)
    def cb(hwnd, _):
        p = ctypes.wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(p))
        if p.value == pid:
            found.append(hwnd)
        return True

    user32.EnumWindows(cb, 0)
    return found


def main():
    pid = None
    if "--pid" in sys.argv:
        pid = int(sys.argv[sys.argv.index("--pid") + 1])
    if pid is None:
        snap = ctypes.wintypes.DWORD()
        # 从 tasklist 太绕，直接扫：优先挑带 CEF 子窗口的进程
        import subprocess

        out = subprocess.run(
            ["tasklist", "/FI", "IMAGENAME eq grancypher_qt.exe", "/FO", "CSV", "/NH"],
            capture_output=True, text=True).stdout
        cands = [int(line.split('","')[1]) for line in out.splitlines() if '"' in line]
        for c in cands:
            if any(children(h) and any(window_class(x) == "Chrome_WidgetWin_1"
                                        for x in children(h))
                   for h in top_windows(c)):
                pid = c
                break
        if pid is None:
            print("没找到在跑并且带 CEF 子窗口的 grancypher_qt.exe")
            return
    print(f"pid={pid}")
    for hwnd in top_windows(pid):
        kids = children(hwnd)
        if not any(window_class(k) == "Chrome_WidgetWin_1" for k in kids):
            continue
        l, t, w, h = rect(hwnd)
        r = scale(hwnd)
        print(f"hwnd=0x{hwnd:08x} cls={window_class(hwnd)!r} title={window_text(hwnd)!r}")
        print(f"  物理 {w}x{h} @ {l},{t}   DIP {round(w / r)}x{round(h / r)}  scale={r:.2f}")
        for k in kids:
            kl, kt, kw, kh = rect(k)
            print(f"    child 0x{k:08x} {window_class(k)!r} {kw}x{kh} @ {kl},{kt}")


if __name__ == "__main__":
    main()
