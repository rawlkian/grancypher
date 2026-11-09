"""Regression: promote the secondary pane, navigate it, then close gracefully.

Uses isolated LOCALAPPDATA and working directory; never edits real profiles.
Usage: python harness/tools/probe_split_promotion.py
"""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

from cdp import CDP, _http_get

ROOT = Path(__file__).resolve().parents[2]


def wait_for(predicate, timeout=30):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError("Timed out waiting for split promotion regression")


def close_window(pid):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                  wintypes.WPARAM, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                              ctypes.POINTER(wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    windows = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            name = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, name, 256)
            if name.value.startswith("Qt"):
                windows.append(hwnd)
        return True

    user32.EnumWindows(visit, 0)
    assert windows, "No Qt window to close"
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)


def main():
    binary = Path(os.environ.get("GRANCYPHER_TEST_BINARY", str(ROOT / "harness/out/grancypher_qt.exe")))
    assert binary.exists(), "Build the Qt host first"
    new_on_left = os.environ.get("GRANCYPHER_TEST_SPLIT_LEFT") == "1"
    run = Path(tempfile.mkdtemp(prefix="grancypher_split_promotion_"))
    profile = run / "Grancypher/Profiles/ParitySmoke"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>split-start</title><p>Split smoke test</p>",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": True,
        "SplitViewNewPaneOnLeft": new_on_left,
        "RuntimeLogEnabled": True,
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_SPLIT_TEST="close-right" if new_on_left else "close-left")
    log = run / "grancypher_host.log"

    def text(check_running=True):
        if check_running and process.poll() is not None:
            raise RuntimeError(f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(binary), "--profile", "ParitySmoke"],
                                   cwd=run, env=env, stdout=output, stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "副窗格已提升为主窗格" in text())
            port = int(re.search(r"调试端口: (\d+)", text()).group(1))
            targets = [t for t in _http_get("/json/list", port) if t["type"] == "page"]
            assert len(targets) == 1, targets
            before = len(text())
            with CDP(targets[0]["webSocketDebuggerUrl"]) as channel:
                channel.send("Page.navigate", {
                    "url": "data:text/html,<title>promoted-navigation</title><p>OK</p>"})
                wait_for(lambda: "主窗格主框架加载完成" in text()[before:])
                before = len(text())
                channel.send("Page.reload")
                wait_for(lambda: "主窗格主框架加载完成" in text()[before:])
                result = channel.send("Runtime.evaluate", {"expression": "document.title"})
                assert "promoted-navigation" in json.dumps(result), result
            close_window(process.pid)
            assert process.wait(timeout=15) == 0
            assert "已退出" in text(False)
            print("PASS: promotion, navigation, reload, graceful shutdown")
            print("Artifacts:", run)
        finally:
            if process.poll() is None:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)
            print("Log:", log)


if __name__ == "__main__":
    main()
