"""枚举指定进程名的所有顶层窗口。

用途：验证 CEF chrome runtime 是否额外创建了顶层窗口。

用法：
    python harness/tools/list_windows.py grancypher_host
"""

from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import sys

user32 = ctypes.WinDLL("user32", use_last_error=True)

EnumWindowsProc = ctypes.WINFUNCTYPE(
    wt.BOOL, wt.HWND, wt.LPARAM
)

user32.EnumWindows.argtypes = [EnumWindowsProc, wt.LPARAM]
user32.EnumWindows.restype = wt.BOOL
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
user32.GetWindowThreadProcessId.restype = wt.DWORD
user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.GetClassNameW.restype = ctypes.c_int
user32.GetWindowTextW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
user32.GetWindowTextW.restype = ctypes.c_int
user32.IsWindowVisible.argtypes = [wt.HWND]
user32.IsWindowVisible.restype = wt.BOOL
user32.GetWindowLongW.argtypes = [wt.HWND, ctypes.c_int]
user32.GetWindowLongW.restype = ctypes.c_long
user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
user32.GetWindowRect.restype = wt.BOOL
user32.GetParent.argtypes = [wt.HWND]
user32.GetParent.restype = wt.HWND


def pids_of(name: str) -> set[int]:
    """按进程名查 pid，不依赖 psutil。"""
    import subprocess

    out = subprocess.run(
        ["tasklist", "/FI", f"IMAGENAME eq {name}.exe", "/FO", "CSV", "/NH"],
        capture_output=True,
        text=True,
        encoding="mbcs",
        errors="replace",
    ).stdout
    result = set()
    for line in out.splitlines():
        parts = [p.strip('"') for p in line.split('","')]
        if len(parts) >= 2 and parts[0].lower().startswith(name.lower()):
            try:
                result.add(int(parts[1]))
            except ValueError:
                pass
    return result


def main() -> int:
    name = sys.argv[1] if len(sys.argv) > 1 else "grancypher_host"
    want = pids_of(name)
    if not want:
        print(f"没有找到进程 {name}.exe")
        return 1
    print(f"目标 pid: {sorted(want)}")

    rows: list[str] = []

    def callback(hwnd, _lparam):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value not in want:
            return True

        cls = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, cls, 256)
        title = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, title, 256)
        rect = wt.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        style = user32.GetWindowLongW(hwnd, -16) & 0xFFFFFFFF
        visible = bool(user32.IsWindowVisible(hwnd))
        parent = user32.GetParent(hwnd)

        rows.append(
            "pid={:<6} hwnd=0x{:<8X} class={:<26} vis={:<5} "
            "style=0x{:08X} pos=({},{}) size={}x{} parent=0x{:X} title='{}'".format(
                pid.value,
                hwnd,
                cls.value,
                visible,
                style,
                rect.left,
                rect.top,
                rect.right - rect.left,
                rect.bottom - rect.top,
                parent or 0,
                title.value,
            )
        )
        return True

    user32.EnumWindows(EnumWindowsProc(callback), 0)

    for row in rows:
        print(row)
    print(f"共 {len(rows)} 个顶层窗口")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
