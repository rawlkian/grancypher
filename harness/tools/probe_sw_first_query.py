"""量一件事：SW 冷启动后的**第一次** tabs.query，外壳还来得及改写吗。

背景（docs/12 第六节）：外壳每 1 秒经角标轮询的 CDP 通路给扩展上下文投「当前页面」
垫片。扩展界面页一开就把 `active`/`lastFocusedWindow` 的活动位抢走，而叫醒 SW 的正是
那个页面自己发的消息——SW 在垫片投进去之前就把菜单算完了。实测就是那一帧还留着
「篡改猴没有访问此页面的权限」，重载才对。

这个探针验证修法的两个前提，不改产品代码：

1. 浏览器级 `Target.setAutoAttach{waitForDebuggerOnStart,flatten}` 把 worker 停在启动
   之前，`Debugger.setBreakpointByUrl(lineNumber:0)` 那一停 `chrome.tabs.query` 已经
   绑定（probe_sw_pause.py 量的），可以**同步**换掉。
2. 换掉之后，扩展自己的第一句 `tabs.query({active:true,lastFocusedWindow:true})` 经过
   这个包装：内核真实答案（raw）是那个扩展界面 tab，而扩展拿到的答案（saw）是游戏页。

冷启动和抢位者分开造，顺序是全部关键：

1. profile 里 `ExtensionFolders` 留空——外壳一个扩展都不装，就没有那每秒一轮、把 MV3
   worker 养活的角标求值，启动时机才归探针管。
2. **先**装「抢位者」扩展，让它自己 `chrome.tabs.create` 开一个扩展界面页（外壳那个
   popup / 侧栏在内核里的等价物，垫片认的是 `chrome-extension://` 前缀，不认扩展身份）。
   这一步先核对活动位真的被抢走了，否则后面测的是空气。
3. **再**挂 `Target.setAutoAttach{waitForDebuggerOnStart,flatten}`，然后装被测扩展：
   它的**第一次**启动就被停在脚本之前。趁这一停给它挂 `Debugger.setBreakpointByUrl
   (lineNumber:0)`、放行、在「第一行还没跑」的那一停同步换掉 `chrome.tabs.query`。

（踩过三条：外壳的弹窗那一下叫不醒它——每秒一轮的求值已经把 worker 养活了；
 `Target.closeTarget` 能杀 worker，但它的重启走「崩溃恢复」那条路，不触发 auto-attach，
 抓不住那一拍；`Target.createTarget` 直接开扩展页面行不通，内核不接扩展路径，target
 建出来停在 `type=other` + `about:blank`，`tabs.query` 的答案就成了 about:blank。）

两种跑法凑成一次对照：
    python harness/tools/probe_sw_first_query.py             # 装包装，看 saw 有没有被改写
    python harness/tools/probe_sw_first_query.py --no-patch  # 对照：什么都不装，看扩展第一句
                                                             # 拿到的就是扩展界面 tab（症状复现）
"""

from __future__ import annotations

import http.server
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time
import traceback

from cdp import CDP

ROOT = Path(__file__).resolve().parents[2]
GAME_HOST = "game.granbluefantasy.jp"
PROFILE = "SwFirstQuery"

EXTENSION_MANIFEST = {
    "manifest_version": 3,
    "name": "Sw First Query Probe",
    "version": "1.0",
    "permissions": ["tabs", "storage"],
    "background": {"service_worker": "background.js"},
}

# 抢位者必须是**另一个扩展**，由它自己的 SW 调 `chrome.tabs.create` 开自己的界面页。
# 两条路都试过，只有一条能用：
#   * `Target.createTarget({url: 'chrome-extension://…/popup.html'})` — 内核不接扩展页面，
#     target 建出来了但停在 `type=other` + `about:blank`，`tabs.query` 的答案就成了
#     about:blank，量不到任何有意义的东西。
#   * 让被测扩展自己开——它正被我们停在第一行，一句都还没跑，开不了。
# 所以拆成两个扩展：抢位者先正常装、正常起、自己开自己的页面（页面落地、抢走活动位），
# 然后才挂 auto-attach 装被测扩展，被测的那一次启动才是被抓住的冷启动。
COMPETITOR_MANIFEST = {
    "manifest_version": 3,
    "name": "Sw First Query Competitor",
    "version": "1.0",
    "permissions": ["tabs"],
    "action": {"default_popup": "popup.html"},
    "background": {"service_worker": "background.js"},
}

# 抢位者的 SW 什么都不做，只是「存在」——探针要在它里面求值 tabs.create，得有个上下文。
COMPETITOR_BACKGROUND_JS = """
globalThis.__competitorAlive = true;
"""

COMPETITOR_POPUP_HTML = """<!doctype html><meta charset="utf-8">
<title>Competitor</title><p>extension ui page</p>
"""

# 抢位者开完页面之后核对活动位归谁。这是「症状有没有复现」的第一道关：如果这一步
# tabs.query 的焦点答案里没有 chrome-extension://，后面的帧再怎么改也改不出结论。
MODEL_JS = """(async () => {
  const brief = list => (list || []).map(t => ({
    id: t.id, w: t.windowId, a: !!t.active, u: String(t.url || ''),
  }));
  return JSON.stringify({
    focusActive: brief(await chrome.tabs.query(
        {active: true, lastFocusedWindow: true})),
    all: brief(await chrome.tabs.query({})),
    windows: (await chrome.windows.getAll({})).map(
        w => ({id: w.id, type: w.type, focused: !!w.focused})),
  });
})()"""

OPEN_TAB_JS = (
    "(async () => { const tab = await chrome.tabs.create("
    "{url: chrome.runtime.getURL('popup.html')});"
    " return JSON.stringify({id: tab.id, url: String(tab.url || '')}); })()")

# 第一句就查「用户在看哪个页面」——真实扩展（Tampermonkey 的 getSelected）做的正是
# 这件事，所以这一句必须落在垫片范围之内，否则改了也白改。born 记 performance.timeOrigin
# （上下文创建的时刻），nonce 每次启动换一个，事后能核对这一拍到底是哪一次启动、
# 有没有吃到包装。boot 那条在 query 之前落盘，两次启动各留一对，才看得出包装装在哪一次上。
BACKGROUND_JS = """
const NONCE = String(Math.random()).slice(2, 8);
globalThis.__probeNonce = NONCE;

// 串行化写入：两条记录并发读-改-写会把前一条覆盖掉。
let chain = Promise.resolve();
function record(entry) {
  chain = chain.then(async () => {
    const stored = await chrome.storage.session.get(['probeLog']);
    const log = stored.probeLog || [];
    log.push(entry);
    await chrome.storage.session.set({probeLog: log});
  });
  return chain;
}

const brief = list => (list || []).map(tab => ({
  id: tab.id, w: tab.windowId, a: !!tab.active, u: String(tab.url || ''),
}));

chrome.runtime.onMessage.addListener((msg, sender, respond) => {
  respond({pong: true});
  return false;
});

record({
  phase: 'boot', at: Date.now(), nonce: NONCE,
  born: Math.round(performance.timeOrigin),
  patched: !!globalThis.__probeQueryPatch,
});

chrome.tabs.query({active: true, lastFocusedWindow: true}).then(async list => {
  let win = null;
  try {
    win = (await chrome.windows.getAll({})).map(
        w => ({id: w.id, type: w.type, focused: !!w.focused}));
  } catch (e) {
    win = 'ERR: ' + String((e && e.message) || e).slice(0, 60);
  }
  record({
    phase: 'query', at: Date.now(), nonce: NONCE,
    born: Math.round(performance.timeOrigin),
    patched: !!globalThis.__probeQueryPatch,
    saw: (list || []).map(tab => String(tab.url || '')),
    raw: globalThis.__probeRaw || (list || []).map(tab => String(tab.url || '')),
    detail: globalThis.__probeRawDetail || brief(list),
    win: win,
  });
});
"""

# 在第一行那一停装进去的包装。刻意**同步**换掉 tabs.query：这是「叫醒第一拍」唯一
# 可能赶得上的形状——异步先取快照再包装，扩展的第一句已经跑完了。
# __probeRaw 记内核的真实答案，返回值才是扩展看到的答案，两者分开设。
PATCH_JS = """(() => {
  const tabs = chrome.tabs;
  if (!tabs || typeof tabs.query !== 'function') return 'no-tabs-api';
  if (globalThis.__probeQueryPatch) return 'already';
  globalThis.__probeQueryPatch = true;
  globalThis.__probePatchAt = Date.now();
  const raw = tabs.query.bind(tabs);
  const isUi = tab => String((tab && tab.url) || '').indexOf('chrome-extension://') === 0;
  const isWeb = tab => /^https?:/i.test(String((tab && tab.url) || ''));
  const brief = list => (list || []).map(tab => ({
    id: tab.id, w: tab.windowId, a: !!tab.active, u: String(tab.url || ''),
  }));
  const asksCurrentPage = info =>
      !!info && (info.active !== undefined || info.lastFocusedWindow !== undefined ||
                 info.currentWindow !== undefined || info.windowId !== undefined);
  tabs.query = info => {
    const answer = raw(info);
    if (!asksCurrentPage(info)) return answer;
    return answer.then(async list => {
      globalThis.__probeRaw = (list || []).map(tab => String(tab.url || ''));
      globalThis.__probeRawDetail = brief(list);
      if (!(list || []).some(isUi)) return list;
      const web = (await raw({})).filter(tab => !isUi(tab) && isWeb(tab));
      const pick = web.filter(tab => tab.active)[0] || web[web.length - 1] || null;
      return pick ? [pick] : list;
    });
  };
  return 'patched';
})()"""

EVENTS: list = []
CLIENT: CDP | None = None
EXTENSION_ID = ""


def call(method: str, params: dict | None = None, session: str | None = None,
         timeout: float = 20.0, quiet: bool = False, client: CDP | None = None) -> dict:
    """发一条命令，同时把途中收到的事件留在 EVENTS 里。

    必须边等回复边收事件：attachedToTarget / Debugger.paused 就夹在命令回复之间，
    `CDP.send` 那种「不是我要的 id 就丢掉」会把它们扔掉。quiet 给「试一下，不行就算了」
    的调用用，失败时返回 {} 而不是抛。client 省略时用在场的那条浏览器级连接。
    """
    conn = client or CLIENT
    conn._next_id += 1
    message_id = conn._next_id
    message = {"id": message_id, "method": method, "params": params or {}}
    if session:
        message["sessionId"] = session
    conn._send_text(json.dumps(message))
    deadline = time.monotonic() + timeout
    conn._sock.settimeout(0.5)
    while time.monotonic() < deadline:
        try:
            incoming = json.loads(conn._recv_text())
        except socket.timeout:
            continue
        EVENTS.append(incoming)
        if incoming.get("id") != message_id:
            continue
        if "error" in incoming:
            if quiet:
                return {}
            raise RuntimeError("{} 失败: {}".format(method, incoming["error"]))
        return incoming.get("result", {})
    if quiet:
        return {}
    raise RuntimeError("{} 超时".format(method))


def pump_for(predicate, timeout: float, label: str, since: int = 0):
    """读帧直到 EVENTS[since:] 里有匹配的事件，否则 None。"""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for event in EVENTS[since:]:
            if predicate(event):
                return event
        try:
            CLIENT._sock.settimeout(0.5)
            EVENTS.append(json.loads(CLIENT._recv_text()))
        except socket.timeout:
            continue
    print("!! 等 {} 超时".format(label), flush=True)
    return None


def is_ours(url: str) -> bool:
    return "chrome-extension://" + EXTENSION_ID in str(url or "")


def is_worker_attach(event: dict) -> bool:
    """是否是**这个测试扩展**的 worker 起来那一条——只有它值得停住动手。"""
    if event.get("method") != "Target.attachedToTarget":
        return False
    info = event.get("params", {}).get("targetInfo", {})
    return info.get("type") == "service_worker" and is_ours(info.get("url", ""))


def wait_targets(port: int, predicate, timeout: float, label: str) -> list:
    """按 HTTP 端点等 target。/json/list 在挂 auto-attach 期间会抖（实测能直接超时），
    所以单次失败不算结论，重试到预算用完。"""
    deadline = time.monotonic() + timeout
    found: list = []
    while time.monotonic() < deadline and not found:
        try:
            found = [t for t in CDP.list_targets(port) if predicate(t)]
        except Exception as exc:  # noqa: BLE001 - 端点抖，接着等
            print("   /json/list 抖动:", repr(exc)[:90], flush=True)
        if not found:
            time.sleep(0.3)
    if not found:
        print("!! 等 {} 超时".format(label), flush=True)
    return found


def worker_target(port: int, ext_id: str = "", timeout: float = 20) -> dict:
    """某个扩展的 service worker target（按 id 认，两个扩展不会混）。"""
    ext_id = ext_id or EXTENSION_ID
    found = wait_targets(
        port, lambda t: t.get("type") == "service_worker"
        and ("chrome-extension://" + ext_id) in str(t.get("url", "")),
        timeout, "worker target " + ext_id[:8])
    return found[0] if found else {}


def evaluate_in_worker(port: int, expression: str, ext_id: str = "",
                       timeout: float = 25.0) -> dict:
    """在某个扩展**当前**的 worker 上下文里求值，走浏览器级的 flatten 会话。

    不走 /json/list 给的那条 service_worker WebSocket：实测浏览器级连接在场的同时再开那条
    会挂住（`Runtime.evaluate` 到超时都无回复），而 `Target.attachToTarget{flatten:true}` +
    sessionId 这条每次都答。外壳读扩展状态用的是后一条的变体（extension_badge.cc 每个
    target 各连各的会话，且它自己不开浏览器级连接）。
    异常原样带回来，不吞。
    """
    target = worker_target(port, ext_id)
    if not target:
        return {"error": "没有 {} 的 worker target".format(
            (ext_id or EXTENSION_ID)[:8])}
    with CDP.connect_browser(port) as client:
        attached = call("Target.attachToTarget",
                        {"targetId": target["id"], "flatten": True},
                        client=client, timeout=timeout)
        worker_session = attached.get("sessionId")
        if not worker_session:
            return {"error": "attachToTarget 没给 sessionId: " + str(attached)}
        result = call("Runtime.evaluate", {
            "expression": expression, "awaitPromise": True, "returnByValue": True},
            session=worker_session, client=client, timeout=timeout)
    if "exceptionDetails" in result:
        details = result["exceptionDetails"]
        return {"error": (details.get("description")
                          or details.get("text") or str(details))[:200]}
    return {"value": result.get("result", {}).get("value")}


PROBE_LOG_JS = ("(async () => JSON.stringify("
                "(await chrome.storage.session.get(['probeLog'])).probeLog || []))()")


def read_log(port: int) -> list:
    answer = evaluate_in_worker(port, PROBE_LOG_JS)
    if "error" in answer:
        raise AssertionError("probeLog 求值失败: " + str(answer))
    return json.loads(answer["value"])


# 读回 probeLog 之后再看一眼「现在的账本」：抢位者有没有真的落地成
# chrome-extension://…/popup.html、活动位此刻在谁身上。没有这一眼，probeLog 里那句
# about:blank 到底是「扩展问早了」还是「抢位者压根没起来」就分不开。
SNAPSHOT_JS = """(async () => {
  const tabs = await chrome.tabs.query({});
  const windows = await chrome.windows.getAll({});
  return JSON.stringify({
    tabs: tabs.map(t => ({id: t.id, w: t.windowId, a: !!t.active, u: String(t.url || '')})),
    windows: windows.map(w => ({id: w.id, type: w.type, focused: !!w.focused})),
    patched: !!globalThis.__probeQueryPatch,
    nonce: String(globalThis.__probeNonce || ''),
  });
})()"""


def snapshot(port: int) -> dict:
    answer = evaluate_in_worker(port, SNAPSHOT_JS)
    if "error" in answer:
        return {"error": str(answer)}
    return json.loads(answer["value"])


def describe(event: dict) -> str:
    info = event.get("params", {}).get("targetInfo", {})
    return "type={} id={} url={}".format(
        info.get("type"), str(info.get("targetId"))[:12],
        str(info.get("url", ""))[:64])


def pump_once() -> bool:
    """读一帧存进 EVENTS。True=读到，False=这次没读到（超时或连接断了）。"""
    try:
        CLIENT._sock.settimeout(0.4)
        EVENTS.append(json.loads(CLIENT._recv_text()))
        return True
    except socket.timeout:
        return False
    except Exception:  # noqa: BLE001 - 连接断了没什么可放的
        return False


def release_others(mark: int, wait: float = 2.0, own_session: str = "") -> int:
    """把被 waitForDebuggerOnStart 停住的**其它** target 一律放行，返回放行数。

    auto-attach 是浏览器级的：挂上之后任何新起的 target（网页、扩展界面页、内核自己的
    omnibox 弹出层）都停在启动之前。产品实现里也必须守这条纪律，否则用户开一个标签页
    就被冻住。

    只放行 own_session 以外的一切，**包括**同一个扩展的下一次启动：第二次的 targetInfo
    和第一次一模一样，按类型认会把冻住的第二次当成「我要的那个」漏掉，于是它永远不动。

    扫 EVENTS[mark:] 里所有非 own_session 的 attachedToTarget，逐个
    runIfWaitingForDebugger，再边等新事件边重复——一次命令的回复和它的 attach 事件先后
    顺序不固定，所以不能只等「第一条匹配的事件」。
    """
    released = 0
    seen = mark
    deadline = time.monotonic() + wait
    while time.monotonic() < deadline:
        for event in EVENTS[seen:]:
            if event.get("method") != "Target.attachedToTarget":
                continue
            pending = event.get("params", {}).get("sessionId")
            if not pending or pending == own_session:
                continue
            if is_worker_attach(event):
                print("   !! 又一个 worker 启动（不是我们要的那一次）:",
                      describe(event), flush=True)
            call("Runtime.runIfWaitingForDebugger", session=pending,
                 timeout=8, quiet=True)
            released += 1
            print("   放行一个非目标 target:", describe(event), flush=True)
        seen = len(EVENTS)
        pump_once()
    return released


class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):  # noqa: N802
        body = ("<title>Sw First Query</title><h1>{}</h1>".format(GAME_HOST)).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def debug_port(log: Path, deadline: float) -> int:
    port = 0
    while time.monotonic() < deadline and not port:
        if log.exists():
            found = re.findall(r"调试端口: (\d+)",
                               log.read_text(encoding="utf-8", errors="replace"))
            if found:
                port = int(found[-1])
        time.sleep(0.2)
    return port


def main(argv: list) -> int:
    global CLIENT, EXTENSION_ID

    do_patch = "--no-patch" not in argv
    work = Path(tempfile.mkdtemp(prefix="grancypher_sw_first_query_"))
    # 被测扩展：它的 SW 冷启动被抓住、装包装。
    extension = work / "ext"
    # 抢位扩展：它自己开一个扩展界面页，把「用户在看哪」这个位抢走。
    competitor = work / "competitor"
    extension.mkdir()
    competitor.mkdir()
    (extension / "manifest.json").write_text(
        json.dumps(EXTENSION_MANIFEST), encoding="utf-8")
    (extension / "background.js").write_text(BACKGROUND_JS, encoding="utf-8")
    (competitor / "manifest.json").write_text(
        json.dumps(COMPETITOR_MANIFEST), encoding="utf-8")
    (competitor / "background.js").write_text(COMPETITOR_BACKGROUND_JS, encoding="utf-8")
    (competitor / "popup.html").write_text(COMPETITOR_POPUP_HTML, encoding="utf-8")

    profile = work / "Grancypher/Profiles" / PROFILE
    profile.mkdir(parents=True)
    # ExtensionFolders 留空：外壳一个扩展都不装，就没有那每秒一轮、把 MV3 worker 养活的
    # 角标求值。测试扩展由探针自己 Extensions.loadUnpacked，第一次启动的时机才归探针管。
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "http://{}/".format(GAME_HOST),
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        "ChromeExtensionsEnabled": True,
        "ExtensionFolders": [],
        "WindowWidth": 900,
        "WindowHeight": 700,
    }), encoding="utf-8")

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    log = work / "grancypher_host.log"
    with (work / "stderr.log").open("w") as output:
        process = subprocess.Popen(
            [str((ROOT / "harness/out/grancypher_qt.exe").resolve()),
             "--profile", PROFILE,
             "--host-resolver-rules=MAP {} 127.0.0.1:{}".format(
                 GAME_HOST, server.server_port),
             "--no-proxy-server"],
            cwd=work,
            env=dict(os.environ, LOCALAPPDATA=str(work), GRANCYPHER_DISABLE_GPU="1"),
            stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)

    failures: list = []
    armed = False
    session = None
    try:
        port = debug_port(log, time.monotonic() + 40)
        assert port, "日志里没有调试端口"
        print("调试端口:", port, "模式:", "装包装" if do_patch else "对照（不装）",
              flush=True)
        # 游戏页得真的加载出来，包装里那条「换成用户在看的那个网页」才选得出来。
        game = wait_targets(port, lambda t: t.get("type") == "page"
                            and GAME_HOST in str(t.get("url", "")), 40, "游戏页 target")
        print("1. 游戏页:", game[0]["url"] if game else "没加载出来", flush=True)

        # 2) 抢位者**先于** auto-attach 装好、起好、开好自己的界面页。它得是一个导航
        #    已经落地的页面，`tabs.query` 的答案里才会有 `chrome-extension://` 那一条。
        #    这一段单独用一条临时连接做完就断开：后面 evaluate_in_worker 也要各自开连接，
        #    两条浏览器级连接同时在场没必要。
        with CDP.connect_browser(port) as CLIENT:
            comp = call("Extensions.loadUnpacked", {"path": str(competitor)},
                        timeout=30)
        CLIENT = None
        comp_id = comp["id"]
        opened = evaluate_in_worker(port, OPEN_TAB_JS, comp_id)
        print("2. 抢位者 {} 开自己的页面:".format(comp_id[:8]),
              json.dumps(opened, ensure_ascii=False), flush=True)
        if "error" in opened:
            raise AssertionError("抢位者开自己的页面失败: " + str(opened))
        time.sleep(2)
        model_answer = evaluate_in_worker(port, MODEL_JS, comp_id)
        if "error" in model_answer:
            raise AssertionError("抢位者读活动位失败: " + str(model_answer))
        model = json.loads(model_answer["value"])
        print("   活动位:", json.dumps(model.get("focusActive"), ensure_ascii=False),
              flush=True)
        print("   全部标签:", json.dumps(model.get("all"), ensure_ascii=False)[:260],
              flush=True)
        print("   窗口:", json.dumps(model.get("windows"), ensure_ascii=False),
              flush=True)
        if not [t for t in (model.get("focusActive") or [])
                if str(t.get("u", "")).startswith("chrome-extension://")]:
            failures.append("抢位者没能把活动位抢走——症状没复现，这一帧不算数"
                            "（见上面「活动位」）")

        with CDP.connect_browser(port) as CLIENT:
            # 3) 现在才挂 auto-attach，然后装被测扩展：它的**第一次**启动就被停在脚本之前。
            #    顺序反过来的话，loadUnpacked 自己就把 worker 起来了，那一拍永远抓不到。
            call("Target.setAutoAttach", {
                "autoAttach": True, "waitForDebuggerOnStart": True, "flatten": True})
            armed = True
            loaded = call("Extensions.loadUnpacked", {"path": str(extension)},
                          timeout=30)
            EXTENSION_ID = loaded["id"]
            print("3. 被测扩展装好 →", EXTENSION_ID, flush=True)

            mark = len(EVENTS)
            attached = pump_for(is_worker_attach, 30,
                                "attachedToTarget(第一次启动的 worker)", mark)
            if attached is None:
                print("   这期间收到的事件:",
                      [(e.get("method"),
                        e.get("params", {}).get("targetInfo", {}).get("type"))
                       for e in EVENTS[mark:]], flush=True)
                raise AssertionError("loadUnpacked 的第一次启动没被 auto-attach 抓住")

            session = attached["params"]["sessionId"]
            info = attached["params"]["targetInfo"]
            print("4. 冷启动被抓：", info.get("url"),
                  " waitingForDebugger=", attached["params"].get("waitingForDebugger"),
                  " type=", info.get("type"),
                  " targetId=", info.get("targetId"), flush=True)
            # 期间冒出来的其它 target（内核自己的 omnibox 弹出层等）一律放行。
            release_others(mark, 3, session)

            if not do_patch:
                call("Runtime.runIfWaitingForDebugger", session=session)
            else:
                # 5) 停在第一行：chrome 已绑定，而扩展自己的第一句还没跑。
                began = time.monotonic()
                call("Debugger.enable", session=session)
                call("Debugger.setBreakpointByUrl",
                     {"url": info["url"], "lineNumber": 0}, session=session)
                call("Runtime.runIfWaitingForDebugger", session=session)

                mark = len(EVENTS)
                paused = pump_for(
                    lambda e: e.get("method") == "Debugger.paused"
                    and e.get("params", {}).get("callFrames"),
                    15, "Debugger.paused(第一行)", mark)
                if paused is None:
                    print("   这期间收到的事件:", [e.get("method") for e in EVENTS[mark:]],
                          flush=True)
                    failures.append("第一行断点没停住")
                else:
                    frame_id = paused["params"]["callFrames"][0]["callFrameId"]

                    def at_frame(expression: str, timeout: float = 8.0):
                        # 暂停态只有 evaluateOnCallFrame 能答（Runtime.evaluate 会挂）。
                        result = call("Debugger.evaluateOnCallFrame", {
                            "callFrameId": frame_id, "expression": expression,
                            "returnByValue": True, "includeCommandLineAPI": True},
                            session=session, timeout=timeout)
                        if "exceptionDetails" in result:
                            return "<<error>> " + str(result["exceptionDetails"])[:120]
                        return result.get("result", {}).get("value")

                    print("5. 第一行那一停：reason=", paused["params"].get("reason"),
                          " frames=", json.dumps(
                              [{k: f.get(k) for k in
                                ("url", "functionName", "lineNumber")}
                               for f in paused["params"]["callFrames"]],
                              ensure_ascii=False)[:300], flush=True)
                    print("   typeof chrome=", at_frame("typeof chrome"),
                          "| typeof chrome.tabs=", at_frame("typeof chrome.tabs"),
                          "| typeof chrome.tabs.query=",
                          at_frame("typeof (chrome.tabs && chrome.tabs.query)"), flush=True)
                    print("   装包装:", at_frame(PATCH_JS), flush=True)
                    # 装完在这个上下文里读回来：证明包装和扩展第一句用的是同一个 globalThis
                    # （上一轮就是「装包装」说 patched、可扩展自己看到的 __probeQueryPatch
                    # 还是假，两头对不上）。
                    print("   装完核对：__probeQueryPatch=",
                          at_frame("String(globalThis.__probeQueryPatch)"),
                          " __probePatchAt=", at_frame("String(globalThis.__probePatchAt)"),
                          " 已被包过=",
                          at_frame("chrome.tabs.query !== undefined"), flush=True)
                    call("Debugger.resume", session=session)

                # 只量「外壳自己占用的那一段」：从 attach 到 resume。产品里抢位者早就在场
                # （就是用户点开的弹窗），不存在探针这里造 tab 的那几秒。
                frozen = (time.monotonic() - began) * 1000
                print("6. enable→resume 把这个 worker 冻了 {:.0f}ms".format(frozen),
                      flush=True)
                if frozen > 500:
                    failures.append("冻结窗口 {:.0f}ms 太长".format(frozen))

            release_others(len(EVENTS), 1, session or "")
            call("Debugger.disable", session=session, timeout=8, quiet=True)
            call("Target.detachFromTarget", {"sessionId": session}, quiet=True)
            # 关 auto-attach 要把必填字段一起发：只发 autoAttach:false 会被
            # 「waitForDebuggerOnStart 必填字段缺失」顶回来（实测 -32602）。
            call("Target.setAutoAttach", {
                "autoAttach": False, "waitForDebuggerOnStart": False, "flatten": True})
            armed = False
        CLIENT = None

        # 6) 读回扩展自己看到的答案。
        time.sleep(1.5)
        entries = read_log(port)
        for entry in entries:
            print("   {} nonce={} born={} patched={}".format(
                entry.get("phase"), entry.get("nonce"), entry.get("born"),
                entry.get("patched")), flush=True)
            if entry.get("phase") != "query":
                continue
            print("        raw={} saw={}".format(entry.get("raw"),
                                                 entry.get("saw")), flush=True)
            print("        内核答案明细={} 窗口={}".format(
                json.dumps(entry.get("detail"), ensure_ascii=False),
                json.dumps(entry.get("win"), ensure_ascii=False)), flush=True)
        print("8. 事后账本:", json.dumps(snapshot(port), ensure_ascii=False)[:400],
              flush=True)

        boots = [e for e in entries if e.get("phase") == "boot"]
        queries = [e for e in entries if e.get("phase") == "query"]
        print("   启动 {} 次（包装在其中的 {} 次生效），第一句查询 {} 次".format(
            len(boots), sum(1 for e in boots if e.get("patched")),
            len(queries)), flush=True)
        if do_patch and not any(e.get("patched") for e in boots):
            failures.append("包装没落进任何一次启动的 globalThis"
                            "（看上面「装完核对」和「装包装」两行）")
        if not queries:
            failures.append("扩展的第一句 tabs.query 一次都没落进 probeLog——"
                            "启动被别的原因打断，这一帧不算数")

        ui = [e for e in queries
              if any(str(url).startswith("chrome-extension://") for url in (e.get("raw") or []))]
        if queries and not ui:
            failures.append("没有任何一次启动的真实答案是扩展界面 tab——抢位没复现，"
                            "这一帧不算数（看上面 raw 和事后账本）")
        elif do_patch:
            hit = [e for e in ui if e.get("patched")
                   and any(GAME_HOST in str(url) for url in (e.get("saw") or []))]
            if not hit:
                failures.append("装完包装，扩展第一句拿到的还是扩展界面 tab：{}".format(
                    [e.get("saw") for e in ui]))
            else:
                print("7. 内核真实答案={} → 扩展拿到={}".format(
                    hit[0].get("raw"), hit[0].get("saw")), flush=True)
        else:
            exposed = [e for e in ui if not e.get("patched")
                       and any(str(url).startswith("chrome-extension://")
                               for url in (e.get("saw") or []))]
            if not exposed:
                failures.append("对照组里扩展第一句拿到的不是扩展界面 tab，症状没复现")
            else:
                print("7. 对照：扩展第一句拿到的就是扩展界面 tab ",
                      json.dumps(exposed[0].get("saw"), ensure_ascii=False), flush=True)
    except Exception as exc:
        failures.append("探针异常: " + repr(exc))
        # 栈直接打出来：这类探针的异常经常只是「某一步的 socket 超时」，没有行号
        # 就得把整个流程重跑一遍才知道是哪一步。
        traceback.print_exc()
    finally:
        try:
            if CLIENT is not None and armed:
                call("Target.setAutoAttach", {
                    "autoAttach": False, "waitForDebuggerOnStart": False, "flatten": True},
                     quiet=True)
        except Exception:
            pass
        subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                       capture_output=True)
        server.shutdown()

    print("Artifacts:", work, flush=True)
    if failures:
        print("FAIL:", *failures, sep="\n  - ", flush=True)
        return 1
    print("PASS: 叫醒第一拍的第一次 tabs.query 赶得上改写" if do_patch
          else "DONE（对照）", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
