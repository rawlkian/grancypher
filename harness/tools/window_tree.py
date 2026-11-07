"""打印指定进程的窗口树（含子窗口），用于诊断 CEF 的窗口层级。

用法：
    python harness/tools/window_tree.py grancypher_host
    python harness/tools/window_tree.py grancypher_host --hwnd 0x120A28
"""

from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import sys

user32 = ctypes.WinDLL("user32", use_last_error=True)

EnumWindowsProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

user32.EnumWindows.argtypes = [EnumWindowsProc, wt.LPARAM]
user32.EnumWindows.restype = wt.BOOL
user32.EnumChildWindows.argtypes = [wt.HWND, EnumWindowsProc, wt.LPARAM]
user32.EnumChildWindows.restype = wt.BOOL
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
user32.GetWindow.argtypes = [wt.HWND, ctypes.c_uint]
user32.GetWindow.restype = wt.HWND


def describe(hwnd: int, depth: int) -> str:
    cls = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, cls, 256)
    title = ctypes.create_unicode_buffer(256)
    user32.GetWindowTextW(hwnd, title, 256)
    rect = wt.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    style = user32.GetWindowLongW(hwnd, -16) & 0xFFFFFFFF
    visible = bool(user32.IsWindowVisible(hwnd))
    pid = wt.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))

    flags = []
    if style & 0x40000000:
        flags.append("CHILD")
    if style & 0x80000000:
        flags.append("POPUP")
    if not flags:
        flags.append("TOPLEVEL")
    if style & 0x10000000:
        flags.append("VISIBLE")
    if style & 0x00C00000 == 0x00C00000:
        flags.append("CAPTION")

    return "{}{} hwnd=0x{:X} pid={} class={} [{}] style=0x{:08X} vis={} rect=({},{})-({},{}) {}x{} title='{}'".format(
        "  " * depth,
        "|-" if depth else "",
        hwnd,
        pid.value,
        cls.value,
        ",".join(flags),
        style,
        int(visible),
        rect.left,
        rect.top,
        rect.right,
        rect.bottom,
        rect.right - rect.left,
        rect.bottom - rect.top,
        title.value,
    )


def pids_of(name: str) -> set[int]:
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


def dump_children(hwnd: int, depth: int) -> None:
    children: list[int] = []

    def collect(child, _l):
        children.append(child)
        return True

    user32.EnumChildWindows(hwnd, EnumWindowsProc(collect), 0)
    # EnumChildWindows 是递归的，按 parent 关系重建缩进更直观
    for child in children:
        parent = user32.GetParent(child)
        d = depth
        walk = parent
        while walk and walk != hwnd:
            d += 1
            walk = user32.GetParent(walk)
        if walk == hwnd:
            print(describe(child, d - depth + 1))


def main() -> int:
    name = sys.argv[1] if len(sys.argv) > 1 else "grancypher_host"
    only_hwnd = None
    if "--hwnd" in sys.argv:
        only_hwnd = int(sys.argv[sys.argv.index("--hwnd") + 1], 16)

    want = pids_of(name)
    if not want:
        print(f"没有找到进程 {name}.exe")
        return 1
    print(f"目标 pid: {sorted(want)}\n")

    tops: list[int] = []

    def collect_top(hwnd, _l):
        pid = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
        if pid.value in want:
            tops.append(hwnd)
        return True

    user32.EnumWindows(EnumWindowsProc(collect_top), 0)

    for top in tops:
        if only_hwnd is not None and top != only_hwnd:
            continue
        print(describe(top, 0))
        dump_children(top, 0)
        print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
