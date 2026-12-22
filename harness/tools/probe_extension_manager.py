"""Extension manager: Grancypher-style list and detail page.

Starts the host twice (default selection / details) with the debug hook that
opens the manager, checks the 1040x700 window, and captures both pages.

Usage: python harness/tools/probe_extension_manager.py [--binary path]
"""
import argparse
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, wait_for, window_scale)
from probe_bookmark_bar import (  # noqa: E402
    WM_CLOSE, find_window, set_topmost, window_rect)
from probe_sidebar_bookmarks import Handler, capture_composed  # noqa: E402

TITLE = "Grancypher · 扩展程序"


def run(binary, run_dir, port, mode, name):
    work = run_dir / name
    profile = work / f"Grancypher/Profiles/{name}"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}/a",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 60,
        "SidebarOnLeft": True,
        "BookmarkBarMode": "Integrated",
        "ExtensionFolders": [str(ROOT / "harness/probe_extension")],
        "ExtensionsDeveloperMode": True,
    }), encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(work),
               GRANCYPHER_OPEN_EXTENSION_MANAGER=mode)
    log = work / "grancypher_host.log"
    stderr = (work / "stderr.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", name],
                               cwd=work, env=env, stdout=stderr,
                               stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    try:
        wait_for(lambda: "主框架加载完成" in text())
        manager = wait_for(lambda: find_window(process.pid, TITLE), timeout=20)
        # 等内核把扩展装完、窗口里的 id/状态回填。
        time.sleep(3)
        scale = window_scale(manager)
        x, y, width, height = window_rect(manager)
        print(name, "manager size:", (width, height), "scale:", scale)
        assert abs(width / scale - 1040) <= 12, (width, scale)
        assert abs(height / scale - 700) <= 12, (height, scale)
        set_topmost(manager, True)
        capture_composed(manager).save(run_dir / f"{name}.png")
        set_topmost(manager, False)
        print(name, "captured OK")

        user32 = ctypes.WinDLL("user32")
        user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                        wintypes.WPARAM, wintypes.LPARAM]
        user32.PostMessageW(manager, WM_CLOSE, 0, 0)
        wait_for(lambda: find_window(process.pid, TITLE) is None, timeout=10)

        close_window(process.pid)
        code = process.wait(timeout=20)
        print(name, "host exit:", code)
        assert code == 0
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
    run_dir = Path(tempfile.mkdtemp(prefix="grancypher_extension_manager_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        run(args.binary, run_dir, server.server_port, "1", "Grid")
        run(args.binary, run_dir, server.server_port, "details", "Details")
    finally:
        server.shutdown()
    print("PASS: extension manager opens as a fixed 1040x700 window")
    print("Artifacts:", run_dir)


if __name__ == "__main__":
    main()
