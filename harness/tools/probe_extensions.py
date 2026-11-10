"""扩展能力探针：CEF 156 到底能用到 Chrome 扩展的哪一层。

验的是三件互不相同的事，必须分开看：

  1. **扩展能不能装上**——走 CDP `Extensions.loadUnpacked`（见 docs/09）。
  2. **扩展的页面能不能渲染**——popup.html / panel.html 直接当普通页面
     打开，能渲染说明扩展的文档层是通的。
  3. **浏览器 UI 那一层能不能用**——action 气泡、侧边栏、角标。这一层由
     browser 进程的 Views UI 提供，而 CEF 的 CHROME + SetAsChild 模式
     **没有浏览器 UI**，所以预期是失败。探针只如实记录，不做假设。

用法：
    python harness/tools/probe_extensions.py [--keep]

--keep 保留进程和临时配置，方便自己接上去看。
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
LOCAL_APPDATA = os.environ.get("LOCALAPPDATA", "")
PROFILE_DIR = os.path.join(LOCAL_APPDATA, "Grancypher", "Profiles", PROFILE)
SETTINGS = os.path.join(PROFILE_DIR, "settings.json")
BACKUP = SETTINGS + ".probe-backup"


def log(text=""):
    print(text, flush=True)


def find_host_log() -> str | None:
    """宿主日志跟着工作目录走，两个位置都可能出现，取最新的那个。"""
    candidates = [
        os.path.join(ROOT, "grancypher_host.log"),
        os.path.join(ROOT, "harness", "out", "grancypher_host.log"),
    ]
    existing = [p for p in candidates if os.path.exists(p)]
    if not existing:
        return None
    return max(existing, key=os.path.getmtime)


def read_log(path: str | None) -> str:
    if path is None:
        return ""
    with open(path, "rb") as handle:
        return handle.read().decode("utf-8", errors="replace")


def wait_for(pattern: str, path_getter, timeout: float = 90.0) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if re.search(pattern, read_log(path_getter())):
            return True
        time.sleep(0.5)
    return False


def prepare_settings() -> bool:
    if not os.path.exists(SETTINGS):
        log("找不到 {}，先用 --profile {} 跑一次外壳".format(SETTINGS, PROFILE))
        return False
    shutil.copyfile(SETTINGS, BACKUP)
    with open(SETTINGS, "r", encoding="utf-8") as handle:
        data = json.load(handle)
    data["ExtensionFolders"] = EXT_DIRS
    with open(SETTINGS, "w", encoding="utf-8") as handle:
        json.dump(data, handle, ensure_ascii=False, indent=4)
    log("已把 2 个扩展写进 {} 的 ExtensionFolders".format(PROFILE))
    return True


def restore_settings() -> None:
    if os.path.exists(BACKUP):
        shutil.copyfile(BACKUP, SETTINGS)
        os.remove(BACKUP)
        log("已还原 settings.json")


def attach(cdp: CDP, target_id: str) -> str:
    result = cdp.send("Target.attachToTarget",
                      {"targetId": target_id, "flatten": True})
    return result["sessionId"]


def evaluate(cdp: CDP, session_id: str, expression: str):
    result = cdp.send("Runtime.evaluate", {
        "expression": expression,
        "returnByValue": True,
        "awaitPromise": True,
    }, session_id=session_id)
    if "exceptionDetails" in result:
        return {"__error": result["exceptionDetails"].get("text")}
    return result.get("result", {}).get("value")


def open_extension_page(cdp: CDP, url: str, label: str):
    """把扩展里的一个 html 当普通页面打开，看它能不能渲染、能不能用 chrome.*。

    注意这不是「action 气泡」——那要 browser 层建 popup 窗口，CEF 没这能力。
    这里验的是扩展文档本身。
    """
    try:
        created = cdp.send("Target.createTarget", {"url": url})
    except RuntimeError as error:
        return {"ok": False, "error": str(error)}
    target_id = created.get("targetId")
    time.sleep(1.5)
    try:
        session = attach(cdp, target_id)
    except RuntimeError as error:
        return {"ok": False, "error": "attach 失败: " + str(error)}
    info = evaluate(cdp, session, """(() => {
        const probe = window.__popupProbe || window.__sidePanelProbe || null;
        return {
            title: document.title,
            readyState: document.readyState,
            bodyLength: document.body ? document.body.innerHTML.length : -1,
            probe: probe,
            hasChromeRuntime: !!(window.chrome && chrome.runtime && chrome.runtime.id),
            runtimeId: (window.chrome && chrome.runtime && chrome.runtime.id) || null,
        };
    })()""")
    log("  [{}] {}".format(label, json.dumps(info, ensure_ascii=False)[:400]))
    return {"ok": True, "target_id": target_id, "info": info}


def main() -> int:
    keep = "--keep" in sys.argv
    if not prepare_settings():
        return 2

    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_NO_CHANGELOG"] = "1"
    log("启动外壳（--profile {}）".format(PROFILE))
    proc = subprocess.Popen([EXE, "--profile", PROFILE], cwd=ROOT, env=env,
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)

    try:
        if not wait_for(r"主框架加载完成", find_host_log):
            log("主框架没加载完，退出")
            return 3
        log("主框架已加载")

        # 扩展加载挂在「主框架加载完成」回调上，结果还要再等一轮
        if not wait_for(r"扩展加载结束", find_host_log, 60):
            log("等扩展加载超时（看下面的日志）")
        time.sleep(1.0)

        text = read_log(find_host_log())
        log("\n---- 扩展加载日志 ----")
        for line in text.splitlines():
            if "扩展" in line or "[cdp]" in line:
                log("  " + line.strip())

        port_match = re.findall(r"调试端口: (\d+)", text)
        if not port_match:
            log("日志里没有调试端口")
            return 4
        port = int(port_match[-1])
        log("\n调试端口 {}".format(port))

        results: dict = {}
        with CDP.connect_browser(port) as cdp:
            # 1. 装上了吗
            try:
                installed = cdp.send("Extensions.getExtensions")
            except RuntimeError as error:
                installed = {"error": str(error)}
            log("\n---- Extensions.getExtensions ----")
            log("  " + json.dumps(installed, ensure_ascii=False)[:800])
            results["installed"] = installed

            # 2. 有哪些 target（扩展 SW 会以 service_worker 出现）
            targets = cdp.send("Target.getTargets").get("targetInfos", [])
            log("\n---- Target.getTargets ----")
            for item in targets:
                log("  {:12s} {} {}".format(item.get("type"),
                                            item.get("url", "")[:90],
                                            item.get("title", "")[:40]))
            results["targets"] = targets

            # 3. 页面里的 content script 通不通（对照组，这一层与浏览器 UI 无关）
            page_target = None
            for item in targets:
                if item.get("type") == "page" and "granblue" in item.get("url", ""):
                    page_target = item
                    break
            if page_target is None:
                for item in targets:
                    if item.get("type") == "page":
                        page_target = item
                        break
            if page_target is not None:
                session = attach(cdp, page_target["targetId"])
                cs = evaluate(cdp, session, """(() => ({
                    dataset: document.documentElement.dataset.popupProbe || null,
                    marker: !!document.getElementById('popup-probe-marker'),
                    cs: window.__popupProbeCs || null,
                }))()""")
                log("\n---- 页面里的 content script ----")
                log("  " + json.dumps(cs, ensure_ascii=False)[:400])
                results["content_script"] = cs

            # 4. 扩展自己的页面能不能渲染
            log("\n---- 扩展页面（不是 action 气泡）----")
            ids = {}
            for item in installed.get("extensions", []):
                ids[item.get("name")] = item.get("id")
            popup_id = ids.get("Popup Probe")
            panel_id = ids.get("Side Panel Probe")
            if popup_id:
                results["popup_page"] = open_extension_page(
                    cdp, "chrome-extension://{}/popup.html".format(popup_id), "popup")
            if panel_id:
                results["panel_page"] = open_extension_page(
                    cdp, "chrome-extension://{}/panel.html".format(panel_id), "panel")

            # 5. 侧边栏 API 在 SW 里到底是什么状态
            sw_target = None
            for item in cdp.send("Target.getTargets").get("targetInfos", []):
                url = item.get("url", "")
                if item.get("type") == "service_worker" and "sidepanel" in url:
                    sw_target = item
                    break
            if sw_target is not None:
                session = attach(cdp, sw_target["targetId"])
                probe = evaluate(cdp, session, """(() => ({
                    hasSidePanel: typeof chrome.sidePanel !== 'undefined',
                    open: typeof (chrome.sidePanel && chrome.sidePanel.open) === 'function',
                    setPanelBehavior: typeof (chrome.sidePanel && chrome.sidePanel.setPanelBehavior) === 'function',
                    getLayout: typeof (chrome.sidePanel && chrome.sidePanel.getLayout) === 'function',
                }))()""")
                log("\n---- SW 里的 sidePanel ----")
                log("  " + json.dumps(probe, ensure_ascii=False))
                results["side_panel_api"] = probe
            else:
                log("\n---- SW 里的 sidePanel ----")
                log("  没找到 sidepanel 的 service_worker target")

        out = os.path.join(ROOT, "harness", "out", "probe_extensions.json")
        with open(out, "w", encoding="utf-8") as handle:
            json.dump(results, handle, ensure_ascii=False, indent=2)
        log("\n结果已写入 {}".format(out))
        return 0
    finally:
        if not keep:
            proc.terminate()
            try:
                proc.wait(timeout=10)
            except subprocess.TimeoutExpired:
                proc.kill()
            restore_settings()


if __name__ == "__main__":
    sys.exit(main())
