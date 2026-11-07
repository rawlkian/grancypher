"""F8 regression: extensions read the host bookmark tree.

The host stores bookmarks in BookmarkStore (bookmarks.json), while
`chrome.bookmarks` is backed by Chromium's native BookmarkModel. On startup the
host mirrors its tree into <profile>/Default/Bookmarks before CEF initializes.
This probe checks that a real extension service worker sees exactly that tree.

Usage: python harness/tools/probe_native_bookmarks.py
"""
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from cdp import CDP  # noqa: E402

EXTENSION = ROOT / "harness/probe_extension"
GAME_HOST = "game.granbluefantasy.jp"
ID_FOLDER = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
ID_TOP = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
ID_CHILD = "cccccccccccccccccccccccccccccccc"


def close_window(pid):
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


def main():
    binary = Path(os.environ.get("GRANCYPHER_HOST_BINARY",
                                 ROOT / "harness/out/grancypher_qt.exe"))
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_native_bookmarks_"))
    profile_dir = run / "Grancypher/Profiles/NativeBm"
    profile_dir.mkdir(parents=True)

    (profile_dir / "settings.json").write_text(json.dumps({
        "HomeUrl": f"https://{GAME_HOST}/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
    }), encoding="utf-8")
    (profile_dir / "bookmarks.json").write_text(json.dumps([
        {"Id": ID_TOP, "ParentId": None, "IsFolder": False,
         "ShowInSidebar": True, "IconSource": "", "IconText": "W",
         "IconColor": "#4c8dff", "Title": "Wiki",
         "Url": "https://gbf.wiki/"},
        {"Id": ID_FOLDER, "ParentId": None, "IsFolder": True,
         "ShowInSidebar": True, "IconSource": "", "IconText": "F",
         "IconColor": "#4c8dff", "Title": "收藏夹", "Url": ""},
        {"Id": ID_CHILD, "ParentId": ID_FOLDER, "IsFolder": False,
         "ShowInSidebar": True, "IconSource": "", "IconText": "G",
         "IconColor": "#4c8dff", "Title": "Granblue",
         "Url": "https://game.granbluefantasy.jp/"},
    ]), encoding="utf-8")

    log = run / "grancypher_host.log"
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_DISABLE_GPU="1")
    switches = [
        f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen(
            [str(binary), "--profile", "NativeBm", *switches],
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
            wait_for(lambda: "原生书签镜像: 3 条" in text(),
                     what="native bookmark mirror log")

            native_file = profile_dir / "Default/Bookmarks"
            assert native_file.is_file(), "mirror file missing"
            (run / "mirror_snapshot.json").write_bytes(native_file.read_bytes())

            with CDP.connect_browser(port) as cdp:
                # 浏览器端点先于页面出现；等首页 target 建好再装扩展，
                # 避免扩展上下文在 profile 完成初始化之前创建。
                wait_for(
                    lambda: any(
                        target.get("type") == "page"
                        for target in cdp.send(
                            "Target.getTargets").get("targetInfos", [])),
                    what="browser page target")
                loaded = cdp.send("Extensions.loadUnpacked",
                                  {"path": str(EXTENSION).replace("\\", "/")})
                extension_id = loaded.get("id", "")
                assert extension_id, loaded

                def worker():
                    targets = cdp.send("Target.getTargets").get("targetInfos", [])
                    found = next(
                        (t for t in targets
                         if t.get("type") == "service_worker"
                         and extension_id in t.get("url", "")), None)
                    return found

                target = wait_for(worker, what="extension service worker")
                session = cdp.send("Target.attachToTarget", {
                    "targetId": target["targetId"], "flatten": True
                })["sessionId"]

                tree = json.loads(evaluate(
                    cdp, session,
                    "chrome.bookmarks.getTree().then(t => JSON.stringify(t))"))
                bar = tree[0]["children"][0]
                assert bar["id"] == "1"
                assert [node["title"] for node in bar["children"]] == \
                    ["Wiki", "收藏夹"], bar["children"]
                folder = bar["children"][1]
                assert [node["title"] for node in folder["children"]] == \
                    ["Granblue"], folder
                assert folder["children"][0]["url"] == \
                    "https://game.granbluefantasy.jp/"
                for node in [bar["children"][0], folder, folder["children"][0]]:
                    assert node["id"].isdigit(), node

                search = json.loads(evaluate(
                    cdp, session,
                    "chrome.bookmarks.search({query:'Granblue'})"
                    ".then(r => JSON.stringify(r))"))
                assert [item["title"] for item in search] == ["Granblue"], search

                child_id = folder["children"][0]["id"]
                got = json.loads(evaluate(
                    cdp, session,
                    f"chrome.bookmarks.get('{child_id}')"
                    ".then(r => JSON.stringify(r))"))
                assert got[0]["url"] == "https://game.granbluefantasy.jp/", got

            print("PASS: extension reads host bookmarks")
            print("extension:", extension_id)
            print("bar:", [node["title"] for node in bar["children"]])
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
