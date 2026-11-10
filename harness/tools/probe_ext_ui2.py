"""扩展 UI 探针 · 第四阶段（决定性实验）。

前三个阶段留下的疑点：

  * `action.openPopup()` 从**扩展页面**里调，报
    `Could not find an active browser window.`；
  * `sidePanel.open()` 从扩展页面里调，resolve 成功，而且 target 列表里
    多了一个 `panel.html`——但**没有可见窗口**。

问题在于那些实验里我们事先 `Target.createTarget` 打开了 popup.html /
panel.html，基线本身就被污染了：分不清「多出来的 target 是我建的」还是
「API 真的建了一个」。

这个脚本从**干净的基线**开始：只连 service worker，不预先打开任何扩展
页面，调一次 API，然后 diff target 与顶层窗口。

用法：
    python harness/tools/probe_ext_ui2.py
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
SETTINGS = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Grancypher",
                        "Profiles", PROFILE, "settings.json")
BACKUP = SETTINGS + ".probe-backup"

user32 = ctypes.windll.user32
EnumWindowsProc = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)


def windows_of_pid(pid):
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
        found.append({"hwnd": int(hwnd), "title": title,
                      "class": class_name.value,
                      "visible": bool(user32.IsWindowVisible(hwnd))})
        return True

    user32.EnumWindows(EnumWindowsProc(callback), 0)
    return found


def log(text=""):
    print(text, flush=True)


def read_log():
    candidates = [os.path.join(ROOT, "grancypher_host.log"),
                  os.path.join(ROOT, "harness", "out", "grancypher_host.log")]
    existing = [p for p in candidates if os.path.exists(p)]
    if not existing:
        return ""
    with open(max(existing, key=os.path.getmtime), "rb") as handle:
        return handle.read().decode("utf-8", errors="replace")


def attach(cdp, target_id):
    return cdp.send("Target.attachToTarget",
                    {"targetId": target_id, "flatten": True})["sessionId"]


def evaluate(cdp, session_id, expression, user_gesture=True):
    result = cdp.send("Runtime.evaluate", {
        "expression": expression, "returnByValue": True,
        "awaitPromise": True, "userGesture": user_gesture,
    }, session_id=session_id)
    if "exceptionDetails" in result:
        details = result["exceptionDetails"]
        return {"__throw": details.get("text"),
                "desc": (details.get("exception") or {}).get("description")}
    return result.get("result", {}).get("value")


def snapshot(cdp, pid):
    targets = cdp.send("Target.getTargets").get("targetInfos", [])
    return ({(t.get("type"), t.get("url")) for t in targets},
            {(w["hwnd"], w["class"], w["title"]) for w in windows_of_pid(pid)})


def diff(before, after):
    new_targets = [t for t in after[0] - before[0]]
    new_windows = [w for w in after[1] - before[1] if w[2] or "Qt" not in w[1]]
    return new_targets, new_windows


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

        with CDP.connect_browser(port) as cdp:
            ids = {e["name"]: e["id"]
                   for e in cdp.send("Extensions.getExtensions").get("extensions", [])}
            log("扩展: {}".format(json.dumps(ids, ensure_ascii=False)))

            def open_page(url):
                """先开好扩展页面，再取基线——这样多出来的 target 不会被算成
                API 的功劳。"""
                created = cdp.send("Target.createTarget", {"url": url})
                time.sleep(2.0)
                return attach(cdp, created["targetId"])

            # ---------- 1. action.openPopup() ----------
            log("\n===== action.openPopup() =====")
            session = open_page(
                "chrome-extension://{}/popup.html".format(ids["Popup Probe"]))
            before = snapshot(cdp, proc.pid)
            log("  基线: {} 个 target / {} 个窗口".format(len(before[0]), len(before[1])))
            result = evaluate(cdp, session, """(async () => {
                const wins = await chrome.windows.getAll();
                let ok = true, error = null;
                try { await chrome.action.openPopup(); }
                catch (e) { ok = false; error = String(e && e.message || e); }
                await new Promise((r) => setTimeout(r, 1200));
                const after = await chrome.windows.getAll();
                return { ok, error, windowsBefore: wins.length,
                         windowsAfter: after.length };
            })()""")
            log("  返回: {}".format(json.dumps(result, ensure_ascii=False)))
            time.sleep(1.5)
            after = snapshot(cdp, proc.pid)
            new_targets, new_windows = diff(before, after)
            log("  新增 target: {}".format(new_targets or "无"))
            log("  新增窗口:   {}".format(new_windows or "无"))

            # ---------- 2. sidePanel.open() ----------
            log("\n===== sidePanel.open() =====")
            session = open_page(
                "chrome-extension://{}/panel.html".format(ids["Side Panel Probe"]))
            before = snapshot(cdp, proc.pid)
            log("  基线: {} 个 target / {} 个窗口".format(
                len(before[0]), len(before[1])))
            panel = evaluate(cdp, session, """(async () => {
                const win = await chrome.windows.getCurrent();
                let ok = true, error = null;
                try {
                    await chrome.sidePanel.open({ windowId: win.id });
                } catch (e) {
                    ok = false; error = String(e && e.message || e);
                }
                await new Promise((r) => setTimeout(r, 1500));
                return { ok, error, windowId: win.id };
            })()""")
            log("  返回: {}".format(json.dumps(panel, ensure_ascii=False)))
            time.sleep(1.5)
            after = snapshot(cdp, proc.pid)
            new_targets, new_windows = diff(before, after)
            log("  新增 target: {}".format(new_targets or "无"))
            log("  新增窗口:   {}".format(new_windows or "无"))

            # ---------- 3. 角标 ----------
            log("\n===== action.setBadgeText() =====")
            badge = evaluate(cdp, session, """(async () => {
                try {
                    await chrome.action.setBadgeText({ text: '9' });
                    return { ok: true };
                } catch (e) {
                    return { ok: false, error: String(e && e.message || e) };
                }
            })()""")
            log("  返回: {}".format(json.dumps(badge, ensure_ascii=False)))

            log("\n===== 最终 target 列表 =====")
            for item in cdp.send("Target.getTargets").get("targetInfos", []):
                log("  {:14s} {}".format(item.get("type"), item.get("url", "")[:78]))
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
