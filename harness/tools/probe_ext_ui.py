"""扩展能力探针 · 第二阶段：能不能「真的弹出来」。

第一阶段（probe_extensions.py）已经确认：

  * 两个扩展都能装上，SW 都起来了；
  * 扩展自己的 html 能当普通页面渲染，chrome.* 权限齐全。

这一阶段验的是剩下的两个真问题：

  1. **content script 到底注不注入**——第一阶段是在「页面已经加载完之后」
     才装扩展的，所以 `matches` 不匹配任何一次导航，自然没注入。
     这里主动 reload 一次再看。
  2. **`chrome.action.openPopup()` / `chrome.sidePanel.open()` 会不会真的
     弹出东西**——这两个都要 browser 层创建 UI（气泡窗口 / 侧栏 webview）。
     CEF 的 CHROME + SetAsChild 模式没有浏览器 UI，预期是失败；探针只记录
     真实返回，不预设结论。

`Runtime.evaluate` 带 `userGesture: true`：这两个 API 都要求用户手势，
不加的话只会拿到 "requires a user gesture"，分不清「没权限」还是「没 UI」。

用法：
    python harness/tools/probe_ext_ui.py [--keep]
"""

from __future__ import annotations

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
EXT_DIRS = [
    r"D:\tmp\ext-test\popup-probe",
    r"D:\tmp\ext-test\sidepanel-probe",
]
PROFILE_DIR = os.path.join(os.environ.get("LOCALAPPDATA", ""),
                           "Grancypher", "Profiles", PROFILE)
SETTINGS = os.path.join(PROFILE_DIR, "settings.json")
BACKUP = SETTINGS + ".probe-backup"


def log(text=""):
    print(text, flush=True)


def find_host_log():
    candidates = [
        os.path.join(ROOT, "grancypher_host.log"),
        os.path.join(ROOT, "harness", "out", "grancypher_host.log"),
    ]
    existing = [p for p in candidates if os.path.exists(p)]
    return max(existing, key=os.path.getmtime) if existing else None


def read_log():
    path = find_host_log()
    if path is None:
        return ""
    with open(path, "rb") as handle:
        return handle.read().decode("utf-8", errors="replace")


# 日志是**追加**的，上一次运行的行还在里面。只搜本次新增的部分，
# 否则 wait_for 会被上一轮的「扩展加载结束」立刻满足，扩展其实还没装上。
LOG_OFFSET = 0


def snapshot_log_offset():
    global LOG_OFFSET
    LOG_OFFSET = len(read_log())


def read_log_delta():
    return read_log()[LOG_OFFSET:]


def wait_for(pattern, timeout=90.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if re.search(pattern, read_log_delta()):
            return True
        time.sleep(0.5)
    return False


def attach(cdp, target_id):
    return cdp.send("Target.attachToTarget",
                    {"targetId": target_id, "flatten": True})["sessionId"]


def evaluate(cdp, session_id, expression, user_gesture=False):
    params = {
        "expression": expression,
        "returnByValue": True,
        "awaitPromise": True,
        "userGesture": user_gesture,
    }
    result = cdp.send("Runtime.evaluate", params, session_id=session_id)
    if "exceptionDetails" in result:
        details = result["exceptionDetails"]
        return {"__throw": details.get("text"),
                "desc": (details.get("exception") or {}).get("description")}
    return result.get("result", {}).get("value")


def create_and_attach(cdp, url):
    created = cdp.send("Target.createTarget", {"url": url})
    time.sleep(1.5)
    return created["targetId"], attach(cdp, created["targetId"])


def list_targets(cdp):
    return cdp.send("Target.getTargets").get("targetInfos", [])


def main():
    keep = "--keep" in sys.argv
    if not os.path.exists(SETTINGS):
        log("找不到 Test 的 settings.json")
        return 2
    shutil.copyfile(SETTINGS, BACKUP)
    with open(SETTINGS, encoding="utf-8") as handle:
        data = json.load(handle)
    data["ExtensionFolders"] = EXT_DIRS
    with open(SETTINGS, "w", encoding="utf-8") as handle:
        json.dump(data, handle, ensure_ascii=False, indent=4)

    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_NO_CHANGELOG"] = "1"
    snapshot_log_offset()
    proc = subprocess.Popen([EXE, "--profile", PROFILE], cwd=ROOT, env=env,
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        if not wait_for(r"主框架加载完成"):
            log("主框架没加载完")
            return 3
        wait_for(r"扩展加载结束", 60)
        time.sleep(1.0)
        ports = re.findall(r"调试端口: (\d+)", read_log_delta())
        port = int(ports[-1])
        log("调试端口 {}".format(port))

        out = {}
        with CDP.connect_browser(port) as cdp:
            installed = cdp.send("Extensions.getExtensions")
            ids = {e["name"]: e["id"] for e in installed.get("extensions", [])}
            popup_id = ids.get("Popup Probe")
            panel_id = ids.get("Side Panel Probe")
            log("扩展 id: {}".format(ids))
            if not popup_id or not panel_id:
                log("扩展没装上，本次结论无效。日志：")
                for line in read_log_delta().splitlines():
                    if "扩展" in line:
                        log("  " + line.strip())
                return 5

            # ---- 1. content script：装完扩展后 reload 一次 ----
            page = None
            for item in list_targets(cdp):
                if item.get("type") == "page" and "granblue" in item.get("url", ""):
                    page = item
                    break
            if page is not None:
                session = attach(cdp, page["targetId"])
                cdp.send("Page.enable", {}, session_id=session)
                cdp.send("Page.reload", {"ignoreCache": False}, session_id=session)
                log("已 reload 游戏页，等 content script")
                time.sleep(6.0)
                cs = evaluate(cdp, session, """(() => ({
                    url: location.href,
                    dataset: document.documentElement.dataset.popupProbe || null,
                    marker: !!document.getElementById('popup-probe-marker'),
                    cs: window.__popupProbeCs || null,
                }))()""")
                log("\n---- reload 后的 content script ----")
                log("  " + json.dumps(cs, ensure_ascii=False)[:400])
                out["content_script_after_reload"] = cs
            else:
                log("没找到游戏页 target")

            # ---- 2. action.openPopup() ----
            log("\n---- chrome.action.openPopup() ----")
            before = {(t.get("type"), t.get("url")) for t in list_targets(cdp)}
            popup_target, popup_session = create_and_attach(
                cdp, "chrome-extension://{}/popup.html".format(popup_id))
            opened = evaluate(cdp, popup_session, """(async () => {
                const before = (await chrome.windows.getAll({populate: true})).length;
                try {
                    await chrome.action.openPopup();
                } catch (e) {
                    return { ok: false, error: String(e && e.message || e),
                             windowsBefore: before };
                }
                await new Promise((r) => setTimeout(r, 800));
                const after = await chrome.windows.getAll({populate: true});
                return { ok: true, windowsBefore: before, windowsAfter: after.length,
                         windows: after.map((w) => ({ id: w.id, type: w.type,
                             tabs: (w.tabs || []).map((t) => t.url) })) };
            })()""", user_gesture=True)
            log("  " + json.dumps(opened, ensure_ascii=False)[:600])
            time.sleep(1.0)
            after = {(t.get("type"), t.get("url")) for t in list_targets(cdp)}
            new_targets = [t for t in after - before]
            log("  新增 target: {}".format(new_targets))
            out["action_open_popup"] = opened
            out["action_open_popup_new_targets"] = list(new_targets)

            # ---- 3. sidePanel.open() ----
            log("\n---- chrome.sidePanel.open() ----")
            before = {(t.get("type"), t.get("url")) for t in list_targets(cdp)}
            panel_target, panel_session = create_and_attach(
                cdp, "chrome-extension://{}/panel.html".format(panel_id))
            panel_result = evaluate(cdp, panel_session, """(async () => {
                if (typeof chrome.sidePanel === 'undefined') {
                    return { ok: false, error: 'chrome.sidePanel 不存在' };
                }
                const win = await chrome.windows.getCurrent();
                const api = {
                    hasOpen: typeof chrome.sidePanel.open === 'function',
                    hasSetOptions: typeof chrome.sidePanel.setOptions === 'function',
                    hasSetPanelBehavior:
                        typeof chrome.sidePanel.setPanelBehavior === 'function',
                    hasGetLayout: typeof chrome.sidePanel.getLayout === 'function',
                    windowId: win.id,
                };
                try {
                    await chrome.sidePanel.open({ windowId: win.id });
                    api.ok = true;
                } catch (e) {
                    api.ok = false;
                    api.error = String(e && e.message || e);
                }
                return api;
            })()""", user_gesture=True)
            log("  " + json.dumps(panel_result, ensure_ascii=False)[:600])
            time.sleep(1.0)
            after = {(t.get("type"), t.get("url")) for t in list_targets(cdp)}
            new_targets = [t for t in after - before]
            log("  新增 target: {}".format(new_targets))
            out["side_panel_open"] = panel_result
            out["side_panel_open_new_targets"] = list(new_targets)

            # ---- 4. SW 里的 sidePanel（趁 SW 还没睡）----
            log("\n---- SW 视角 ----")
            sw = None
            for item in list_targets(cdp):
                if item.get("type") == "service_worker" and "sidepanel" in item.get("url", ""):
                    sw = item
                    break
            if sw is not None:
                session = attach(cdp, sw["targetId"])
                sw_probe = evaluate(cdp, session, """(() => ({
                    sidePanel: typeof chrome.sidePanel,
                    methods: chrome.sidePanel
                        ? Object.getOwnPropertyNames(
                              Object.getPrototypeOf(chrome.sidePanel))
                        : [],
                    keys: chrome.sidePanel ? Object.keys(chrome.sidePanel) : [],
                }))()""")
                log("  " + json.dumps(sw_probe, ensure_ascii=False)[:500])
                out["sw_side_panel"] = sw_probe
            else:
                log("  SW 已休眠（MV3 空闲 30s 后会被回收），跳过")

        path = os.path.join(ROOT, "harness", "out", "probe_ext_ui.json")
        with open(path, "w", encoding="utf-8") as handle:
            json.dump(out, handle, ensure_ascii=False, indent=2)
        log("\n结果已写入 {}".format(path))
        return 0
    finally:
        if not keep:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
            shutil.copyfile(BACKUP, SETTINGS)
            os.remove(BACKUP)
            log("已还原 settings.json")


if __name__ == "__main__":
    sys.exit(main())
