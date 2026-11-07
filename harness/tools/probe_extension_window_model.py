"""Extension window model regression: tabs/windows are real in CHROME runtime.

The host runs CEF with CEF_RUNTIME_STYLE_CHROME. Older notes measured alloy,
where `chrome.tabs.query({})` returns an empty array and `windows.getCurrent`
fails. In the actual shell one browser tab and one popup window exist, so
extensions that call tabs/windows must see them.

Uses isolated LOCALAPPDATA and a temporary working directory.

Usage: python harness/tools/probe_extension_window_model.py
"""
import ctypes
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from cdp import CDP  # noqa: E402

EXTENSION = ROOT / "harness/probe_extension"
GAME_HOST = "game.granbluefantasy.jp"


def close_window(pid):
    from ctypes import wintypes

    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND,
                                       wintypes.LPARAM)
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                                ctypes.POINTER(wintypes.DWORD)]
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    windows = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            windows.append(hwnd)
        return True

    user32.EnumWindows(visit, 0)
    assert windows, "No window to close"
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)


def wait_for(predicate, timeout=60, what="condition"):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError(f"Timed out waiting for {what}")


def evaluate(cdp, session_id, expression):
    result = cdp.send("Runtime.evaluate", {
        "expression": expression,
        "returnByValue": True,
        "awaitPromise": True,
    }, session_id=session_id)
    return result.get("result", {}).get("value")


def evaluate_json(cdp, session_id, expression):
    return json.loads(evaluate(cdp, session_id, expression))


def main():
    binary = Path(os.environ.get("GRANCYPHER_TEST_BINARY", str(ROOT / "harness/out/grancypher_qt.exe")))
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_ext_window_"))
    profile_dir = run / "Grancypher/Profiles/ExtWindow"
    profile_dir.mkdir(parents=True)
    (profile_dir / "settings.json").write_text(json.dumps({
        "HomeUrl": f"https://{GAME_HOST}/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
    }), encoding="utf-8")

    store_folder = profile_dir / "Default/Extensions/store-probe/1.0_0"
    shutil.copytree(EXTENSION, store_folder)
    log = run / "grancypher_host.log"
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_DISABLE_GPU="1")
    switches = [
        f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen(
            [str(binary), "--profile", "ExtWindow", *switches],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            def text():
                if process.poll() is not None:
                    raise RuntimeError(
                        f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
                return log.read_text(encoding="utf-8", errors="replace") \
                    if log.exists() else ""

            port = int(wait_for(
                lambda: (re.findall(r"调试端口: (\d+)", text()) or [""])[-1],
                what="debug port"))

            with CDP.connect_browser(port) as cdp:
                wait_for(
                    lambda: any(
                        target.get("type") == "page"
                        for target in cdp.send(
                            "Target.getTargets").get("targetInfos", [])),
                    what="browser page target")
                loaded = cdp.send("Extensions.loadUnpacked",
                                  {"path": str(store_folder).replace("\\", "/")})
                extension_id = loaded.get("id", "")
                assert extension_id, loaded

                def worker():
                    targets = cdp.send("Target.getTargets").get("targetInfos", [])
                    return next(
                        (t for t in targets
                         if t.get("type") == "service_worker"
                         and extension_id in t.get("url", "")), None)

                target = wait_for(worker, what="extension service worker")
                session = cdp.send("Target.attachToTarget", {
                    "targetId": target["targetId"], "flatten": True
                })["sessionId"]
                cdp.send("Runtime.enable", session_id=session)
                wait_for(lambda: evaluate(cdp, session,
                    "typeof chrome.tabs?.query === 'function'"),
                    what="extension worker API initialization")

                tabs = evaluate_json(
                    cdp, session,
                    "chrome.tabs.query({}).then(t => JSON.stringify(t))")
                assert len(tabs) >= 1, tabs
                tab = tabs[0]
                assert isinstance(tab.get("id"), int), tab
                assert isinstance(tab.get("windowId"), int), tab
                assert tab.get("active") is True, tab
                assert tab.get("status") in ("loading", "complete"), tab

                active = evaluate_json(
                    cdp, session,
                    "chrome.tabs.query({active:true,lastFocusedWindow:true})"
                    ".then(t => JSON.stringify(t))")
                assert [item["id"] for item in active] == [tab["id"]], active

                windows = evaluate_json(
                    cdp, session,
                    "chrome.windows.getAll({}).then(w => JSON.stringify(w))")
                assert len(windows) >= 1, windows
                window = windows[0]
                assert window.get("id") == tab["windowId"], (window, tab)
                assert window.get("type") == "popup", window
                assert window.get("focused") is True, window

                current = evaluate_json(
                    cdp, session,
                    "chrome.windows.getCurrent().then(w => JSON.stringify(w))")
                assert current.get("id") == tab["windowId"], current

                # service worker 不是 tab，Chrome 同样返回 undefined。
                assert evaluate(cdp, session, "chrome.tabs.getCurrent()") is None

                language = evaluate(cdp, session, "chrome.i18n.getUILanguage()")
                assert language, "empty UI language"

                wait_for(lambda: str(store_folder).replace('\\', '/') in
                    [f.replace('\\', '/') for f in json.loads(
                        (profile_dir / 'settings.json').read_text(encoding='utf-8')).get('ExtensionFolders', [])],
                    what='native install discovered in sidebar settings')

                # tabs.create bypasses the opener's OnBeforePopup callback.
                evaluate(cdp, session,
                    "chrome.tabs.create({url:'https://example.com/grancypher-welcome-probe'}); 'requested'")
                wait_for(lambda: '网页弹窗已创建' in text(), what='hosted extension welcome page')
                wait_for(lambda: '网页弹窗已关闭' in text(), what='unmanaged source tab closed')
                if os.environ.get('GRANCYPHER_EXPECT_NOFLASH'):
                    assert 'Chrome source frame hidden before first display' in text()
                    assert 'Chrome source frame has zero opacity before adoption' in text()

                targets = cdp.send("Target.getTargets").get("targetInfos", [])
                assert any('grancypher-welcome-probe' in t.get('url', '') for t in targets), targets

            print("PASS: extension sees one real tab and one real window")
            print("extension:", extension_id)
            print("tab:", tab["id"], "window:", tab["windowId"],
                  "status:", tab.get("status"), "lang:", language)
        finally:
            if process.poll() is None:
                close_window(process.pid)
            try:
                assert process.wait(timeout=20) == 0, "non-zero exit"
            finally:
                if process.poll() is None:
                    subprocess.run(["taskkill", "/PID", str(process.pid),
                                    "/T", "/F"], capture_output=True)

    print("Artifacts:", run)
    print("Log:", log)


if __name__ == "__main__":
    main()
