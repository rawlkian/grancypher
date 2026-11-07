"""A12 regression: dragging the split handle through Qt's mouse event path.

`probe_dual_pane_fit.py` covers the automatic fit; this probe covers the part
that cannot be checked through CDP: dragging the 8 DIP QSplitter handle and
watching both native CEF panes follow the cursor.

Physical input injection is not used: other top-level windows (a real browser,
for example) can overlap the host and the Windows foreground lock rejects
SetForegroundWindow from a background process. Posting WM_LBUTTONDOWN /
WM_MOUSEMOVE / WM_LBUTTONUP to the shell HWND exercises the same Qt widget
event path without touching the user's cursor or other windows.

Uses isolated LOCALAPPDATA and a temporary working directory.

Usage: python harness/tools/probe_splitter_drag.py
"""
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, start_server, wait_for,
    window_scale)

DRAG_DIP = 120
WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001


def descendant_rects(top):
    """Physical rects of the big CEF browser child windows, left to right."""
    user32 = ctypes.WinDLL("user32")
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
    user32.GetWindow.restype = wintypes.HWND
    GW_CHILD, GW_HWNDNEXT = 5, 2
    out = []
    stack = [top]
    while stack:
        parent = stack.pop()
        child = user32.GetWindow(parent, GW_CHILD)
        while child:
            name = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(child, name, 256)
            if name.value.startswith("Chrome_WidgetWin"):
                rect = wintypes.RECT()
                user32.GetWindowRect(child, ctypes.byref(rect))
                if (rect.right - rect.left > 100 and
                        rect.bottom - rect.top > 100):
                    out.append((rect.left, rect.top, rect.right, rect.bottom))
            stack.append(child)
            child = user32.GetWindow(child, GW_HWNDNEXT)
    return sorted(out)


def pane_rects(top, timeout=15):
    deadline = time.monotonic() + timeout
    rects = []
    while time.monotonic() < deadline:
        rects = descendant_rects(top)
        if len(rects) >= 2:
            return rects
        time.sleep(0.2)
    return rects


def to_client(top, x, y):
    user32 = ctypes.WinDLL("user32")
    user32.ScreenToClient.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    point = wintypes.POINT(x, y)
    user32.ScreenToClient(top, ctypes.byref(point))
    return point.x, point.y


def post_mouse(top, message, x, y, buttons):
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    lparam = ((y & 0xFFFF) << 16) | (x & 0xFFFF)
    user32.PostMessageW(top, message, buttons, lparam)


def post_drag(top, x0, y0, x1, y1, steps=12):
    left, top_y = to_client(top, x0, y0)
    post_mouse(top, WM_MOUSEMOVE, left, top_y, 0)
    time.sleep(0.1)
    post_mouse(top, WM_LBUTTONDOWN, left, top_y, MK_LBUTTON)
    time.sleep(0.1)
    for step in range(1, steps + 1):
        x = x0 + round((x1 - x0) * step / steps)
        y = y0 + round((y1 - y0) * step / steps)
        cx, cy = to_client(top, x, y)
        post_mouse(top, WM_MOUSEMOVE, cx, cy, MK_LBUTTON)
        time.sleep(0.02)
    time.sleep(0.1)
    cx, cy = to_client(top, x1, y1)
    post_mouse(top, WM_LBUTTONUP, cx, cy, 0)
    time.sleep(0.3)


def main():
    enable_dpi_awareness()
    binary = ROOT / "harness/out/grancypher_qt.exe"
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_splitter_drag_"))
    server, port = start_server(run)
    profile = run / "Grancypher/Profiles/SplitDrag"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"https://game.granbluefantasy.jp:{port}/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": True,
        "StartInSplitView": True,
        "HidePageScrollbars": True,
        "RuntimeLogEnabled": True,
        "WindowWidth": 900,
        "WindowHeight": 760,
        "WindowX": 100,
        "WindowY": 80,
    }), encoding="utf-8")

    switches = [
        f"--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    env = dict(os.environ, LOCALAPPDATA=str(run))
    log = run / "grancypher_host.log"

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(binary), "--profile", "SplitDrag",
                                    *switches],
                                   cwd=run, env=env, stdout=output, stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "主窗格主框架加载完成" in text())
            wait_for(lambda: "游戏区适配" in text(), timeout=60)
            top = main_window(process.pid)
            assert top, "no shell window"

            before = pane_rects(top)
            assert len(before) >= 2, before
            left, right = before[0], before[1]
            width_before = [left[2] - left[0], right[2] - right[0]]
            assert abs(width_before[0] - width_before[1]) <= 16, width_before

            # 分隔条在左窗格右边缘与右窗格左边缘之间。
            gap_left, gap_right = left[2], right[0]
            assert gap_right >= gap_left, (left, right)
            x0 = (gap_left + gap_right) // 2
            y0 = (left[1] + left[3]) // 2
            scale = window_scale(top)

            x1 = x0 - round(DRAG_DIP * scale)
            post_drag(top, x0, y0, x1, y0)

            after = pane_rects(top)
            assert len(after) >= 2, after
            left2, right2 = after[0], after[1]
            width_after = [left2[2] - left2[0], right2[2] - right2[0]]
            delta = round(DRAG_DIP * scale)
            detail = (f"before={width_before} after={width_after} "
                      f"scale={scale:.2f} expected={delta} drag={x0}->{x1}")
            assert abs((width_before[0] - width_after[0]) - delta) <= 16, detail
            assert abs((width_after[1] - width_before[1]) - delta) <= 16, detail
            assert abs(sum(width_before) - sum(width_after)) <= 16, detail

            # 拖动不能被自动适配在防抖窗口后弹回去。
            time.sleep(2.5)
            settled = pane_rects(top)
            settled_widths = [r[2] - r[0] for r in settled[:2]]
            assert abs(settled_widths[0] - width_after[0]) <= 8, (
                f"panes bounced back: {width_after} -> {settled_widths}")

            close_window(process.pid)
            assert process.wait(timeout=20) == 0
            print("PASS: split handle drag resizes both panes and stays put")
            print("  before:", width_before, "after:", width_after,
                  "scale:", round(scale, 2))
            print("Artifacts:", run)
        finally:
            server.shutdown()
            if process.poll() is None:
                try:
                    close_window(process.pid)
                except AssertionError:
                    pass
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    subprocess.run(["taskkill", "/PID", str(process.pid),
                                    "/T", "/F"], capture_output=True)
            print("Log:", log)


if __name__ == "__main__":
    main()
