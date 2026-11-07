"""验证页面注入脚本与 cefQuery 消息通道。

用法：
    python harness/tools/probe_page_script.py

做四件事：
    1. 启动外壳，等主框架加载完成
    2. 用 CDP 在页面里检查注入是否生效（window.cefQuery / __grancypherFitGame）
    3. 主动调一次 __grancypherRefit(true)，验证「页面 → 宿主」的消息能回来
    4. 从外壳日志里核对宿主是否收到并执行了适配

输出：harness/out/probe_page_script.log
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "harness", "out")

# 从 probe_embed 借来的 kill_all / read_log 已经跟着 Qt 改名了，这里也得跟着走，
# 否则杀的和起的不是同一个进程。老外壳：GRANCYPHER_EXE=grancypher_host.exe。
EXE_NAME = os.environ.get("GRANCYPHER_EXE", "grancypher_qt.exe")

sys.path.insert(0, HERE)
from cdp import CDP  # noqa: E402
from probe_embed import (  # noqa: E402
    clear_logs,
    debug_port_from_log,
    kill_all,
    read_log,
)

# 注入脚本会在页面里留下这些全局量。少一个就说明注入没跑到。
EXPECTED_GLOBALS = [
    "window.cefQuery",
    "window.__grancypherFitGame",
    "window.__grancypherRefit",
    "window.__grancypherElementDraggingEnabled",
    "window.__grancypherIdentityResizeGuard",
]


def evaluate(cdp: CDP, expression: str):
    """在页面里跑一段表达式，返回 (是否成功, 结果或错误文本)。"""
    try:
        # cdp.send 返回的是 result 本体；命令级错误会直接抛 RuntimeError。
        result = cdp.send("Runtime.evaluate", {
            "expression": expression,
            "returnByValue": True,
        })
    except RuntimeError as exc:
        return False, str(exc)
    if "exceptionDetails" in result:
        return False, json.dumps(result["exceptionDetails"], ensure_ascii=False)
    return True, result.get("result", {}).get("value")


PROFILE = "PageScriptProbe"


def main() -> int:
    kill_all()
    # 隔离跑法：临时 LOCALAPPDATA + 自己的 profile + 自己的 CWD。以前这里直接起
    # 真实 Default 配置，而用户那份已经被发行包实例占着，第二个外壳根本起不来，
    # 探针于是报「页面没加载」，看着像注入脚本坏了。
    run = Path(tempfile.mkdtemp(prefix="grancypher_page_script_"))
    profile = run / "Grancypher/Profiles" / PROFILE
    profile.mkdir(parents=True, exist_ok=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "https://game.granbluefantasy.jp/#mypage",
        "AutoCropGameContentOnPageLoad": True,
        # 注入的 [page] 日志只在 RuntimeLogEnabled 打开时才落盘，关掉会让「通道
        # 没消息」和「消息没记日志」看起来一模一样。
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
        "CheckForUpdatesOnStartup": False,
        "WindowWidth": 1280,
        "WindowHeight": 820,
    }), encoding="utf-8")
    log_path = run / "grancypher_host.log"
    clear_logs(log_path)

    env = dict(os.environ, LOCALAPPDATA=str(run))
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env.pop("GRANCYPHER_SETTINGS_PAGE", None)
    proc = subprocess.Popen(
        [os.path.join(OUT, EXE_NAME), "--profile", PROFILE],
        cwd=str(run),
        env=env,
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )

    deadline = time.time() + 90
    loaded = False
    while time.time() < deadline:
        if "主框架加载完成" in read_log(log_path):
            loaded = True
            break
        if proc.poll() is not None:
            break
        time.sleep(0.2)

    # 注入脚本里有 500ms 的轮询和 DOMContentLoaded 回调，给它一点时间。
    time.sleep(3.0)

    lines: list[str] = []
    lines.append("页面加载完成: {}".format(loaded))
    lines.append("进程存活: {}".format(proc.poll() is None))
    lines.append("产物/日志: {} | {}".format(os.path.join(OUT, EXE_NAME), run))
    lines.append("")

    port = debug_port_from_log(path=log_path)
    if not port:
        lines.append("调试端口: 日志里没有（外壳没起到能开调试口的阶段）")
    else:
        lines.append("调试端口: {}".format(port))

    page_url = None
    try:
        for target in CDP.list_targets(port):
            if target.get("type") == "page":
                page_url = target.get("webSocketDebuggerUrl")
                lines.append("page target: {} | {}".format(
                    target.get("title", "")[:40], target.get("url", "")[:80]))
                break
    except Exception as exc:  # noqa: BLE001
        lines.append("取 target 失败: {}".format(exc))

    if page_url:
        try:
            with CDP(page_url) as page:
                ok, value = evaluate(page, "location.hostname")
                lines.append("")
                lines.append("hostname: {} ({})".format(value, ok))

                for name in EXPECTED_GLOBALS:
                    ok, value = evaluate(page, "typeof ({})".format(name))
                    lines.append("  {:<42} {}".format(name, value))

                ok, value = evaluate(page, "window.__grancypherAutoCrop")
                lines.append("  {:<42} {}".format(
                    "window.__grancypherAutoCrop", value))

                # 真正的端到端验证：让页面主动上报一次强制适配。
                ok, value = evaluate(
                    page, "window.__grancypherRefit(true)")
                lines.append("")
                lines.append("__grancypherRefit(true) -> {}".format(value))

                # A9：模拟用户点 Size 档位。脚本会发
                # grancypher:game-size-changed，宿主应当 650ms 后重新测量。
                # 直接走 cefQuery，绕过游戏 UI（测试环境没登录，点不到档位）。
                ok, value = evaluate(
                    page,
                    "window.cefQuery({request: 'grancypher:game-size-changed'});"
                    " 'sent'")
                lines.append("模拟 Size 档位变化 -> {}".format(value))
                time.sleep(2.5)
        except Exception as exc:  # noqa: BLE001
            lines.append("CDP 会话失败: {}".format(exc))

    # 等宿主处理完消息并落盘日志。
    time.sleep(2.0)

    log = read_log(log_path)
    lines.append("")
    lines.append("---- 外壳日志里的相关行 ----")
    keys = ("[page]", "游戏区适配", "滚动条", "布局变化", "重新测量")
    for line in log.splitlines():
        if any(key in line for key in keys):
            lines.append("  " + line)
    if not any("[page]" in line for line in log.splitlines()):
        lines.append("  （没有 [page] 行——消息通道没收到任何东西）")

    # 以前无论量到什么一律 return 0，探针于是「跑过了」但其实什么都没验。
    problems = []
    if not loaded:
        problems.append("主框架没加载完成（外壳起不来 / 网络不通）")
    if not port:
        problems.append("日志里没有调试端口，CDP 一路没跑")
    if not any("[page]" in line for line in log.splitlines()):
        problems.append("[page] 日志缺失：注入脚本没发过消息，或 RuntimeLogEnabled 没生效")

    kill_all()

    lines.append("")
    lines.append("PROBLEMS: %d" % len(problems))
    lines.extend("  " + p for p in problems)
    text = "\n".join(lines)
    print(text)
    with open(os.path.join(OUT, "probe_page_script.log"), "w",
              encoding="utf-8") as handle:
        handle.write(text + "\n")
    return 0 if not problems else 1


if __name__ == "__main__":
    sys.exit(main())
