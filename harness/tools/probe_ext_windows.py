"""扩展 UI 探针 · 第三阶段：`openPopup()` 到底有没有画出东西。

前两个阶段已经确认：

  * 扩展能装、SW 能跑、扩展页面能渲染、content script 能注入；
  * `chrome.action.openPopup()` 与 `chrome.sidePanel.open()` 的 Promise
    **都 resolve 了**（没有报错）。

但「Promise resolve」不等于「界面上真的弹出来了」——没有浏览器 UI 时，
Chromium 里这类调用很可能走进一个空实现直接返回成功。判断办法只有一个：
**数一下进程的顶层窗口有没有多出来一个**。

这里用 EnumWindows 按 PID 过滤，在调用前后各数一次。`print_window.py`
只能截「已经知道类名」的窗口，回答不了「有没有新窗口」。

用法：
    python harness/tools/probe_ext_windows.py
"""

from __future__ import annotations

import ctypes
import ctypes.wintypes as wt
import json
import os
import re
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "harness", "tools"))

from cdp import CDP  # noqa: E402

EXE = os.path.join(ROOT, "harness", "out", "grancypher_qt.exe")
PROFILE = "Test"
EXT_DIRS = [r"D:\tmp\ext-test\popup-probe", r"D:\tmp\ext-test\sidepanel-probe"]
PROFILE_DIR = os.path.join(os.environ.get("LOCALAPPDATA", ""),
                           "Grancypher", "Profiles", PROFILE)
SETTINGS = os.path.join(PROFILE_DIR, "settings.json")
BACKUP = SETTINGS + ".probe-backup"

user32 = ctypes.windll.user32
EnumWindowsProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)


def windows_of_pid(pid: int):
    found = []

    def callback(hwnd, _):
        owner = wt.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid:
            return True
        length = user32.GetWindowTextLengthW(hwnd)
        title = ""
        if length:
            buffer = ctypes.create_unicode_buffer(length + 1)
            user32.GetWindowTextW(hwnd, buffer, length + 1)
            title = buffer.value
        class_name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, class_name, 256)
        found.append({
            "hwnd": int(hwnd),
            "title": title,
            "class": class_name.value,
            "visible": bool(user32.IsWindowVisible(hwnd)),
        })
        return True

    user32.EnumWindows(EnumWindowsProc(callback), 0)
    return found


def log(text=""):
    print(text, flush=True)


def read_log():
    candidates = [
        os.path.join(ROOT, "grancypher_host.log"),
        os.path.join(ROOT, "harness", "out", "grancypher_host.log"),
    ]
    existing = [p for p in candidates if os.path.exists(p)]
    if not existing:
        return ""
    with open(max(existing, key=os.path.getmtime), "rb") as handle:
        return handle.read().decode("utf-8", errors="replace")


def attach(cdp, target_id):
    return cdp.send("Target.attachToTarget",
                    {"targetId": target_id, "flatten": True})["sessionId"]


def evaluate(cdp, session_id, expression, user_gesture=False):
    result = cdp.send("Runtime.evaluate", {
        "expression": expression,
        "returnByValue": True,
        "awaitPromise": True,
        "userGesture": user_gesture,
    }, session_id=session_id)
    if "exceptionDetails" in result:
        details = result["exceptionDetails"]
        return {"__throw": details.get("text"),
                "desc": (details.get("exception") or {}).get("description")}
    return result.get("result", {}).get("value")


def main():
    shutil.copyfile(SETTINGS, BACKUP)
    with open(SETTINGS, encoding="utf-8") as handle:
        data = json.load(handle)
    data["ExtensionFolders"] = EXT_DIRS
    with open(SETTINGS, "w", encoding="utf-8") as handle:
        json.dump(data, handle, ensure_ascii=False, indent=4)

    offset = len(read_log())
    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_NO_CHANGELOG"] = "1"
    proc = subprocess.Popen([EXE, "--profile", PROFILE], cwd=ROOT, env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        deadline = time.time() + 90
        while time.time() < deadline and "扩展加载结束" not in read_log()[offset:]:
            time.sleep(0.5)
        time.sleep(1.5)

        port = int(re.findall(r"调试端口: (\d+)", read_log()[offset:])[-1])
        log("调试端口 {}".format(port))

        with CDP.connect_browser(port) as cdp:
            ids = {e["name"]: e["id"]
                   for e in cdp.send("Extensions.getExtensions").get("extensions", [])}
            log("扩展: {}".format(ids))
            popup_id = ids.get("Popup Probe")
            panel_id = ids.get("Side Panel Probe")

            base = windows_of_pid(proc.pid)
            log("\n基线窗口 {} 个:".format(len(base)))
            for item in base:
                log("  {:<42s} {} vis={}".format(item["class"], item["title"][:32],
                                                 item["visible"]))

            created = cdp.send("Target.createTarget", {
                "url": "chrome-extension://{}/popup.html".format(popup_id)})
            time.sleep(1.5)
            session = attach(cdp, created["targetId"])
            result = evaluate(cdp, session, """(async () => {
                const before = await chrome.windows.getAll();
                let ok = true, error = null;
                try { await chrome.action.openPopup(); }
                catch (e) { ok = false; error = String(e && e.message || e); }
                await new Promise((r) => setTimeout(r, 1200));
                const after = await chrome.windows.getAll();
                return { ok, error, before: before.length, after: after.length };
            })()""", user_gesture=True)
            log("\naction.openPopup(): {}".format(
                json.dumps(result, ensure_ascii=False)))

            time.sleep(1.5)
            now = windows_of_pid(proc.pid)
            log("\n调用后窗口 {} 个:".format(len(now)))
            for item in now:
                log("  {:<42s} {} vis={}".format(item["class"], item["title"][:32],
                                                 item["visible"]))
            known = {item["hwnd"] for item in base}
            fresh = [item for item in now if item["hwnd"] not in known]
            log("\n**新增顶层窗口: {}**".format(
                json.dumps(fresh, ensure_ascii=False) if fresh else "无"))

            # 侧边栏
            created = cdp.send("Target.createTarget", {
                "url": "chrome-extension://{}/panel.html".format(panel_id)})
            time.sleep(1.5)
            session = attach(cdp, created["targetId"])
            panel = evaluate(cdp, session, """(async () => {
                const win = await chrome.windows.getCurrent();
                let ok = true, error = null;
                try { await chrome.sidePanel.open({ windowId: win.id }); }
                catch (e) { ok = false; error = String(e && e.message || e); }
                return { ok, error };
            })()""", user_gesture=True)
            log("\nsidePanel.open(): {}".format(
                json.dumps(panel, ensure_ascii=False)))

            time.sleep(1.5)
            now2 = windows_of_pid(proc.pid)
            known2 = {item["hwnd"] for item in now}
            fresh2 = [item for item in now2 if item["hwnd"] not in known2]
            log("侧栏调用后新增窗口: {}".format(
                json.dumps(fresh2, ensure_ascii=False) if fresh2 else "无"))

            targets = cdp.send("Target.getTargets").get("targetInfos", [])
            log("\n所有 target:")
            for item in targets:
                log("  {:14s} {}".format(item.get("type"), item.get("url", "")[:80]))
        return 0
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
        shutil.copyfile(BACKUP, SETTINGS)
        os.remove(BACKUP)


if __name__ == "__main__":
    sys.exit(main())
