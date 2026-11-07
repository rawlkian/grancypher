"""战斗页卡在 READY + 太郎贡献度不实时：一次性把三层的实际状态读出来。

只读：全程只做 Runtime.evaluate 表达式，不点击、不导航、不下断点。表达式里
只查状态（location / performance / DOM 几何 / elementFromPoint / 扩展 API
存在性 / chrome.debugger.getTargets），不写任何业务数据。

连法沿用本工程的既有通路（见 probe_page_script.py 与 extension_badge.cc
PollOnce）：从 /json/list 拿每个 target 自己的 webSocketDebuggerUrl，直连，
用完就关。外壳的角标轮询也是这么直连单 target，不会长期占着 browser 级连接。

用法：python probe_battle_ready_diag.py [端口]
端口省略时从外壳日志的「调试端口: NNNNN」读。
"""

from __future__ import annotations

import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

from cdp import CDP  # noqa: E402

OUT_DIR = os.path.join(os.path.dirname(HERE), "out")
LOG_PATH = os.path.join(OUT_DIR, "battle-ready-diag.log")
REPO_ROOT = os.path.dirname(os.path.dirname(HERE))


def port_from_log() -> int:
    """外壳日志里的调试端口（不是 9222，每次启动都换）。"""
    candidates = [
        os.path.join(OUT_DIR, "grancypher_host.log"),
        os.path.join(REPO_ROOT, "grancypher", "host", "grancypher_host.log"),
    ]
    dist_root = os.path.join(REPO_ROOT, "dist")
    existing = []
    if os.path.isdir(dist_root):
        for name in os.listdir(dist_root):
            candidate = os.path.join(dist_root, name, "Grancypher",
                                     "grancypher_host.log")
            if not os.path.exists(candidate):
                candidate = os.path.join(dist_root, name, "grancypher_host.log")
            if os.path.exists(candidate):
                existing.append(candidate)
    for path in candidates + sorted(existing, key=os.path.getmtime, reverse=True):
        if not os.path.exists(path):
            continue
        with open(path, encoding="utf-8", errors="replace") as handle:
            text = handle.read()
        marker = "调试端口: "
        idx = text.rfind(marker)
        if idx < 0:
            continue
        digits = ""
        for ch in text[idx + len(marker):]:
            if ch.isdigit():
                digits += ch
            else:
                break
        if digits:
            return int(digits)
    raise SystemExit("日志里读不到调试端口")


def evaluate(cdp: CDP, expression: str, await_promise: bool = True):
    try:
        result = cdp.send(
            "Runtime.evaluate",
            {
                "expression": expression,
                "returnByValue": True,
                "awaitPromise": await_promise,
            },
        )
    except RuntimeError as exc:
        return ("命令失败", str(exc))
    if "exceptionDetails" in result:
        return ("页面抛错", json.dumps(result["exceptionDetails"], ensure_ascii=False)[:600])
    return ("ok", result.get("result", {}).get("value"))


def report(lines: list, label: str, verdict: str, value) -> None:
    lines.append("{:<34} {:<10} {}".format(label, verdict, json.dumps(value, ensure_ascii=False, default=str)[:700]))


def probe_page(lines: list, ws_url: str) -> None:
    lines.append("")
    lines.append("=== 游戏页 ===")
    with CDP(ws_url) as page:
        checks = [
            ("location.href", "location.href", False),
            ("document.readyState", "document.readyState", False),
            ("外壳注入全局量", "({fit:typeof window.__grancypherFitGame,"
             " refit:typeof window.__grancypherRefit,"
             " crop:window.__grancypherAutoCrop,"
             " drag:window.__grancypherElementDraggingEnabled,"
             " cefQuery:typeof window.cefQuery,"
             " webview:typeof globalThis.chrome?.webview})", False),
            ("外壳注入脚本读到的活动页", "({currentPage:window.__grancypherCurrentPageUrl||null})", False),
            (
                "画布几何",
                "Array.from(document.querySelectorAll('canvas')).slice(0,4).map(c=>{"
                "const r=c.getBoundingClientRect();return {w:+r.width.toFixed(1),h:+r.height.toFixed(1),"
                "x:+r.x.toFixed(1),y:+r.y.toFixed(1),cw:c.width,ch:c.height,"
                "vis:getComputedStyle(c).visibility,op:getComputedStyle(c).opacity}})",
                False,
            ),
            (
                "视口/DPR",
                "({vw:innerWidth,vh:innerHeight,dpr:devicePixelRatio,"
                "docW:document.documentElement.clientWidth,"
                "docH:document.documentElement.clientHeight})",
                False,
            ),
            (
                "中心点的命中元素",
                "(()=>{const el=document.elementFromPoint(innerWidth/2,innerHeight/2);"
                "return el?{tag:el.tagName,id:el.id,cls:String(el.className).slice(0,60)}:null})()",
                False,
            ),
            (
                "最上层可见文本",
                "document.body.innerText.replace(/\\s+/g,' ').slice(0,220)",
                False,
            ),
            (
                "遮罩/透明层",
                "Array.from(document.querySelectorAll('body *')).filter(el=>{"
                "const s=getComputedStyle(el);const r=el.getBoundingClientRect();"
                "return (s.position==='fixed'||s.position==='absolute')"
                "&&r.width*innerHeight*r.height>0&&s.pointerEvents!=='none'"
                "&&+s.zIndex>=0&&r.width>=innerWidth*0.5&&r.height>=innerHeight*0.5})"
                ".slice(0,6).map(el=>({tag:el.tagName,id:el.id,cls:String(el.className).slice(0,50),"
                "z:getComputedStyle(el).zIndex,pe:getComputedStyle(el).pointerEvents,"
                "w:+el.getBoundingClientRect().width.toFixed(0),h:+el.getBoundingClientRect().height.toFixed(0)}))",
                False,
            ),
            (
                "已完成的 websocket 资源",
                "performance.getEntriesByType('resource')"
                ".filter(r=>r.initiatorType==='websocket'||/socket/.test(r.name))"
                ".map(r=>({n:r.name.slice(0,90),t:+r.startTime.toFixed(0),d:+r.duration.toFixed(0)}))",
                False,
            ),
            (
                "最后的若干请求",
                "performance.getEntriesByType('resource').slice(-6)"
                ".map(r=>({n:r.name.replace(/^https?:/,'').slice(0,70),t:+r.startTime.toFixed(0)}))",
                False,
            ),
            (
                "页面时间基准",
                "({now:+performance.now().toFixed(0),ns:Math.round(performance.now())})",
                False,
            ),
            (
                "jQuery/ajax 钩子",
                "({jq:typeof window.jQuery, hasAjax:!!(window.jQuery&&window.jQuery.ajaxSuccess)})",
                False,
            ),
            (
                "外壳是否改写过的痕迹",
                "({grancypherKeys:Object.keys(window).filter(k=>k.indexOf('__grancypher')===0)})",
                False,
            ),
        ]
        for label, expr, _ in checks:
            verdict, value = evaluate(page, expr)
            report(lines, label, verdict, value)

        # 再问一次时间，隔 1.2 秒：如果 performance.now 不推进，说明这个 isolate
        # 被按住了（等放行的调试暂停），而不是游戏自己的逻辑卡住。
        first = evaluate(page, "performance.now()")
        time.sleep(1.2)
        second = evaluate(page, "performance.now()")
        lines.append("")
        lines.append("JS 是否推进: {} -> {}".format(first, second))


def probe_service_worker(lines: list, ws_url: str, tarou_id: str) -> None:
    lines.append("")
    lines.append("=== 太郎 service worker ===")
    with CDP(ws_url) as sw:
        checks = [
            ("扩展 API 可用性", "({tabs:typeof chrome.tabs,debugger:typeof chrome.debugger,"
             "scripting:typeof chrome.scripting,sidePanel:typeof chrome.sidePanel,"
             "runtimeGetContexts:typeof chrome.runtime?.getContexts,"
             "webview:typeof globalThis.chrome?.webview})", False),
            ("旧版桥接函数是否还在文件里", "({isHost:typeof __grancypherTarouIsHostDebugTarget,"
             "attach:typeof __grancypherTarouDebuggerAttach,"
             "send:typeof __grancypherTarouDebuggerSendCommand})", False),
            ("外壳垫片状态", "({shim:globalThis.__grancypherExtUiShimmed,"
             "tries:globalThis.__grancypherExtUiTries})", False),
            ("chrome.debugger.getTargets()", "(async()=>{try{return "
             "(await chrome.debugger.getTargets()).map(t=>({tabId:t.tabId,url:String(t.url).slice(0,60),"
             "attached:t.attached,title:t.title}))}catch(e){return 'THROW '+String(e)}})()", True),
            ("chrome.runtime.getContexts()", "(async()=>{try{return (await chrome.runtime.getContexts({}))"
             ".map(c=>({type:c.contextType,url:String(c.documentUrl||'').slice(0,70)}))}catch(e){return 'THROW '+String(e)}})()", True),
            ("chrome.tabs.query({})", "(async()=>{try{return (await chrome.tabs.query({}))"
             ".map(t=>({id:t.id,active:t.active,url:String(t.url).slice(0,60)}))}catch(e){return 'THROW '+String(e)}})()", True),
            ("外壳有没有占着游戏页的调试会话", "(async()=>{try{const t=await chrome.debugger.getTargets();"
             "return t.filter(x=>x.attached).map(x=>x.tabId)}catch(e){return 'THROW '+String(e)}})()", True),
        ]
        for label, expr, awaits in checks:
            verdict, value = evaluate(sw, expr, awaits)
            report(lines, label, verdict, value)


def main() -> int:
    port = int(sys.argv[1]) if len(sys.argv) > 1 else port_from_log()
    lines = ["调试端口: {}".format(port), "取样时间: {}".format(time.strftime("%H:%M:%S"))]
    targets = CDP.list_targets(port)
    for target in targets:
        lines.append("target {:<16} {}".format(
            target.get("type", ""), str(target.get("url", ""))[:100]))

    game = next((t for t in targets
                 if t.get("type") == "page"
                 and str(t.get("url", "")).startswith("https://game.granbluefantasy.jp")), None)
    if game and game.get("webSocketDebuggerUrl"):
        probe_page(lines, game["webSocketDebuggerUrl"])
    else:
        lines.append("\n没找到游戏页 target（可能不在战斗页）")

    tarou_id = "llcdecegdejcjehlegmcackpcecledfn"
    sw = next((t for t in targets
               if t.get("type") == "service_worker"
               and t.get("url", "").startswith(
                   "chrome-extension://{}/background.js".format(tarou_id))), None)
    if sw and sw.get("webSocketDebuggerUrl"):
        probe_service_worker(lines, sw["webSocketDebuggerUrl"], tarou_id)
    else:
        lines.append("\n没找到太郎的 service worker target")

    text = "\n".join(lines) + "\n"
    os.makedirs(OUT_DIR, exist_ok=True)
    with open(LOG_PATH, "w", encoding="utf-8") as handle:
        handle.write(text)
    # 控制台会把 CJK 弄乱，只回显 ASCII 安全的骨架。
    for line in lines:
        safe = line.encode("ascii", "replace").decode("ascii")
        print(safe)
    print("\n完整输出: {}".format(LOG_PATH))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
