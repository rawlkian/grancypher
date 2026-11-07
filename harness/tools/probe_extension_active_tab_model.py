"""扩展界面有没有抢走「用户正在看哪个页面」——活动标签页模型探针。

外壳把扩展的 popup / 侧栏做成**另一个 CEF browser**（extension_view.cc），
内核的窗口模型里它就是一个窗口 + 一个标签页。Tampermonkey 这类脚本管理器
判断「当前页面」用的是 `tabs.query({active:true,lastFocusedWindow:true})`，
所以只要扩展界面赢到活动位，它解析出的「当前页面」就成了自己
（chrome-extension://…/popup.html），popup 立刻显示「篡改猴没有访问此页面的
权限」。真 Chrome 里 action 气泡不是标签页、也从不抢走 focused window。

两个阶段分开跑，因为界面页有两种取焦点的方式：

  * **panel**：`CreateAuxBrowser(take_focus=false)` —— 只新建 browser，
    外壳不主动要焦点。实测它照样抢位：「新建 browser」本身就够，焦点纪律
    没用，所以修法是在内核模型外面再滤一层（给扩展界面页装 tabs/windows
    垫片，见 page_script.cc 的 `kExtensionUiShimTemplate`）。
  * **popup**：`take_focus=true` 且就绪后 `FocusAuxBrowser`。

采样同时在扩展的 service worker（后台逻辑，角标轮询走这一路）和扩展界面
页面自己（popup / 面板，TM 的 popup 就是这一路）两个上下文里跑。两个上下文
都要装垫片，但**装的时刻不一样**：界面页由内核在 document-start 注入，SW 由
角标轮询经 CDP 投（最快一轮 1.5 秒之后）。所以判定只看「哨兵已经是 true 之后
的那几次采样」——装好之前落到扩展界面是预期的，不算失败。

用法：
    python harness/tools/probe_extension_active_tab_model.py
        [--phase both|popup|panel] [--report-only]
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
import time
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from cdp import CDP  # noqa: E402
from probe_dual_pane_fit import close_window, main_window  # noqa: E402
from probe_sidebar_bookmarks import Handler  # noqa: E402

EXTENSION = ROOT / "harness/probe_extension"

# 四个问法全是扩展真实会写的样子。focusActive 就是 Tampermonkey 的那一句。
MODEL_JS = """
(async () => {
  const ask = async (fn) => {
    try {
      return (await fn() || []).map(t => ({id: t.id, w: t.windowId,
                                           a: !!t.active, u: String(t.url || '')}));
    } catch (e) { return 'ERR:' + String((e && e.message) || e).slice(0, 60); }
  };
  const out = {};
  out.all = await ask(() => chrome.tabs.query({}));
  out.focusActive = await ask(() => chrome.tabs.query(
      {active: true, lastFocusedWindow: true}));
  out.active = await ask(() => chrome.tabs.query({active: true}));
  out.current = await ask(() => chrome.tabs.query({currentWindow: true}));
  try {
    out.windows = (await chrome.windows.getAll({})).map(
        w => ({id: w.id, type: w.type, focused: !!w.focused}));
  } catch (e) { out.windows = 'ERR:' + String(e).slice(0, 60); }
  // 垫片装到哪一步：true 装上 / 'no-tabs-api' 跑了但 API 没就绪 / 'failed'
  // 自己抛了 / 'none' 整段没执行（界面页注入被拦，或 SW 那一轮还没投进来）。
  out.shim = globalThis.__grancypherExtUiShimmed === undefined
      ? 'none' : globalThis.__grancypherExtUiShimmed;
  out.shimTries = globalThis.__grancypherExtUiShimTries === undefined
      ? null : globalThis.__grancypherExtUiShimTries;
  return JSON.stringify(out);
})()
"""

# 阶段配置：env 触发外壳现成的调试入口，marker 是外壳日志里的原文，
# trigger_at 是外壳那个 QTimer 的延时（相对进程启动，只用来安排前台激活）。
PHASES = {
    "panel": {
        "env": {"GRANCYPHER_TOGGLE_SIDE_PANEL": "1"},
        "url_part": "panel.html",
        "open_marker": "扩展侧边栏已展开",
        "trigger_at": 7.0,
        "duration": 20.0,
    },
    "popup": {
        "env": {"GRANCYPHER_OPEN_EXT_POPUP": "1"},
        "url_part": "popup.html",
        "open_marker": "扩展 popup 内容就绪后显示",
        "trigger_at": 12.0,
        "duration": 26.0,
    },
}


def short(url):
    if url.startswith("chrome-extension://"):
        parts = url.split("/", 3)
        return "扩展界面/" + (parts[3] if len(parts) > 3 else "")
    return "游戏页" if url.startswith("http") else url[:24]


def fmt_tabs(value):
    if isinstance(value, str):
        return value
    return "[" + ", ".join(f"{tab['id']}:{short(tab['u'])}" for tab in value) + "]"


def fmt_windows(value):
    if isinstance(value, str):
        return value
    return "[" + ", ".join(f"{item['id']}/{item['type']}{'*' if item['focused'] else ''}"
                           for item in value) + "]"


def tab_ids(model, key):
    value = model.get(key)
    return [tab["id"] for tab in value if isinstance(tab, dict)] if isinstance(value, list) else None


def classify(model, game_tab, ui_tab):
    """focusActive 落到了谁身上。"""
    ids = tab_ids(model, "focusActive")
    if ids is None:
        return "报错"
    if not ids:
        return "空"
    if ui_tab is not None and ui_tab in ids:
        return "扩展界面"
    if game_tab is not None and ids == [game_tab]:
        return "游戏页"
    return f"其它{ids}"


def wait_debug_port(text):
    deadline = time.monotonic() + 60
    while time.monotonic() < deadline:
        found = re.findall(r"调试端口: (\d+)", text())
        if found:
            return int(found[-1])
        time.sleep(0.2)
    raise TimeoutError("没等到调试端口")


def run_phase(binary, run_dir, port, phase):
    cfg = PHASES[phase]
    work = run_dir / phase
    profile = work / "Grancypher/Profiles" / phase
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}/a",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
        "ColorMode": "Light",
        "WindowWidth": 1000,
        "WindowHeight": 800,
        "WindowX": 60,
        "WindowY": 50,
        "ExtensionFolders": [str(EXTENSION).replace("\\", "/")],
        "ExtensionsDeveloperMode": True,
    }), encoding="utf-8")
    log = work / "grancypher_host.log"
    env = dict(os.environ, LOCALAPPDATA=str(work), GRANCYPHER_DISABLE_GPU="1",
               **cfg["env"])
    stderr = (work / "stderr.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", phase], cwd=work,
                               env=env, stdout=stderr, stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    rows, markers = [], {}
    game_tab = ui_tab = None
    try:
        debug_port = wait_debug_port(text)
        print(f"[{phase}] 调试端口 {debug_port}")
        # 内核只在窗口真的是前台时转移焦点，所以打开界面之前把外壳叫到
        # 前台一次；之后不再碰——再叫一次等于把焦点还回游戏窗格，会把
        # 要测的东西盖掉。
        activate_at = [2.0, max(3.0, cfg["trigger_at"] - 3.0)]
        with CDP.connect_browser(debug_port) as cdp:
            t0 = time.monotonic()
            sessions = {}
            top = None
            while (t := time.monotonic() - t0) < cfg["duration"]:
                body = text()
                for marker in ("主框架加载完成", "辅助浏览器已创建",
                               cfg["open_marker"], "扩展 popup 已关闭"):
                    if marker not in markers and marker in body:
                        markers[marker] = t
                if activate_at and t >= activate_at[0]:
                    activate_at.pop(0)
                    top = top or main_window(process.pid)
                    if top:
                        user32 = ctypes.WinDLL("user32")
                        user32.SetForegroundWindow(top)
                        user32.BringWindowToTop(top)

                targets = cdp.send("Target.getTargets").get("targetInfos", [])
                live = {item["targetId"] for item in targets}
                sessions = {key: value for key, value in sessions.items()
                            if key in live}
                wanted = [(item["targetId"], "sw") for item in targets
                          if item.get("type") == "service_worker"
                          and item.get("url", "").startswith("chrome-extension://")]
                wanted += [(item["targetId"], "ui") for item in targets
                           if item.get("type") == "page"
                           and cfg["url_part"] in item.get("url", "")]
                for target_id, kind in wanted:
                    if target_id in sessions:
                        continue
                    session = cdp.send("Target.attachToTarget", {
                        "targetId": target_id, "flatten": True})["sessionId"]
                    cdp.send("Runtime.enable", session_id=session)
                    sessions[target_id] = (kind, session)

                for target_id, (kind, session) in sorted(
                        sessions.items(), key=lambda entry: entry[1][0]):
                    try:
                        value = cdp.send("Runtime.evaluate", {
                            "expression": MODEL_JS, "returnByValue": True,
                            "awaitPromise": True}, session_id=session,
                            timeout=8).get("result", {}).get("value")
                        model = json.loads(value)
                    except Exception as error:  # noqa: BLE001 - 采样失败只记一行
                        rows.append((t, kind, {"error": str(error)[:70]}))
                        continue
                    all_tabs = model.get("all")
                    if isinstance(all_tabs, list):
                        if game_tab is None:
                            game_tab = next((tab["id"] for tab in all_tabs
                                             if isinstance(tab, dict)
                                             and tab["u"].startswith("http")), None)
                        if ui_tab is None:
                            ui_tab = next((tab["id"] for tab in all_tabs
                                           if isinstance(tab, dict)
                                           and cfg["url_part"] in tab["u"]), None)
                    rows.append((t, kind, model))
                time.sleep(0.6)

        foreground = ""
        if top:
            foreground = "前台" if ctypes.WinDLL("user32").GetForegroundWindow() == top else "非前台"
        print(f"[{phase}] 采样 {len(rows)} 次，外壳窗口={foreground}，"
              f"游戏 tab={game_tab}，扩展界面 tab={ui_tab}")
        return report(phase, cfg, markers, rows, game_tab, ui_tab)
    finally:
        stderr.close()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=20)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)


def report(phase, cfg, markers, rows, game_tab, ui_tab):
    open_at = markers.get(cfg["open_marker"])
    print(f"[{phase}] 日志节点: " + (", ".join(
        f"{name}@{when:.1f}s" for name, when in sorted(markers.items())) or "无"))
    print(f"[{phase}] 扩展界面打开于 "
          + (f"{open_at:.1f}s" if open_at else "（没打开，本阶段无效）"))
    for kind in ("sw", "ui"):
        for label, keep in (("基线", lambda t: open_at is None or t < open_at),
                            ("开界面后", lambda t: open_at is not None and t >= open_at)):
            picked = [row for row in rows if row[1] == kind and keep(row[0])
                      and "error" not in row[2]]
            if not picked:
                continue
            first = picked[0]
            states = {classify(row[2], game_tab, ui_tab) for row in picked}
            print(f"  {kind:2s} {label:4s} t={first[0]:5.1f}→{picked[-1][0]:5.1f}s "
                  f"focusActive={fmt_tabs(first[2]['focusActive'])} "
                  f"current={fmt_tabs(first[2]['current'])} "
                  f"wins={fmt_windows(first[2]['windows'])} "
                  f"→ {'/'.join(sorted(states))}")
    if open_at is None:
        return {"phase": phase, "opened": False}
    summary = {"phase": phase, "opened": True}
    print(f"[{phase}] 逐上下文结论（垫片只认装上之后的采样：界面页在 "
          f"document-start 就有，SW 要等角标轮询投进来）：")
    verdicts = {}
    for kind in ("ui", "sw"):
        picked = [row for row in rows
                  if row[1] == kind and row[0] >= open_at and "error" not in row[2]]
        if not picked:
            print(f"  {kind}: 打开后一次都没采到 ← 本阶段无效")
            summary[kind] = "no-sample"
            verdicts[kind] = False
            continue
        # 「装上之后」才是垫片的答卷。装之前解析到扩展界面是这条路本身，
        # 拿它当失败会把注入时机的问题和过滤逻辑的问题混在一起。
        patched = [row for row in picked if row[2].get("shim") is True]
        shims = sorted({repr(row[2].get("shim")) for row in picked})
        tries = sorted({row[2].get("shimTries") for row in patched
                        if row[2].get("shimTries") is not None})
        if not patched:
            print(f"  {kind}: 垫片没装（__grancypherExtUiShimmed={shims}）← 接线断")
            summary[kind] = {"stolen": True, "shimmed": False}
            verdicts[kind] = False
            continue
        states = {classify(row[2], game_tab, ui_tab) for row in patched}
        stolen = "扩展界面" in states
        waited = patched[0][0] - open_at
        summary[kind] = {"stolen": stolen, "shimmed": True}
        verdicts[kind] = not stolen
        if stolen:
            print(f"  {kind}: 装了垫片还是被抢位（第 {tries} 拍等到 API，"
                  f"装上后 {'/'.join(sorted(states))}）← 垫片没起作用")
        else:
            print(f"  {kind}: 垫片已装（第 {tries} 拍等到 chrome.tabs，"
                  f"打开界面后 {waited:.1f}s 起），活动位在游戏页 ← 修好了")
    summary["fixed"] = all(verdicts.get(kind) is True for kind in ("ui", "sw"))
    return summary


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--phase", default="both",
                        choices=["both", "popup", "panel"])
    parser.add_argument("--report-only", action="store_true",
                        help="只报数，不把「被抢位」当失败退出")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary

    run_dir = Path(tempfile.mkdtemp(prefix="grancypher_active_tab_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    results = []
    try:
        for phase in (["panel", "popup"] if args.phase == "both" else [args.phase]):
            results.append(run_phase(args.binary, run_dir, server.server_port, phase))
    finally:
        server.shutdown()
    print("Artifacts:", run_dir)
    unfixed = [item["phase"] for item in results if not item.get("fixed")]
    not_opened = [item["phase"] for item in results if not item.get("opened")]
    if not args.report_only and (unfixed or not_opened):
        raise SystemExit(f"FAIL: 仍有上下文没修好={unfixed or '无'} "
                         f"没打开={not_opened or '无'}")
    print("DONE")


if __name__ == "__main__":
    main()
