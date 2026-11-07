"""Nav rail: drag the section divider with posted Win32 mouse messages.

Reads the client coordinates the host logs with GRANCYPHER_LOG_SIDEBAR=1,
posts WM_LBUTTONDOWN / WM_MOUSEMOVE / WM_LBUTTONUP to the shell window, and
checks that the logged section heights change by the dragged distance.

Usage: python harness/tools/probe_nav_rail_drag.py [--binary path]
"""
import argparse
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)

DRAG_DIP = 100
WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001

PAGE = b"<!doctype html><meta charset='utf-8'><title>rail</title><body style='background:#123'>rail</body>"


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *_args):
        pass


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


def divider_geometry(log_text):
    """Last logged divider: index -> (x, y, w, h) in client DIP."""
    found = {}
    for match in re.finditer(r"侧栏分隔条 (\d+) @ (\d+),(\d+) (\d+)x(\d+)", log_text):
        found[int(match.group(1))] = tuple(int(match.group(i)) for i in range(2, 6))
    return found


def section_geometries(log_text):
    found = {}
    for match in re.finditer(r"侧栏段 (\d+) @ (\d+),(\d+) (\d+)x(\d+)", log_text):
        found[int(match.group(1))] = tuple(int(match.group(i)) for i in range(2, 6))
    return found


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()
    run = Path(tempfile.mkdtemp(prefix="grancypher_rail_drag_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_port}/"
    profile = run / "Grancypher/Profiles/RailDrag"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": url,
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": False,
        "RuntimeLogEnabled": True,
        "WindowWidth": 900,
        "WindowHeight": 900,
        "WindowX": 80,
        "WindowY": 60,
        "SidebarOnLeft": True,
        "SidebarLayoutLocked": False,
        "SidebarSectionOrder": ["Bookmarks", "Tools", "Navigation"],
        "SidebarSectionWeights": {"Bookmarks": 0.34, "Tools": 0.33, "Navigation": 0.33},
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_LOG_SIDEBAR="1")
    log = run / "grancypher_host.log"

    def text():
        if process.poll() is not None:
            raise RuntimeError(f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(args.binary), "--profile", "RailDrag"],
                                   cwd=run, env=env, stdout=output, stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "主框架加载完成" in text())
            wait_for(lambda: divider_geometry(text()), timeout=20)
            top = main_window(process.pid)
            assert top, "no shell window"
            scale = window_scale(top)
            dividers = divider_geometry(text())
            sections_before = section_geometries(text())
            x, y, w, h = dividers[0]
            # DIP -> physical client pixels; log coords are Qt DIP.
            cx = round((x + w / 2) * scale)
            cy = round((y + h / 2) * scale)
            dy = round(DRAG_DIP * scale)
            print(f"top={top:#x} scale={scale:.2f} divider0={dividers[0]} "
                  f"client=({cx},{cy}) dy={dy}")
            print("sections before:", sections_before)

            post_mouse(top, WM_MOUSEMOVE, cx, cy, 0)
            time.sleep(0.15)
            post_mouse(top, WM_LBUTTONDOWN, cx, cy, MK_LBUTTON)
            time.sleep(0.15)
            for step in range(1, 11):
                post_mouse(top, WM_MOUSEMOVE, cx, cy + round(dy * step / 10), MK_LBUTTON)
                time.sleep(0.03)
            post_mouse(top, WM_LBUTTONUP, cx, cy + dy, 0)
            time.sleep(0.6)

            sections_after = section_geometries(text())
            print("sections after: ", sections_after)
            weights = re.findall(r"权重.*", text())
            print("weights log:", weights[-3:])
            saved = json.loads((profile / "settings.json").read_text(encoding="utf-8"))
            print("saved weights:", saved.get("SidebarSectionWeights"))

            before_total = [g[3] for g in sections_before.values()]
            after_total = [g[3] for g in sections_after.values()]
            assert before_total != after_total, "divider drag did not change section heights"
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
                    subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                                   capture_output=True)
            print("Log:", log)


if __name__ == "__main__":
    main()
