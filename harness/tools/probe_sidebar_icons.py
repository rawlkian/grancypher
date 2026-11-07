"""Sidebar additions: plus row, bookmark drag reorder, icon manager.

Starts the Qt host against a local fixture and checks:
  * the navigation rail normalises the configured order — unknown ids drop,
    forward lands next to back, quick-access/home are appended;
  * the bookmark segment has a '+' row right below the star row;
  * clicking '+' opens the add-bookmark dialog;
  * dragging a bookmark below the next one persists the new order;
  * the tools menu's icon manager opens as its own window, and toggling a
    checkbox / pressing the down arrow writes HiddenTools / order to
    settings.json.

Screenshots of the main window and the icon manager are written to
harness/out for visual inspection of the accent colour on icons and title.

Usage: python harness/tools/probe_sidebar_icons.py [--binary path]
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

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)
from probe_sidebar_bookmarks import capture_composed, post_click  # noqa: E402

PAGE = (b"<!doctype html><meta charset='utf-8'><title>icons</title>"
        b"<body style='background:#123'>icons</body>")
WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
WM_CLOSE = 0x0010
MK_LBUTTON = 0x0001


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *_args):
        pass


def bookmark(index, title, path):
    return {
        "Id": f"b{index}",
        "ParentId": None,
        "IsFolder": False,
        "ShowInSidebar": True,
        "IconSource": "",
        "IconText": "",
        "IconColor": "#3B6EA5",
        "Title": title,
        "Url": path,
    }


def enum_windows(pid):
    user32 = ctypes.WinDLL("user32")
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    found = []

    def visit(hwnd, _param):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            buffer = ctypes.create_unicode_buffer(512)
            user32.GetWindowTextW(hwnd, buffer, 512)
            found.append((hwnd, buffer.value))
        return True

    user32.EnumWindows(proc(visit), 0)
    return found


def find_window(pid, part):
    for hwnd, title in enum_windows(pid):
        if part in title:
            return hwnd
    return None


def post_mouse(hwnd, message, x, y, buttons):
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    lparam = ((y & 0xFFFF) << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, message, buttons, lparam)


def drag(top, scale, start, end, steps=12):
    sx = round(start[0] * scale)
    sy = round(start[1] * scale)
    ex = round(end[0] * scale)
    ey = round(end[1] * scale)
    post_mouse(top, WM_MOUSEMOVE, sx, sy, 0)
    time.sleep(0.15)
    post_mouse(top, WM_LBUTTONDOWN, sx, sy, MK_LBUTTON)
    time.sleep(0.15)
    for step in range(1, steps + 1):
        post_mouse(top, WM_MOUSEMOVE,
                   round(sx + (ex - sx) * step / steps),
                   round(sy + (ey - sy) * step / steps), MK_LBUTTON)
        time.sleep(0.04)
    post_mouse(top, WM_LBUTTONUP, ex, ey, 0)


def last_rect(log_text, pattern):
    found = re.findall(pattern, log_text)
    return tuple(int(value) for value in found[-1]) if found else None


def geometry(log_text, pattern):
    found = {}
    for match in re.finditer(pattern, log_text):
        found[int(match.group(1))] = tuple(
            int(match.group(i)) for i in range(2, 6))
    return found


def read_json(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()

    run = Path(tempfile.mkdtemp(prefix="grancypher_sidebar_icons_"))
    out = ROOT / "harness/out"
    out.mkdir(parents=True, exist_ok=True)
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    base = f"http://127.0.0.1:{server.server_port}"
    profile = run / "Grancypher/Profiles/SidebarIcons"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": base + "/a",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "AccentColor": "#E58E9C",
        "WindowWidth": 900,
        "WindowHeight": 820,
        "WindowX": 80,
        "WindowY": 50,
        "SidebarOnLeft": True,
        "SidebarWidth": 34,
        "SidebarSectionOrder": ["Bookmarks", "Tools", "Navigation"],
        "SidebarSectionWeights": {"Bookmarks": 0.45, "Tools": 0.3,
                                  "Navigation": 0.25},
        # 故意留一个目录不认识的 id（旧版功能 / 已卸载扩展的等价物）：
        # 竖栏要丢掉它，图标管理里按下移又要把它原样留在配置末尾。
        "NavigationOrder": ["navigation:boss-key", "navigation:back",
                            "navigation:reload"],
        "BookmarkBarMode": "Integrated",
        "SidebarLayoutLocked": False,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps([
        bookmark(1, "Page A", base + "/a"),
        bookmark(2, "Page B", base + "/b"),
        bookmark(3, "Page C", base + "/c"),
    ]), encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")

    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_LOG_SIDEBAR="1",
               GRANCYPHER_OPEN_ICON_MANAGER="1")
    log = run / "grancypher_host.log"

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return (log.read_text(encoding="utf-8", errors="replace")
                if log.exists() else "")

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(args.binary), "--profile",
                                    "SidebarIcons"],
                                   cwd=run, env=env, stdout=output,
                                   stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "主框架加载完成" in text())
            wait_for(lambda: "侧栏按钮顺序" in text(), timeout=20)
            order_line = re.findall(r"侧栏按钮顺序 导航=(\S*) 工具=(\S*) 隐藏=(\S*)",
                                    text())[-1]
            print("rail order:", order_line)
            # 配置里写了 back、reload 和一个不认识的 boss-key：认得的按配置
            # 顺序保留，boss-key 丢掉，缺的按注册顺序补到末尾 —— 于是
            # forward（老配置根本没见过）落在 home、quick-access 之后。
            # 归一化再把它挪回 back 旁边，因为老用户期望前进贴着后退。
            assert order_line[0].split(",") == [
                "navigation:back", "navigation:forward", "navigation:reload",
                "navigation:home", "navigation:quick-access"], order_line
            assert "navigation:boss-key" not in order_line[0], order_line
            print("nav ids normalized OK")

            wait_for(lambda: "侧栏书签加号 @" in text(), timeout=20)
            menu = last_rect(text(), r"侧栏书签菜单 @ (\d+),(\d+) (\d+)x(\d+)")
            plus = last_rect(text(), r"侧栏书签加号 @ (\d+),(\d+) (\d+)x(\d+)")
            items = geometry(text(), r"侧栏书签项 (\d+) @ (\d+),(\d+) (\d+)x(\d+)")
            assert menu and plus and len(items) >= 3, (menu, plus, items)
            menu_row = menu
            plus_row = plus
            print("menu:", menu_row, "plus:", plus_row, "items:", items)
            assert plus_row[1] > menu_row[1], (menu_row, plus_row)
            assert plus_row[1] < items[0][1], (plus_row, items[0])
            print("plus row sits between star and bookmarks OK")

            top = main_window(process.pid)
            assert top, "no shell window"
            scale = window_scale(top)

            image = capture_composed(top)
            image.save(out / "verify_icons_main.png")
            print("main screenshot:", out / "verify_icons_main.png")

            # '+' opens the add-bookmark dialog.
            post_click(top, round((plus_row[0] + plus_row[2] / 2) * scale),
                       round((plus_row[1] + plus_row[3] / 2) * scale))
            dialog = wait_for(lambda: find_window(process.pid, "收藏当前页面"),
                              timeout=10)
            assert dialog, "add-bookmark dialog did not open"
            print("plus opens add dialog OK")
            post_mouse(dialog, WM_CLOSE, 0, 0, 0)
            wait_for(lambda: find_window(process.pid, "收藏当前页面") is None,
                     timeout=10)

            # Drag bookmark 0 below bookmark 1. Drop at bookmark 1's centre:
            # DragGapAt treats "not above centre" as gap 2 -> before item 2.
            start = (items[0][0] + items[0][2] / 2,
                     items[0][1] + items[0][3] / 2)
            end = (items[1][0] + items[1][2] / 2,
                   items[1][1] + items[1][3] / 2)
            drag(top, scale, start, end)

            def order():
                data = read_json(profile / "bookmarks.json")
                if not isinstance(data, list):
                    return None
                return [entry.get("Id") for entry in data]

            wait_for(lambda: order() and order()[:3] == ["b2", "b1", "b3"],
                     timeout=15)
            print("drag reorder saved:", order())

            # Icon manager window (opened by GRANCYPHER_OPEN_ICON_MANAGER).
            manager = wait_for(lambda: find_window(process.pid, "图标管理"),
                               timeout=20)
            assert manager, "icon manager window not found"
            manager_image = capture_composed(manager)
            manager_image.save(out / "verify_icons_manager.png")
            print("icon manager screenshot:", out / "verify_icons_manager.png")

            # Toggle the first navigation checkbox: scan down the navigation
            # card until HiddenTools changes. Coordinates are DIP.
            saved = profile / "settings.json"
            hidden_before = (read_json(saved) or {}).get("HiddenTools", [])
            assert hidden_before == [], hidden_before
            hit = None
            for y in range(118, 260, 4):
                post_click(manager, round(90 * scale), round(y * scale))
                time.sleep(0.25)
                hidden = (read_json(saved) or {}).get("HiddenTools") or []
                if hidden:
                    hit = (y, hidden)
                    break
            assert hit, "checkbox click did not write HiddenTools"
            print("checkbox toggled:", hit)

            # Down arrow on the first row: back swaps with forward, and the
            # unknown boss-key from the config is kept at the tail.
            post_click(manager, round(408 * scale), round(hit[0] * scale))
            time.sleep(0.5)
            order = (read_json(saved) or {}).get("NavigationOrder") or []
            print("navigation order after down:", order)
            assert order[:2] == ["navigation:forward", "navigation:back"], order
            assert order[-1] == "navigation:boss-key", order
            print("down arrow reorder saved OK")

            post_mouse(manager, WM_CLOSE, 0, 0, 0)
            time.sleep(0.4)
            close_window(process.pid)
            assert process.wait(timeout=20) == 0
            print("PASS")
            print("Artifacts:", run)
        finally:
            server.shutdown()
            if process.poll() is None:
                close_window(process.pid)
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    subprocess.run(["taskkill", "/PID", str(process.pid), "/T",
                                    "/F"], capture_output=True)
            copy = out / "verify_icons_host.log"
            if log.exists():
                copy.write_text(log.read_text(encoding="utf-8",
                                              errors="replace"),
                                encoding="utf-8")
                print("Log:", copy)


if __name__ == "__main__":
    main()
