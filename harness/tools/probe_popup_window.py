"""Regression: window.open opens a shell-drawn top-level window.

GBF's Mobage login confirm is a `window.open` popup. The old version hosted it
in an independent BrowserPopupWindow, so the rewrite must not fold it into the
game pane. This probe opens a popup from a data: home page and checks that:

  * OnBeforePopup runs in window mode and hands the popup to the host window;
  * a second top-level Qt window appears (a child of the main window, but not
    clipped inside the game viewport);
  * closing that window closes the CEF popup first and then destroys the host;
  * the app still exits cleanly with no leftover browsers.

Uses isolated LOCALAPPDATA and working directory; never edits real profiles.
Usage: python harness/tools/probe_popup_window.py [path/to/grancypher_qt.exe]
"""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from cdp import CDP, _http_get

ROOT = Path(__file__).resolve().parents[2]

GWL_STYLE = -16

user32 = ctypes.WinDLL("user32")
user32.EnumWindows.argtypes = [ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND,
                                                  wintypes.LPARAM),
                               wintypes.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                            ctypes.POINTER(wintypes.DWORD)]
user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
user32.GetWindowLongW.restype = ctypes.c_long
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.IsWindow.argtypes = [wintypes.HWND]
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM,
                                wintypes.LPARAM]


def wait_for(predicate, timeout=30, what="condition"):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.1)
    raise TimeoutError("Timed out waiting for " + what)


def top_level_windows(pid):
    """Visible top-level Qt windows owned by this process."""
    windows = []

    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid:
            return True
        name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, name, 256)
        if not name.value.startswith("Qt"):
            return True
        # Owned popups report their owner from GetParent; only WS_CHILD windows
        # are actually embedded.
        if user32.GetWindowLongW(hwnd, GWL_STYLE) & 0x40000000:  # WS_CHILD
            return True
        if not user32.IsWindowVisible(hwnd):
            return True
        title = ctypes.create_unicode_buffer(512)
        user32.GetWindowTextW(hwnd, title, 512)
        rect = wintypes.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        windows.append({
            "hwnd": hwnd,
            "title": title.value,
            "rect": (rect.left, rect.top, rect.right - rect.left,
                     rect.bottom - rect.top),
        })
        return True

    user32.EnumWindows(visit, 0)
    return windows


def post_close(hwnd):
    user32.PostMessageW(hwnd, 0x0010, 0, 0)  # WM_CLOSE


def main():
    binary = Path(sys.argv[1]) if len(sys.argv) > 1 else (
        ROOT / "harness/out/grancypher_qt.exe")
    assert binary.exists(), "Build the Qt host first"

    run = Path(tempfile.mkdtemp(prefix="grancypher_popup_probe_"))
    profile = run / "Grancypher/Profiles/PopupProbe"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>popup-probe-home</title><p>popup probe</p>",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": True,
        "RuntimeLogEnabled": True,
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_CEF_POPUP="window")
    log = run / "grancypher_host.log"

    def text(check_running=True):
        if check_running and process.poll() is not None:
            raise RuntimeError(
                "Host exited early: 0x{:08x}".format(process.returncode & 0xffffffff))
        return (log.read_text(encoding="utf-8", errors="replace")
                if log.exists() else "")

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen(
            [str(binary), "--profile", "PopupProbe"],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "主框架加载完成" in text(), what="main frame load")
            port = int(re.search(r"调试端口: (\d+)", text()).group(1))
            targets = [t for t in _http_get("/json/list", port)
                       if t["type"] == "page"]
            assert len(targets) == 1, targets

            before = [w for w in top_level_windows(process.pid)
                      if "Grancypher" in w["title"]]
            assert len(before) == 1, before
            main_hwnd = before[0]["hwnd"]

            home_target = targets[0]["webSocketDebuggerUrl"]
            with CDP(home_target) as channel:
                result = channel.send("Runtime.evaluate", {
                    "expression":
                        "String(window.open('about:blank','popup-probe',"
                        "'width=520,height=420'))",
                    "userGesture": True,
                    "returnByValue": True,
                })
                assert "null" not in json.dumps(result.get("result", {})), result

            wait_for(lambda: "网页弹窗：已显示" in text(), what="popup window shown")
            wait_for(lambda: "网页弹窗 browser id=" in text(), what="popup browser")
            body = text()
            assert "mode=0" in body, "popup did not run in window mode"
            assert "弹窗已交给宿主窗口 520x420" in body, "popup features not forwarded"
            # Current shell uses a 30 DIP title bar plus two border pixels.
            assert "网页弹窗：窗口已创建 522x452" in body, "unexpected host window size"

            def popup_target():
                pages = [t for t in _http_get("/json/list", port)
                         if t["type"] == "page"
                         and t["webSocketDebuggerUrl"] != home_target]
                return pages[0] if len(pages) == 1 else None

            target = wait_for(popup_target, what="popup page target")
            with CDP(target["webSocketDebuggerUrl"]) as channel:
                result = channel.send("Runtime.evaluate", {
                    "expression":
                        "JSON.stringify({opener: !!window.opener,"
                        " self: window.opener !== window})",
                    "returnByValue": True,
                })
                opened = json.loads(result["result"]["value"])
                assert opened == {"opener": True, "self": True}, opened
                channel.send("Runtime.evaluate", {
                    "expression": "document.title='popup-title-from-page'"})

            def popup_window():
                titled = [w for w in top_level_windows(process.pid)
                          if w["title"] == "popup-title-from-page"]
                return titled[0] if len(titled) == 1 else None

            popup = wait_for(popup_window, what="popup host window title")
            assert popup["rect"][2] > 400 and popup["rect"][3] > 300, popup

            post_close(popup["hwnd"])
            wait_for(lambda: "网页弹窗：用户请求关闭" in text(),
                     what="host-close request")
            wait_for(lambda: "网页弹窗已关闭，销毁宿主窗口" in text(),
                     what="popup browser closed")
            wait_for(lambda: "网页弹窗：窗口已销毁" in text(),
                     what="host window destroyed")
            wait_for(lambda: not user32.IsWindow(popup["hwnd"]),
                     what="host window gone")

            remaining = top_level_windows(process.pid)
            assert main_hwnd in [w["hwnd"] for w in remaining], remaining
            assert popup["hwnd"] not in [w["hwnd"] for w in remaining], remaining

            post_close(main_hwnd)
            code = process.wait(timeout=20)
            assert code == 0, "exit code 0x{:08x}".format(code & 0xffffffff)
            assert "已退出" in text(False)
            print("PASS: popup opened in its own host window, closed, clean exit")
            print("Artifacts:", run)
        finally:
            if process.poll() is None:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)
            print("Log:", log)


if __name__ == "__main__":
    main()
