"""Extension manager: Grancypher-style list and detail page.

Starts the host with the debug hook that opens the manager. Checks the custom
page, geometry and opacity for default selection and details, then closes a
third instance as soon as the auxiliary browser is requested.

Usage: python harness/tools/probe_extension_manager.py [--binary path]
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
from ctypes import wintypes
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, window_scale)
from probe_bookmark_bar import (  # noqa: E402
    WM_CLOSE, find_window, set_topmost, window_rect)
from probe_extension_window_model import CDP, evaluate, wait_for  # noqa: E402
from probe_sidebar_bookmarks import Handler, capture_composed  # noqa: E402

TITLE = "Grancypher · 扩展程序"


def window_alpha(hwnd):
    get_attributes = ctypes.WinDLL("user32").GetLayeredWindowAttributes
    get_attributes.argtypes = [wintypes.HWND, ctypes.c_void_p,
                               ctypes.POINTER(wintypes.BYTE), ctypes.c_void_p]
    get_attributes.restype = wintypes.BOOL
    alpha = wintypes.BYTE()
    if get_attributes(hwnd, None, ctypes.byref(alpha), None):
        return alpha.value
    return 255


def run(binary, run_dir, port, mode, name, *, early_exit=False):
    work = run_dir / name
    profile = work / f"Grancypher/Profiles/{name}"
    profile.mkdir(parents=True)
    opacity = 0.7 if mode == "details" else 1.0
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
        "WindowOpacity": opacity,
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
        if early_exit:
            wait_for(lambda: "辅助浏览器请求已发出" in text(), timeout=10,
                     what="extension manager browser request")
            close_window(process.pid)
            code = process.wait(timeout=20)
            assert code == 0, f"host exited 0x{code & 0xffffffff:08x}"
            assert "辅助=0 正在关闭的辅助=0" in log.read_text(
                encoding="utf-8", errors="replace")
            print(name, "host exit:", code)
            return

        debug_port = int(re.search(r"调试端口: (\d+)", text())[1])
        manager = wait_for(lambda: find_window(process.pid, TITLE), timeout=20)
        with CDP.connect_browser(debug_port) as cdp:
            def manager_target():
                targets = cdp.send("Target.getTargets")["targetInfos"]
                return next((target for target in targets
                             if target["url"] == "chrome://extensions/"), None)

            target = wait_for(manager_target, timeout=10, what="extension manager page")
            session = cdp.send("Target.attachToTarget", {
                "targetId": target["targetId"], "flatten": True,
            })["sessionId"]
            wait_for(lambda: evaluate(cdp, session, """(() => {
                const root = document.querySelector('#grancypher-ext-manager');
                const nativePage = document.querySelector('extensions-manager');
                return !!root?.querySelector('.gcm-item.selected') &&
                    !!root.querySelector('.gcm-hero-title') &&
                    !!nativePage && getComputedStyle(nativePage).display === 'none';
            })()"""), timeout=10, what="rendered custom extension list and details")
        log_text = text()
        assert "CreateAuxBrowser 参数不合法" not in log_text, log_text
        assert "扩展管理页加载失败" not in log_text, log_text
        wait_for(lambda: abs(window_alpha(manager) - round(opacity * 255)) <= 1,
                 timeout=5, what="manager at configured opacity")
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
        run(args.binary, run_dir, server.server_port, "1", "EarlyExit", early_exit=True)
    finally:
        server.shutdown()
    print("PASS: rendered extension manager, 1040x700 default geometry, configured opacity, clean shutdown")
    print("Artifacts:", run_dir)


if __name__ == "__main__":
    main()
