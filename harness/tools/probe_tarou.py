"""用真实扩展 Tarou 验一遍 CEF 的扩展能力。

和 `probe_extensions.py` 的区别：那个验的是**我们写的最小探针**（每个 API 单独
声明权限、单独探测），这个验的是**一个真在用的扩展**——它有 348 KB 的 MV3
service worker、Vite 打包的 Vue 界面、自己开 sidePanel、还要用 `chrome.debugger`
去嗅游戏请求。所以它失败的方式更接近用户实际会遇到的那种。

要回答三件事：

  1. **装得上吗**：`Extensions.loadUnpacked` 之后 SW 起没起来，有没有 import 报错。
  2. **页面里那部分通不通**：content script 注入、`inject.js` 主世界注入、它自己
     在游戏页面上画的东西。
  3. **它的界面能不能被外壳接住**：`src/views/sidePanel/main.html` 直接当普通
     扩展页面打开，看 Vue 能不能挂载、`chrome.*` 能不能用。这一条决定「外壳自绘
     侧栏」这条路对真实扩展成不成立。

用法：
    python harness/tools/probe_tarou.py [--keep]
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
EXT_DIR = r"D:\ProgramDesign\Chrome-Extension-Tarou"
PANEL_PATH = "src/views/sidePanel/main.html"
POPUP_PATH = "src/views/popup/main.html"

PROFILE_DIR = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Grancypher",
                           "Profiles", PROFILE)
SETTINGS = os.path.join(PROFILE_DIR, "settings.json")
BACKUP = SETTINGS + ".tarou-backup"

RESULTS: dict = {}


def log(text: str = "") -> None:
    print(text, flush=True)


# ---------------------------------------------------------------- 日志（增量）

_LOG_OFFSET = 0
_LOG_PATH: str | None = None


def host_log() -> str | None:
    global _LOG_PATH
    candidates = [
        os.path.join(ROOT, "grancypher_host.log"),
        os.path.join(ROOT, "harness", "out", "grancypher_host.log"),
    ]
    existing = [p for p in candidates if os.path.exists(p)]
    if not existing:
        return None
    _LOG_PATH = max(existing, key=os.path.getmtime)
    return _LOG_PATH


def log_delta() -> str:
    """只读本次启动之后新增的部分。

    日志是追加的，整篇搜「扩展加载结束」必然命中上一轮的行 —— 上一版探针就
    因为这个把「扩展还没装上」当成了「已装上」。
    """
    if _LOG_PATH is None or not os.path.exists(_LOG_PATH):
        return ""
    with open(_LOG_PATH, "rb") as handle:
        handle.seek(_LOG_OFFSET)
        return handle.read().decode("utf-8", errors="replace")


def wait_for(pattern: str, timeout: float = 120.0) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if re.search(pattern, log_delta()):
            return True
        time.sleep(0.5)
    return False


# ---------------------------------------------------------------- 配置

def prepare_settings() -> bool:
    if not os.path.exists(SETTINGS):
        log("找不到 {}".format(SETTINGS))
        return False
    shutil.copyfile(SETTINGS, BACKUP)
    with open(SETTINGS, "r", encoding="utf-8-sig") as handle:
        data = json.load(handle)
    data["ExtensionFolders"] = [EXT_DIR]
    with open(SETTINGS, "w", encoding="utf-8") as handle:
        json.dump(data, handle, ensure_ascii=False, indent=2)
    log("ExtensionFolders = [{}]".format(EXT_DIR))
    return True


def restore_settings() -> None:
    if os.path.exists(BACKUP):
        shutil.copyfile(BACKUP, SETTINGS)
        os.remove(BACKUP)
        log("已还原 settings.json")


# ---------------------------------------------------------------- CDP 小工具

def attach(cdp: CDP, target_id: str) -> str:
    return cdp.send("Target.attachToTarget",
                    {"targetId": target_id, "flatten": True})["sessionId"]


def evaluate(cdp: CDP, session: str, expression: str):
    result = cdp.send("Runtime.evaluate", {
        "expression": expression,
        "returnByValue": True,
        "awaitPromise": True,
    }, session_id=session)
    if "exceptionDetails" in result:
        detail = result["exceptionDetails"]
        text = detail.get("text", "")
        if detail.get("exception"):
            text += " " + str(detail["exception"].get("description", ""))
        return {"__error": text[:400]}
    return result.get("result", {}).get("value")


def targets(cdp: CDP) -> list:
    return cdp.send("Target.getTargets").get("targetInfos", [])


def find_target(cdp: CDP, kind: str, contains: str):
    for item in targets(cdp):
        if item.get("type") == kind and contains in item.get("url", ""):
            return item
    return None


# ---------------------------------------------------------------- 各项检查

SW_PROBE = """(async () => {
  const has = (obj, key) => !!(obj && obj[key]);
  const out = {
    runtimeId: chrome.runtime.id,
    manifestName: chrome.runtime.getManifest().name,
    manifestVersion: chrome.runtime.getManifest().manifest_version,
    api: {
      storage: typeof chrome.storage !== 'undefined',
      tabs: typeof chrome.tabs !== 'undefined',
      scripting: typeof chrome.scripting !== 'undefined',
      debugger: typeof chrome.debugger !== 'undefined',
      contextMenus: typeof chrome.contextMenus !== 'undefined',
      notifications: typeof chrome.notifications !== 'undefined',
      sidePanel: typeof chrome.sidePanel !== 'undefined',
      windows: typeof chrome.windows !== 'undefined',
      alarms: typeof chrome.alarms !== 'undefined',
      webRequest: typeof chrome.webRequest !== 'undefined',
      declarativeNetRequest: typeof chrome.declarativeNetRequest !== 'undefined',
      cookies: typeof chrome.cookies !== 'undefined',
      offscreen: typeof chrome.offscreen !== 'undefined',
    },
    getContexts: typeof chrome.runtime.getContexts,
    contexts: null,
    tabsCount: null,
    sidePanelOptions: null,
    storageKeys: null,
  };
  try { out.contexts = (await chrome.runtime.getContexts({})).map(c => c.contextType + ':' + (c.documentUrl || c.tabId || '')); }
  catch (e) { out.contexts = 'ERR ' + e.message; }
  try {
    const tabs = await chrome.tabs.query({});
    out.tabsCount = tabs.length;
    const rows = [];
    for (const t of tabs) {
      try {
        const o = await chrome.sidePanel.getOptions({ tabId: t.id });
        rows.push({ id: t.id, url: (t.url || '').slice(0, 60), path: o.path || null, enabled: o.enabled });
      } catch (e) { rows.push({ id: t.id, url: (t.url || '').slice(0, 60), err: e.message }); }
    }
    out.sidePanelOptions = rows;
  } catch (e) { out.sidePanelOptions = 'ERR ' + e.message; }
  try { out.storageKeys = Object.keys(await chrome.storage.local.get(null)).slice(0, 30); }
  catch (e) { out.storageKeys = 'ERR ' + e.message; }
  return out;
})()"""

SIDEPANEL_OPEN_PROBE = """(async () => {
  const tabs = await chrome.tabs.query({});
  const tab = tabs[0];
  if (!tab) return { error: '没有 tab' };
  try {
    await chrome.sidePanel.open({ tabId: tab.id });
    return { ok: true, tabId: tab.id };
  } catch (e) {
    return { ok: false, error: e.message };
  }
})()"""

PAGE_PROBE = """(() => {
  const root = document.documentElement;
  const markers = {};
  // Tarou 的 content script 会在页面上挂 Vue 根节点 / 自己加的 div。
  for (const el of document.querySelectorAll('[id],[class]')) {
    const id = el.id || '';
    const cls = typeof el.className === 'string' ? el.className : '';
    if (/tarou|gbf|combat|panel|assist/i.test(id + ' ' + cls)) {
      markers[(id || cls).slice(0, 40)] = el.tagName;
      if (Object.keys(markers).length > 12) break;
    }
  }
  return {
    url: location.href.slice(0, 90),
    title: document.title.slice(0, 60),
    readyState: document.readyState,
    hasJQuery: typeof window.jQuery !== 'undefined',
    // content script 在隔离世界，主世界看不到它的变量，只能看它改的 DOM
    injectedNodes: markers,
    bodyLength: document.body ? document.body.innerHTML.length : -1,
  };
})()"""

PANEL_PROBE = """(() => {
  const app = document.getElementById('app');
  return {
    title: document.title,
    readyState: document.readyState,
    hasChromeRuntime: !!(window.chrome && chrome.runtime && chrome.runtime.id),
    runtimeId: (window.chrome && chrome.runtime && chrome.runtime.id) || null,
    appChildren: app ? app.children.length : -1,
    appHtmlLength: app ? app.innerHTML.length : -1,
    appText: app ? (app.innerText || '').replace(/\\s+/g, ' ').slice(0, 200) : null,
    bodyClass: document.body ? document.body.className : null,
    errors: window.__tarouErrors || null,
  };
})()"""


def main() -> int:
    keep = "--keep" in sys.argv
    # /IM 是按镜像名杀，等于「谁在跑就杀谁」——用户发行包里的产物同名，正在玩的那
    # 一份会被一起干掉。只杀探针产物目录（harness/out）里起的那些。
    from probe_embed import owned_pids  # noqa: PLC0415
    for pid in sorted(owned_pids()):
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(pid)],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1)

    if not prepare_settings():
        return 2

    host_log()
    global _LOG_OFFSET
    _LOG_OFFSET = os.path.getsize(_LOG_PATH) if _LOG_PATH else 0

    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_NO_CHANGELOG"] = "1"
    log("启动外壳（--profile {}）".format(PROFILE))
    proc = subprocess.Popen([EXE, "--profile", PROFILE], cwd=ROOT, env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)

    try:
        if not wait_for(r"主框架加载完成"):
            log("主框架没加载完（多半是代理没起来），日志尾部：")
            log("\n".join(log_delta().splitlines()[-15:]))
            return 3
        log("主框架已加载")
        if not wait_for(r"扩展加载结束", 90):
            log("等「扩展加载结束」超时")
        time.sleep(2.0)

        text = log_delta()
        log("\n---- 扩展加载日志 ----")
        for line in text.splitlines():
            if "扩展" in line or "[cdp]" in line:
                log("  " + line.strip())

        ports = re.findall(r"调试端口: (\d+)", text)
        if not ports:
            log("日志里没有调试端口")
            return 4
        port = int(ports[-1])
        log("\n调试端口 {}".format(port))

        with CDP.connect_browser(port) as cdp:
            # 1. 装上了吗
            try:
                installed = cdp.send("Extensions.getExtensions")
            except RuntimeError as error:
                installed = {"error": str(error)}
            RESULTS["installed"] = installed
            log("\n---- Extensions.getExtensions ----")
            ext_id = None
            for item in installed.get("extensions", []):
                log("  {:28s} v{:8s} {}".format(item.get("name", ""),
                                                item.get("version", ""),
                                                item.get("id", "")))
                if item.get("name") == "Tarou":
                    ext_id = item.get("id")
            if ext_id is None:
                log("  没装到 Tarou，后面没法测")
                return 5
            log("  Tarou id = {}".format(ext_id))

            # 2. target 列表
            listing = targets(cdp)
            RESULTS["targets"] = [
                {"type": t.get("type"), "url": t.get("url", "")[:120],
                 "title": t.get("title", "")[:40]} for t in listing]
            log("\n---- Target.getTargets ----")
            for item in listing:
                log("  {:14s} {:90s} {}".format(item.get("type"),
                                                item.get("url", "")[:90],
                                                item.get("title", "")[:30]))

            # 3. service worker 里到底有什么
            sw = find_target(cdp, "service_worker", ext_id)
            if sw is None:
                log("\n---- SW ----")
                log("  没找到 Tarou 的 service_worker target（可能已被回收）")
                RESULTS["sw"] = None
            else:
                session = attach(cdp, sw["targetId"])
                info = evaluate(cdp, session, SW_PROBE)
                RESULTS["sw"] = info
                log("\n---- SW 自述 ----")
                log(json.dumps(info, ensure_ascii=False, indent=2)[:2400])

                opened = evaluate(cdp, session, SIDEPANEL_OPEN_PROBE)
                RESULTS["side_panel_open"] = opened
                log("\n---- chrome.sidePanel.open() ----")
                log("  " + json.dumps(opened, ensure_ascii=False))

            # 4. 游戏页面里的 content script
            page = find_target(cdp, "page", "granbluefantasy")
            if page is None:
                page = find_target(cdp, "page", "127.0.0.1")
            if page is None:
                log("\n---- 页面 ----")
                log("  没找到游戏页面")
            else:
                session = attach(cdp, page["targetId"])
                info = evaluate(cdp, session, PAGE_PROBE)
                RESULTS["page"] = info
                log("\n---- 游戏页面 ----")
                log(json.dumps(info, ensure_ascii=False, indent=2)[:1200])

            # 5. 它的界面能不能被外壳接住
            for label, path in (("sidePanel", PANEL_PATH), ("popup", POPUP_PATH)):
                url = "chrome-extension://{}/{}".format(ext_id, path)
                log("\n---- 打开扩展页面 {} ----".format(path))
                try:
                    created = cdp.send("Target.createTarget", {"url": url})
                except RuntimeError as error:
                    log("  createTarget 失败: {}".format(error))
                    RESULTS[label] = {"ok": False, "error": str(error)}
                    continue
                time.sleep(2.5)
                session = attach(cdp, created["targetId"])
                info = evaluate(cdp, session, PANEL_PROBE)
                RESULTS[label] = {"ok": True, "info": info}
                log("  " + json.dumps(info, ensure_ascii=False)[:900])
                # 顺手截一张，落盘看效果
                try:
                    shot = cdp.send("Page.captureScreenshot", {"format": "png"},
                                    session_id=session)
                    import base64
                    out = os.path.join(ROOT, "harness", "out",
                                       "tarou_{}.png".format(label))
                    with open(out, "wb") as handle:
                        handle.write(base64.b64decode(shot["data"]))
                    log("  截图 -> {}".format(out))
                except RuntimeError as error:
                    log("  截图失败: {}".format(error))

        out = os.path.join(ROOT, "harness", "out", "probe_tarou.json")
        with open(out, "w", encoding="utf-8") as handle:
            json.dump(RESULTS, handle, ensure_ascii=False, indent=2)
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
