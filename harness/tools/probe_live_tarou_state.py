"""只读量一遍用户实机上太郎眼里的 chrome.debugger 是什么样子。

为什么还要再量：受控实例（probe_tarou_native_debugger.py）量到两件事——

  A. `chrome.debugger.getTargets()` 里，网页 tab 一上来就 `attached=true`，
     太郎自己 detach 之后它还是 true。这个标志不是太郎的会话状态。
  B. 于是太郎还原后的 `Ff`（逐字复现）跳过 attach、直接 sendCommand，
     报 `Debugger is not attached to the tab with id: N.`，之后一帧都收不到。

这两条要在**用户真正在用的那个实例**上复核，因为那台机器上多窗口、多页、
角标轮询、扩展弹窗全都在跑，标志位可能是被外壳自己点亮的。

全程只读：只做 getTargets / tabs.query / fetch 自己的 background.js，
不 attach、不 detach、不 sendCommand，不动用户任何窗口。

用法：python harness/tools/probe_live_tarou_state.py
"""

from __future__ import annotations

import json
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path.insert(0, HERE)

from cdp import CDP  # noqa: E402

TAROU_ID = "llcdecegdejcjehlegmcackpcecledfn"
LOGS = [
    os.path.join(ROOT, "dist"),
    os.path.join(os.environ.get("LOCALAPPDATA", ""), "Grancypher", "Profiles", "Default"),
]
OUT = os.path.join(ROOT, "harness", "out", "live-tarou-state.log")

READ_ONLY = r"""
(async () => {
  const out = [];
  const push = (k, v) => out.push([k, typeof v === 'string' ? v : JSON.stringify(v)]);
  try {
    const src = await (await fetch(chrome.runtime.getURL('background.js'))).text();
    push('SW 里 background.js 字节', src.length);
    push('SW 里 __grancypher 次数', (src.match(/__grancypher/g) || []).length);

    const tabs = await chrome.tabs.query({});
    push('tabs.query', tabs.map(t => t.id + ':' + String(t.url || '').slice(0, 46)));

    const targets = await chrome.debugger.getTargets();
    push('getTargets 条数', targets.length);
    push('getTargets 内容', targets.map(t =>
      (t.type || '?') + ' tabId=' + t.tabId + ' attached=' + t.attached +
      ' url=' + String(t.url || '').slice(0, 40)));

    const game = tabs.filter(t => /granbluefantasy|mbga/.test(String(t.url || '')));
    push('游戏 tab', game.map(t => t.id + ':' + String(t.url).slice(0, 46)));
    for (const t of game) {
      const hit = targets.filter(x => x.tabId === t.id);
      push('游戏 tab ' + t.id + ' 在 getTargets 里',
           hit.length ? hit.map(x => 'attached=' + x.attached) : '没有这条');
    }
    push('debugger API', Object.keys(chrome.debugger).sort().join(','));
  } catch (e) {
    push('致命', 'THROW ' + String((e && e.message) || e));
  }
  return JSON.stringify(out);
})()
"""


def host_logs() -> list:
    found = []
    for root in LOGS:
        if not os.path.isdir(root):
            continue
        for dirpath, _dirs, files in os.walk(root):
            for name in files:
                if name == "grancypher_host.log":
                    p = os.path.join(dirpath, name)
                    found.append((os.path.getmtime(p), p))
    found.sort(reverse=True)
    return [p for _t, p in found]


def live_port() -> int | None:
    for path in host_logs():
        with open(path, "rb") as handle:
            text = handle.read().decode("utf-8", errors="replace")
        ports = re.findall(r"调试端口: (\d+)", text)
        if not ports:
            continue
        # 取该日志里最后一个，再确认这条端口现在还活着（下面用 /json/list 验）
        for port in reversed(ports):
            try:
                CDP.list_targets(int(port))
                return int(port)
            except Exception:  # noqa: BLE001
                continue
    return None


def main() -> int:
    lines = []

    def log(text: str) -> None:
        lines.append(text)
        print(text.encode("ascii", "replace").decode("ascii"), flush=True)

    port = live_port()
    if port is None:
        log("没找到活着的调试端口（用户实例可能没在跑）")
        return 2
    log("用户实例端口: %d（只读，不碰任何窗口）" % port)

    targets = CDP.list_targets(port)
    sw = next((t for t in targets
               if t.get("type") == "service_worker" and TAROU_ID in t.get("url", "")), None)
    if not sw:
        log("太郎 SW 不在这台实例里，targets=%s" % [(t.get("type"), t.get("url", "")[:48])
                                                  for t in targets][:10])
        return 3
    log("太郎 SW: %s" % sw.get("url"))
    with CDP(sw["webSocketDebuggerUrl"]) as cdp:
        res = cdp.send("Runtime.evaluate",
                       {"expression": READ_ONLY, "returnByValue": True,
                        "awaitPromise": True}, timeout=45)
        raw = res.get("result", {}).get("value")
        if raw is None:
            log("没返回：%s" % json.dumps(res)[:400])
            return 4
        for label, value in json.loads(raw):
            log("  %-26s %s" % (label, str(value)[:400]))

    with open(OUT, "w", encoding="utf-8") as handle:
        handle.write(time.strftime("%Y-%m-%d %H:%M:%S ") + "\n".join(lines) + "\n")
    log("写入 %s" % OUT)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
