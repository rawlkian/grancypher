"""Sidebar bookmark segment: real bookmark icons, navigation and theme.

Starts the Qt host against a local fixture with three sidebar bookmarks and
checks:
  * the bookmark segment logs the items instead of a single star button;
  * clicking an item navigates the game pane (CDP verifies the URL);
  * the rail background follows the Ela theme in both light and dark mode;
  * bookmark icons are actually painted (not just empty rail).

Usage: python harness/tools/probe_sidebar_bookmarks.py [--binary path]
"""
import argparse
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)
from cdp import CDP, _http_get  # noqa: E402

PAGES = {
    "/a": b"<!doctype html><meta charset='utf-8'><title>page-a</title><body style='background:#1a4'>A</body>",
    "/b": b"<!doctype html><meta charset='utf-8'><title>page-b</title><body style='background:#a41'>B</body>",
    "/c": b"<!doctype html><meta charset='utf-8'><title>page-c</title><body style='background:#14a'>C</body>",
}
# ElaSkybound 侧栏底色实测值。浅色是 BasicBase 混入默认强调色后的顶部
# 渐变值；深色同名角色在当前构建里就是 #1d313e，比早期记录更暗。
RAIL_LIGHT = (236, 241, 242)
RAIL_DARK = (29, 49, 62)
WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        page = PAGES.get(self.path)
        if page is None:
            self.send_response(404)
            self.end_headers()
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(page)))
        self.end_headers()
        self.wfile.write(page)

    def log_message(self, *_args):
        pass


def bookmark(index, title, path, show=True):
    return {
        "Id": f"b{index}",
        "ParentId": None,
        "IsFolder": False,
        "ShowInSidebar": show,
        "IconSource": "",
        "IconText": "",
        "IconColor": "#3B6EA5",
        "Title": title,
        "Url": path,
    }


def close_rgb(pixel, expected, tolerance=16):
    return max(abs(a - b) for a, b in zip(pixel, expected)) <= tolerance


def post_click(top, x, y):
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    lparam = ((y & 0xFFFF) << 16) | (x & 0xFFFF)
    user32.PostMessageW(top, WM_MOUSEMOVE, 0, lparam)
    time.sleep(0.1)
    user32.PostMessageW(top, WM_LBUTTONDOWN, MK_LBUTTON, lparam)
    time.sleep(0.1)
    user32.PostMessageW(top, WM_LBUTTONUP, 0, lparam)


def capture_composed(top):
    """Windows Graphics Capture: occlusion-independent, includes CEF."""
    from windows_capture import WindowsCapture
    ready = threading.Event()
    frames = []
    capture = WindowsCapture(window_hwnd=top, cursor_capture=False,
                             draw_border=False, secondary_window=False)

    @capture.event
    def on_frame_arrived(frame, _control):
        frames[:] = [frame.frame_buffer.copy()]
        ready.set()

    @capture.event
    def on_closed():
        ready.set()

    control = capture.start_free_threaded()
    try:
        assert ready.wait(10) and frames, "no composed window frame"
        return Image.fromarray(frames[-1][:, :, [2, 1, 0, 3]]).convert("RGB")
    finally:
        control.stop()


def client_origin_in_image(top):
    user32 = ctypes.WinDLL("user32")
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    outer = wintypes.RECT()
    user32.GetWindowRect(top, ctypes.byref(outer))
    point = wintypes.POINT(0, 0)
    user32.ClientToScreen(top, ctypes.byref(point))
    return point.x - outer.left, point.y - outer.top


def client_origin_screen(top):
    user32 = ctypes.WinDLL("user32")
    user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    point = wintypes.POINT(0, 0)
    user32.ClientToScreen(top, ctypes.byref(point))
    return point.x, point.y


def run_mode(binary, run, server_port, mode, bookmarks, weights):
    profile = run / f"Grancypher/Profiles/Sidebar{mode}"
    profile.mkdir(parents=True)
    url = f"http://127.0.0.1:{server_port}/a"
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": url,
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": False,
        "RuntimeLogEnabled": True,
        "ColorMode": mode,
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 60,
        "SidebarOnLeft": True,
        "SidebarWidth": 34,
        "SidebarSectionOrder": ["Bookmarks", "Tools", "Navigation"],
        "SidebarSectionWeights": weights,
        "BookmarkBarMode": "Integrated",
        "SidebarLayoutLocked": False,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps(bookmarks),
                                            encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_LOG_SIDEBAR="1")
    log = run / "grancypher_host.log"
    if log.exists():
        log.unlink()

    def text():
        if process.poll() is not None:
            raise RuntimeError(f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    stderr = (run / f"stderr-{mode}.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", f"Sidebar{mode}"],
                               cwd=run, env=env, stdout=stderr, stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        match = wait_for(lambda: re.search(r"调试端口: (\d+)", text()))
        port = int(match.group(1))
        wait_for(lambda: "主框架加载完成" in text())
        target = wait_for(lambda: next(
            (t for t in _http_get("/json/list", port) if t["type"] == "page"),
            None))
        wait_for(lambda: "侧栏书签: 共" in text())
        summary = re.findall(r"侧栏书签: 共 (\d+) 条，显示 (\d+) 条.*", text())[-1]
        items = {}
        for found in re.finditer(
                r"侧栏书签项 (\d+) @ (\d+),(\d+) (\d+)x(\d+)", text()):
            items[int(found.group(1))] = tuple(
                int(found.group(i)) for i in range(2, 6))
        star = re.findall(r"侧栏书签菜单 @ (\d+),(\d+) (\d+)x(\d+)", text())
        print(mode, "summary:", summary, "items:", items,
              "star:", star[-1] if star else None)
        assert int(summary[0]) == sum(1 for b in bookmarks if b["ShowInSidebar"]), summary
        assert len(items) == int(summary[1]) >= 1, (summary, items)
        assert star, "star menu row not logged"
        # 星标固定第一行，书签图标从第二行往下铺。
        star_row = tuple(int(star[-1][i]) for i in range(4))
        assert star_row[1] < min(v[1] for v in items.values()), (star_row, items)
        print(mode, "star is first row OK")

        top = main_window(process.pid)
        assert top, "no shell window"
        scale = window_scale(top)
        with CDP(target["webSocketDebuggerUrl"]) as channel:
            def value(expression):
                return channel.send(
                    "Runtime.evaluate",
                    {"expression": expression, "returnByValue": True}
                )["result"].get("value")

            def path():
                # 导航过程中 DevTools 会临时拒绝求值（Inspected target
                # navigated or closed），当作「还没到」继续等。
                try:
                    return value("location.pathname")
                except RuntimeError:
                    return None

            assert path() == "/a", path()
            # 第二条书签 → /b。日志坐标是客户区 DIP，消息要物理像素。
            x, y, w, h = items[1]
            post_click(top, round((x + w / 2) * scale),
                       round((y + h / 2) * scale))
            wait_for(lambda: path() == "/b", timeout=15)
            print(mode, "click bookmark 1 -> /b OK")

            image = capture_composed(top)
            image.save(run / f"window-{mode}.png")
            origin = client_origin_in_image(top)
            expected = RAIL_LIGHT if mode == "Light" else RAIL_DARK
            # 星标行以下的栏底色：没有图标、没有分隔条，只受主题影响。
            rail = image.getpixel((origin[0] + round(20 * scale),
                                   origin[1] + round(200 * scale)))
            print(mode, "rail pixel:", rail, "expected:", expected)
            assert close_rgb(rail, expected), (mode, rail)
            # Inspect the icon area, not one center pixel: a letter or outline
            # may legitimately have an empty center after subpixel alignment.
            x, y, w, h = items[0]
            cx = origin[0] + round((x+w/2)*scale)
            cy = origin[1] + round((y+h/2)*scale)
            radius = round(8*scale)
            ink = sum(max(abs(a-b) for a,b in zip(pixel,rail)) > 20
                      for pixel in image.crop((cx-radius,cy-radius,cx+radius,cy+radius)).getdata())
            print(mode, "bookmark icon painted pixels:", ink)
            assert ink >= 10, ink

            # 星标（第一行）弹出完整书签菜单：收藏当前页面 + 管理书签…。
            x, y, w, h = star_row
            post_click(top, round((x + w / 2) * scale),
                       round((y + h / 2) * scale))
            wait_for(lambda: "书签菜单: 收藏入口=1" in text(), timeout=10)
            listed = re.findall(
                r"书签菜单: 收藏入口=1，列出 (\d+) 条，管理入口=1", text())[-1]
            assert int(listed) == 0, listed
            # 菜单位置按实际宽度算：右边贴着竖栏，顶端和星标对齐。
            placement = re.findall(
                r"书签菜单位置 @ (-?\d+),(-?\d+) (\d+)x(\d+)", text())
            assert placement, "menu placement not logged"
            mx, my, mw, mh = (int(v) for v in placement[-1])
            client = client_origin_screen(top)
            star_global = (client[0] + round(star_row[0] * scale),
                           client[1] + round(star_row[1] * scale))
            gap = round(mx * scale) - (star_global[0] +
                                       round(star_row[2] * scale))
            print(mode, "star menu placement:", (mx, my, mw, mh),
                  "gap:", gap)
            assert 0 <= gap <= round(14 * scale), (gap, placement[-1])
            assert abs(round(my * scale) - star_global[1]) <= round(8 * scale), \
                placement[-1]
            # 以前写死 240 会把菜单推离竖栏一截；实际宽度应在 200 以内。
            assert mw <= 220, placement[-1]
            print(mode, "star menu sits next to the rail OK")
        close_window(process.pid)
        assert process.wait(timeout=20) == 0
        return process
    finally:
        stderr.close()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()
    run = Path(tempfile.mkdtemp(prefix="grancypher_sidebar_bookmarks_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    bookmarks = [
        bookmark(1, "Page A", f"http://127.0.0.1:{server.server_port}/a"),
        bookmark(2, "Page B", f"http://127.0.0.1:{server.server_port}/b"),
        bookmark(3, "Page C", f"http://127.0.0.1:{server.server_port}/c"),
        bookmark(4, "Hidden", f"http://127.0.0.1:{server.server_port}/a",
                 show=False),
    ]
    weights = {"Bookmarks": 0.4, "Tools": 0.3, "Navigation": 0.3}
    try:
        run_mode(args.binary, run, server.server_port, "Light", bookmarks,
                 weights)
        run_mode(args.binary, run, server.server_port, "Dark", bookmarks,
                 weights)
    finally:
        server.shutdown()
    print("PASS: sidebar bookmarks render, navigate and follow the theme")
    print("Artifacts:", run)


if __name__ == "__main__":
    main()
