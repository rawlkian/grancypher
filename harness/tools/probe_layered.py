"""列出 grancypher_qt.exe 的顶层窗口，打印 WS_EX_LAYERED 与 LWA_ALPHA。

无显示器会话里的替代验证：像素拿不到，但窗口样式是硬证据。
用法：python harness/tools/probe_layered.py
"""

from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import subprocess

u = ctypes.windll.user32

EX_LAYERED = 0x00080000
GWL_EXSTYLE = -20

u.GetWindowLongPtrW.restype = ctypes.c_longlong
u.GetWindowLongPtrW.argtypes = [wt.HWND, ctypes.c_int]


def pids() -> set[int]:
    out = subprocess.run(
        ["tasklist", "/FI", "IMAGENAME eq grancypher_qt.exe", "/FO", "CSV", "/NH"],
        capture_output=True, text=True, encoding="mbcs", errors="replace",
    ).stdout
    found = set()
    for line in out.splitlines():
        parts = [p.strip('"') for p in line.split('","')]
        if len(parts) >= 2 and parts[0].lower() == "grancypher_qt.exe":
            found.add(int(parts[1]))
    return found


targets = pids()


@ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
def visit(hwnd, _):
    pid = wt.DWORD()
    u.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    if pid.value not in targets:
        return True
    if not u.IsWindowVisible(hwnd):
        return True
    length = u.GetWindowTextLengthW(hwnd)
    buf = ctypes.create_unicode_buffer(length + 1)
    u.GetWindowTextW(hwnd, buf, length + 1)
    title = buf.value
    if not title.strip():
        return True
    ex = u.GetWindowLongPtrW(hwnd, GWL_EXSTYLE)
    layered = bool(ex & EX_LAYERED)
    alpha = wt.BYTE(0)
    ok = u.GetLayeredWindowAttributes(hwnd, None, ctypes.byref(alpha), ctypes.byref(wt.DWORD(0)))
    rect = wt.RECT()
    u.GetWindowRect(hwnd, ctypes.byref(rect))
    print(f"{title!r:32} hwnd=0x{hwnd:X} layered={layered} "
          f"alpha={alpha.value if ok and layered else '-'} "
          f"rect=({rect.left},{rect.top},{rect.right - rect.left}x{rect.bottom - rect.top})")
    return True


if not targets:
    print("没有运行中的 grancypher_qt.exe")
else:
    u.EnumWindows(visit, 0)
