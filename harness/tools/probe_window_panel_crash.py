"""复现「太郎侧边栏 + 右键开启窗口栏」这条闪退路径。

用户报的崩法是：侧边栏开着 → 页面右键 → 开启窗口栏 → 整个进程没了。
内核侧的真实顺序是（背景脚本里 `ye(WindowPanel + tabId)` 展开后）：

    chrome.windows.create({url: 'src/views/popup/main.html?WindowPanel<tabId>',
                           type: 'popup', width: 360, height: 800})

外壳看到 `?WindowPanel` 会先收起内嵌侧边栏，再建自绘的网页弹窗（PopupWindow）。
上一版崩在 PopupWindow::nativeEvent 里调 winId()——消息回调时平台窗口还没建好。

这里对着**正在运行**的外壳走同一条路，只验三件事：进程还在不在、
弹窗建出来后尺寸守不守得住、日志里有没有拦截/恢复的记录。

用法：
    python harness/tools/probe_window_panel_crash.py --pid 6168
"""

from __future__ import annotations

import argparse
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))

from cdp import CDP  # noqa: E402

LOG = None
TAROU_ID = "llcdecegdejcjehlegmcackpcecledfn"


def host_log() -> Path:
    """外壳日志写在**当前工作目录**，不在 exe 旁边。

    从 harness/out 启动时是 harness/out/grancypher_host.log，在仓库根启动就是
    根目录那一份。挑最近写过的那本，别拿上次运行留下的旧端口。
    """
    candidates = [ROOT / "harness" / "out" / "grancypher_host.log",
                  ROOT / "grancypher_host.log"]
    alive = [path for path in candidates if path.exists()]
    if not alive:
        raise SystemExit("找不到 grancypher_host.log，外壳没在跑？")
    return max(alive, key=lambda path: path.stat().st_mtime)


def host_port() -> int:
    text = host_log().read_bytes()[-40000:].decode("utf-8", errors="replace")
    ports = [line for line in text.splitlines() if "调试端口" in line]
    return int(ports[-1].rsplit(":", 1)[-1].strip())


def log_offset() -> int:
    return host_log().stat().st_size


def new_log(offset: int) -> str:
    with host_log().open("rb") as handle:
        handle.seek(offset)
        return handle.read().decode("utf-8", errors="replace")


def pid_alive(pid: int) -> bool:
    out = subprocess.run(
        ["tasklist", "/FI", "PID eq {}".format(pid), "/NH"],
        capture_output=True, text=True, encoding="gbk", errors="replace")
    return str(pid) in out.stdout


def attach_sw(cdp: CDP, port: int):
    for item in cdp.list_targets(port):
        if item.get("type") == "service_worker" and TAROU_ID in item.get("url", ""):
            target_id = item.get("targetId") or item.get("id")
            return cdp.send("Target.attachToTarget",
                            {"targetId": target_id, "flatten": True})["sessionId"]
    return None


def evaluate(cdp: CDP, session: str, expression: str, gesture: bool = False):
    # sidePanel.open / windows.create 都要求「用户手势」，CDP 这边用
    # userGesture 补上，和真实点右键菜单等效。
    result = cdp.send("Runtime.evaluate", {
        "expression": expression,
        "returnByValue": True,
        "awaitPromise": True,
        "userGesture": gesture,
    }, session_id=session, timeout=20.0)
    if "exceptionDetails" in result:
        detail = result["exceptionDetails"]
        text = str(detail.get("text", ""))
        text += " " + str(detail.get("exception", {}).get("description", ""))[:300]
        return {"__error": text}
    return result.get("result", {}).get("value")


OPEN_PANEL = """(async () => {
  const tabs = await chrome.tabs.query({});
  const tab = tabs.find(t => (t.url || '').includes('granbluefantasy')) || tabs[0];
  if (!tab) return {error: '没有可用 tab'};
  try {
    await chrome.sidePanel.open({tabId: tab.id});
    return {ok: true, tabId: tab.id, url: tab.url};
  } catch (e) {
    return {ok: false, tabId: tab.id, error: String(e)};
  }
})()"""

CREATE_WINDOW = """(async (tabId) => {
  try {
    const win = await chrome.windows.create({
      url: 'src/views/popup/main.html?WindowPanel' + tabId,
      type: 'popup', width: 360, height: 800});
    return {ok: true, windowId: win && win.id};
  } catch (e) {
    return {ok: false, error: String(e)};
  }
})(__TAB__)"""


def report(offset: int) -> None:
    body = new_log(offset).strip()
    print(body if body else "(无新增日志)", flush=True)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--pid", type=int, default=0,
                        help="外壳主进程 pid，用来判断有没有闪退")
    args = parser.parse_args()

    port = host_port()
    pid = args.pid
    print("调试端口 {}  pid {}  日志偏移 {}".format(port, pid or "?", log_offset()), flush=True)

    with CDP.connect_browser(port) as cdp:
        session = attach_sw(cdp, port)
        if session is None:
            print("没找到太郎的 service_worker target（扩展没起来？）")
            return 1

        mark = log_offset()
        opened = evaluate(cdp, session, OPEN_PANEL, gesture=True)
        print("\n[1] chrome.sidePanel.open -> {}".format(opened), flush=True)
        time.sleep(3.0)
        report(mark)
        if pid and not pid_alive(pid):
            print("!! 侧边栏这一步就把进程弄没了")
            return 1

        tab_id = (opened or {}).get("tabId")
        if not tab_id:
            print("拿不到 tabId，停")
            return 1
        if not (opened or {}).get("ok"):
            print("侧边栏没开成，继续验弹窗本身（崩点在弹窗那条路）。")

        mark = log_offset()
        created = evaluate(cdp, session,
                           CREATE_WINDOW.replace("__TAB__", str(tab_id)), gesture=True)
        print("\n[2] chrome.windows.create(WindowPanel{}) -> {}".format(tab_id, created),
              flush=True)
        time.sleep(6.0)
        report(mark)

    if pid:
        print("\n进程 {} 存活: {}".format(pid, "是" if pid_alive(pid) else "否（闪退）"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
