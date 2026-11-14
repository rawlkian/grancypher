"""Top bookmark bar: sidebar bookmark section hidden, star menu, add dialog.

Covers the three bar-mode complaints:
  * with the bar at the top the rail must not keep its own bookmark section;
  * the bar star opens the full bookmark menu right below the bar;
  * the bar plus opens the lightweight "add bookmark" dialog, not the manager.

Usage: python harness/tools/probe_bookmark_bar.py [--binary path]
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
from http.server import ThreadingHTTPServer
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)
from probe_sidebar_bookmarks import (  # noqa: E402
    Handler, bookmark, capture_composed, client_origin_screen, post_click)
from capture_window import capture  # noqa: E402
from cdp import _http_get  # noqa: E402

WM_CLOSE = 0x0010
HWND_TOPMOST = -1
HWND_NOTOPMOST = -2


def set_topmost(hwnd, on):
    user32 = ctypes.WinDLL("user32")
    user32.SetWindowPos.argtypes = [wintypes.HWND, ctypes.c_void_p,
                                    ctypes.c_int, ctypes.c_int,
                                    ctypes.c_int, ctypes.c_int, ctypes.c_uint]
    user32.SetWindowPos(hwnd, ctypes.c_void_p(HWND_TOPMOST if on
                                              else HWND_NOTOPMOST),
                        0, 0, 0, 0, 0x0001 | 0x0002 | 0x0010)


def window_rect(hwnd):
    user32 = ctypes.WinDLL("user32")
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    rect = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    return rect.left, rect.top, rect.right - rect.left, rect.bottom - rect.top


def find_popup(pid, exclude):
    user32 = ctypes.WinDLL("user32")
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    for hwnd, _title in top_windows(pid):
        if hwnd == exclude:
            continue
        name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, name, 256)
        # QMenu 是独立的 Qt::Popup 顶层窗口，类名带 QWindowPopup。
        if "Popup" not in name.value:
            continue
        _x, _y, width, height = window_rect(hwnd)
        if width >= 100 and height >= 40:
            return hwnd
    return None


def shot_with_popup(top, popup, path):
    """Compose the shell window with its QMenu popup (a separate HWND)."""
    shell = capture_composed(top)
    # WGC 偶尔拒绝抓 Qt::Popup（无法转换成 GraphicsCaptureItem）；
    # 菜单是不透明的，退回屏幕 DC 抓一块就够了。
    menu_path = path.with_name(path.stem + "-popup.png")
    capture(popup, str(menu_path))
    menu = Image.open(menu_path).convert("RGB")
    sx, sy, _sw, _sh = window_rect(top)
    px, py, _pw, _ph = window_rect(popup)
    shell.paste(menu, (px - sx, py - sy))
    shell.save(path)


def top_windows(pid):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND,
                                       wintypes.LPARAM)
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                                ctypes.POINTER(wintypes.DWORD)]
    user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.IsWindowVisible.argtypes = [wintypes.HWND]
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    found = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            title = ctypes.create_unicode_buffer(256)
            user32.GetWindowTextW(hwnd, title, 256)
            found.append((hwnd, title.value))
        return True

    user32.EnumWindows(visit, 0)
    return found


def find_window(pid, title):
    for hwnd, text in top_windows(pid):
        if text == title:
            return hwnd
    return None


def client_size(hwnd):
    user32 = ctypes.WinDLL("user32")
    user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    rect = wintypes.RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rect))
    return rect.right, rect.bottom


def run(binary, run_dir, port):
    profile = run_dir / "Grancypher/Profiles/BarTop"
    profile.mkdir(parents=True)
    url = f"http://127.0.0.1:{port}/a"
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": url,
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 60,
        "SidebarOnLeft": True,
        "SidebarWidth": 34,
        "SidebarSectionOrder": ["Bookmarks", "Tools", "Navigation"],
        "SidebarSectionWeights": {"Bookmarks": 0.4, "Tools": 0.3,
                                  "Navigation": 0.3},
        "BookmarkBarMode": "Top",
        "SidebarLayoutLocked": False,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps([
        bookmark(1, "Page A", f"http://127.0.0.1:{port}/a"),
        bookmark(2, "Page B", f"http://127.0.0.1:{port}/b"),
        bookmark(3, "Page C", f"http://127.0.0.1:{port}/c"),
    ]), encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run_dir), GRANCYPHER_LOG_SIDEBAR="1")
    log = run_dir / "grancypher_host.log"
    if log.exists():
        log.unlink()

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    stderr = (run_dir / "stderr-bar.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", "BarTop"],
                               cwd=run_dir, env=env, stdout=stderr,
                               stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        port_match = wait_for(lambda: re.search(r"调试端口: (\d+)", text()))
        wait_for(lambda: "主框架加载完成" in text())
        wait_for(lambda: next((t for t in _http_get("/json/list",
                                                    int(port_match.group(1)))
                               if t["type"] == "page"), None))
        wait_for(lambda: "书签栏星标 @" in text())
        wait_for(lambda: "书签段: 隐藏" in text())

        # 顶部栏模式：侧栏不再画自己的书签段，连星标行也不该有。
        assert "书签段: 隐藏（书签栏有自己的入口）" in text()
        assert "侧栏书签项" not in text(), "rail bookmark rows leaked"
        assert "侧栏书签菜单 @" not in text(), "rail star row leaked"
        print("rail bookmark section hidden OK")

        top = main_window(process.pid)
        assert top, "no shell window"
        scale = window_scale(top)
        star = re.findall(r"书签栏星标 @ (\d+),(\d+) (\d+)x(\d+)", text())
        assert star, "bar star geometry not logged"
        sx, sy, sw, sh = (int(v) for v in star[-1])
        print("bar star:", (sx, sy, sw, sh))

        # 加号紧挨在星标右边；点它应打开轻量「收藏当前页面」对话框。
        post_click(top, round((sx + sw + sw / 2) * scale),
                   round((sy + sh / 2) * scale))
        dialog = wait_for(lambda: find_window(process.pid, "收藏当前页面"),
                          timeout=15)
        width, height = client_size(dialog)
        print("add dialog client:", (width, height), "scale:", scale)
        # 轻量对话框按 400 DIP 开窗（bookmark_add_dialog.cc 的 resize）。
        assert 390 <= width / scale <= 430, (width, scale)
        assert 280 <= height / scale <= 340, (height, scale)
        capture_composed(dialog).save(run_dir / "add-bookmark-dialog.png")
        user32 = ctypes.WinDLL("user32")
        user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                        wintypes.WPARAM, wintypes.LPARAM]
        user32.PostMessageW(dialog, WM_CLOSE, 0, 0)
        wait_for(lambda: find_window(process.pid, "收藏当前页面") is None,
                 timeout=10)
        print("bar plus -> lightweight add dialog OK")

        # 星标（工具栏第一格）弹出完整菜单，位置贴着栏底、和星标左对齐。
        # 置顶只是给截图用：WGC 能绕过遮挡，但弹出菜单是单独的 HWND，
        # 两张图要按窗口位置拼起来。
        set_topmost(top, True)
        post_click(top, round((sx + sw / 2) * scale),
                   round((sy + sh / 2) * scale))
        wait_for(lambda: "书签菜单: 收藏入口=1" in text(), timeout=10)
        placement = re.findall(
            r"书签菜单位置 @ (-?\d+),(-?\d+) (\d+)x(\d+)", text())
        assert placement, "menu placement not logged"
        mx, my, mw, mh = (int(v) for v in placement[-1])
        client = client_origin_screen(top)
        star_left = client[0] + round(sx * scale)
        bar_bottom = client[1] + round((sy + sh) * scale)
        print("bar star menu placement:", (mx, my, mw, mh))
        assert abs(round(mx * scale) - star_left) <= round(4 * scale), placement[-1]
        gap = round(my * scale) - bar_bottom
        assert -round(4 * scale) <= gap <= round(8 * scale), (gap, placement[-1])
        assert mw <= 220, placement[-1]
        # 合成点击偶尔要等菜单窗口完成映射；重试几次，别把时序当功能回归。
        popup = None
        for _ in range(20):
            popup = find_popup(process.pid, top)
            if popup is not None:
                break
            time.sleep(0.1)
        assert popup, "menu popup window not found"
        shot_with_popup(top, popup, run_dir / "top-star-menu.png")
        set_topmost(top, False)
        print("bar star menu drops below the bar OK")

        close_window(process.pid)
        assert process.wait(timeout=20) == 0
    finally:
        stderr.close()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid),
                                "/T", "/F"], capture_output=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()
    run_dir = Path(tempfile.mkdtemp(prefix="grancypher_bookmark_bar_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        run(args.binary, run_dir, server.server_port)
    finally:
        server.shutdown()
    print("PASS: top bar hides rail section, star menu and add dialog OK")
    print("Artifacts:", run_dir)


if __name__ == "__main__":
    main()
