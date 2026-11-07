#!/usr/bin/env python3
# 枚举某进程的所有顶层窗口，打出 class + 标题 + 几何。
# 用来判断「扩展的 popup / 侧栏是不是落在我们自己的 Qt 窗口里」，
# 还是 CEF 偷偷又开了一个 Chrome_WidgetWin（那是 chrome.sidePanel.open 的空壳）。
import sys
import ctypes
from ctypes import wintypes

user32 = ctypes.windll.user32
EnumWindows = user32.EnumWindows
EnumWindowsProc = ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)
GetWindowText = user32.GetWindowTextW
GetWindowTextLength = user32.GetWindowTextLengthW
GetClassName = user32.GetClassNameW
IsWindowVisible = user32.IsWindowVisible
GetWindowRect = user32.GetWindowRect
GetWindowThreadProcessId = user32.GetWindowThreadProcessId


def get_pid(hwnd):
    pid = wintypes.DWORD()
    GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def get_text(hwnd):
    length = GetWindowTextLength(hwnd)
    buf = ctypes.create_unicode_buffer(length + 1)
    GetWindowText(hwnd, buf, length + 1)
    return buf.value


def get_class(hwnd):
    buf = ctypes.create_unicode_buffer(256)
    GetClassName(hwnd, buf, 256)
    return buf.value


def get_rect(hwnd):
    rect = wintypes.RECT()
    GetWindowRect(hwnd, ctypes.byref(rect))
    return (rect.left, rect.top, rect.right, rect.bottom)


def main():
    target_pids = set()
    for a in sys.argv[1:]:
        try:
            target_pids.add(int(a))
        except ValueError:
            pass
    if not target_pids:
        # 默认抓 grancypher_qt.exe
        import subprocess
        out = subprocess.run(
            ["tasklist", "/FI", "IMAGENAME eq grancypher_qt.exe", "/FO", "CSV", "/NH"],
            capture_output=True, text=True).stdout
        for line in out.splitlines():
            parts = line.split('","')
            if len(parts) >= 2:
                try:
                    target_pids.add(int(parts[1].strip('"')))
                except ValueError:
                    pass

    results = []

    def callback(hwnd, lparam):
        if not IsWindowVisible(hwnd):
            return True
        pid = get_pid(hwnd)
        if target_pids and pid not in target_pids:
            return True
        cls = get_class(hwnd)
        title = get_text(hwnd)
        # 只看我们关心的：Qt 窗口（Qt6QWindowIcon / QWidgetWindow）和 Chrome 系列
        if "Qt" in cls or "Chrome" in cls or "Grancypher" in title or "侧边栏" in title:
            results.append((pid, cls, title, get_rect(hwnd)))
        return True

    EnumWindows(EnumWindowsProc(callback), 0)
    results.sort(key=lambda r: r[1])
    print(f"PID 过滤: {target_pids or 'grancypher_qt.exe'}")
    print(f"匹配到 {len(results)} 个顶层窗口:")
    for pid, cls, title, rect in results:
        print(f"  pid={pid} class={cls!r} title={title!r} rect={rect}")
    # 特别标记 Chrome 原生窗口（那是要避免的空壳侧栏）
    chrome = [r for r in results if "Chrome" in r[1]]
    if chrome:
        print(f"\n⚠️ 发现 {len(chrome)} 个 Chrome 原生顶层窗口（可能是 chrome.sidePanel.open 的空壳）:")
        for r in chrome:
            print(f"   {r}")
    else:
        print("\n✅ 没有 Chrome 原生顶层窗口，扩展 UI 都落在 Qt 窗口里。")


if __name__ == "__main__":
    main()
