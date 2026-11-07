"""多窗口回归：关掉最后一个挂上观察者的外壳窗口，剩下的窗口不能变聋。

现象（用户 13:37 那份包的真实日志）：`外壳窗口已销毁，剩余窗口 1` 之后
一路 `适配测量超时，放弃本次调整`，整场 0 条 `游戏区适配`；而只开一个窗口的
会话每轮都能落地。

代码层面的原因（读出来的，这个探针负责证伪或证实）：
  * 每个 ShellWindow 有自己的 GameFitController（qt_main.cc:1531），
    `Attach()` 只往**一个**全局默认观察者上挂（qt_main.cc:601）。
  * 按窗口分发的 `SetShellWindowMessageObserver` 全仓零调用，所以
    `g_window_observers` 永远是空的，所有窗口都回落到那一个全局。
  * 于是第二个窗口 Attach 时把第一个顶掉；第二个窗口 `Detach()`
    （qt_main.cc:606）又把全局清成 nullptr——第一个窗口此后再也收不到上报。

探针只做三件事：起两个外壳窗口（GRANCYPHER_PROBE_SECOND_WINDOW=1）→
等假游戏页持续回报、确认两窗口期内有 `游戏区适配` → 只关**第二个**窗口 →
看剩下的窗口还能不能再出 `游戏区适配`。关窗口用的是给自己进程创建的窗口
发 WM_CLOSE，绝不去碰用户自己的实例。

假游戏页每 2.5 秒把画布宽度在 760 / 840 CSS px 之间切一次，注入脚本的
`apply()`（page_script.cc:198）在变化 >1px 时就重新上报，所以不需要任何
UI 自动化就能持续触发自适应。760/840 都远高于窗口最小宽 700，避免被钳到
下限后「宽度没变 → 不打日志」的假阴性。

用法：python harness/tools/probe_fit_multiwindow.py [--binary harness/out/grancypher_qt.exe]
"""
from __future__ import annotations

import argparse
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
HWND, UINT, LPARAM = wintypes.HWND, wintypes.UINT, wintypes.LPARAM
BOOL, DWORD, WPARAM = wintypes.BOOL, wintypes.DWORD, wintypes.WPARAM
RECT = wintypes.RECT
GAME_HOST = "game.granbluefantasy.jp"
FIT = "游戏区适配：窗口宽"
TIMEOUT = "适配测量超时，放弃本次调整"
ATTACHED = "消息通道已挂载"
DESTROYED = "外壳窗口已销毁，剩余窗口 1"

PAGE = """<!doctype html>
<html><head><meta charset="utf-8"><title>fake-gbf-fit</title>
<style>
  html, body { margin: 0; padding: 0; background: #101418; }
  #mobage-game-container { position: absolute; left: 0; top: 0; }
  #wrapper { height: 640px; background: #28536b; }
</style></head>
<body>
<div id="mobage-game-container"><div id="wrapper"></div></div>
<script>
  // 注入脚本按 |width - reportedWidth| > 1 才上报，所以这里来回切两档。
  const wrapper = document.getElementById('wrapper');
  const sizes = [760, 840];
  let i = 0;
  setInterval(() => {
    i = (i + 1) % sizes.length;
    wrapper.style.width = sizes[i] + 'px';
    document.getElementById('mobage-game-container').style.width =
        sizes[i] + 'px';
  }, 2500);
  wrapper.style.width = sizes[0] + 'px';
  document.getElementById('mobage-game-container').style.width =
      sizes[0] + 'px';
</script>
</body></html>
"""


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        body = PAGE.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


def start_server():
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, server.server_address[1]


def dpi_awareness():
    user32 = ctypes.WinDLL("user32")
    try:
        user32.SetProcessDpiAwarenessContext.argtypes = [ctypes.c_void_p]
        user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except (AttributeError, OSError):
        pass


def _children(hwnd):
    """全部后代窗口（EnumChildWindows 在这块不可靠，手写遍历）。"""
    user32 = ctypes.WinDLL("user32")
    user32.GetWindow.argtypes = [HWND, UINT]
    user32.GetWindow.restype = HWND
    GW_CHILD, GW_HWNDNEXT = 5, 2
    out = []
    stack = [hwnd]
    while stack:
        parent = stack.pop()
        child = user32.GetWindow(parent, GW_CHILD)
        while child:
            out.append(child)
            stack.append(child)
            child = user32.GetWindow(child, GW_HWNDNEXT)
    return out


def _class_and_rect(hwnd):
    user32 = ctypes.WinDLL("user32")
    user32.GetClassNameW.argtypes = [HWND, ctypes.c_wchar_p, ctypes.c_int]
    user32.GetWindowRect.argtypes = [HWND, ctypes.POINTER(RECT)]
    buf = ctypes.create_unicode_buffer(256)
    user32.GetClassNameW(hwnd, buf, 256)
    rect = RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rect))
    return buf.value, rect


def shell_windows(pid):
    """本进程里「下面挂着 CEF 浏览器」的顶层窗口：[(left, top, hwnd)]。"""
    user32 = ctypes.WinDLL("user32")
    callback = ctypes.WINFUNCTYPE(BOOL, HWND, LPARAM)
    user32.GetWindowThreadProcessId.argtypes = [HWND, ctypes.POINTER(DWORD)]
    found = []

    @callback
    def visit(hwnd, _):
        owner = DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid:
            return True
        name, rect = _class_and_rect(hwnd)
        if not name.startswith("Qt"):
            return True
        kids = 0
        for child in _children(hwnd):
            cname, crect = _class_and_rect(child)
            if cname.startswith("Chrome_WidgetWin") and \
                    crect.right - crect.left > 100 and crect.bottom - crect.top > 100:
                kids += 1
        if kids:
            found.append((rect.left, rect.top, hwnd))
        return True

    user32.EnumWindows.argtypes = [callback, LPARAM]
    user32.EnumWindows(visit, 0)
    return sorted(found)


def close_one(hwnd):
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW.argtypes = [HWND, UINT, WPARAM, LPARAM]
    user32.PostMessageW(hwnd, 0x0010, 0, 0)


def wait_for(predicate, timeout, what, lines):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.25)
    lines.append("!! 等 %s 超时（%ss）" % (what, timeout))
    return None


# 前置条件不成立时直接跳到收尾，不拿半成品当结论。
class Bail(Exception):
    pass


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", default="harness/out/grancypher_qt.exe")
    args = ap.parse_args()
    binary = (ROOT / args.binary).resolve()
    assert binary.exists(), "先编译 host：%s 不存在" % binary

    dpi_awareness()
    server, port = start_server()
    run = Path(tempfile.mkdtemp(prefix="grancypher_fit_multi_"))
    profile = run / "Grancypher/Profiles/FitMulti"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "http://%s:%d/" % (GAME_HOST, port),
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": True,
        "StartInSplitView": False,
        "HidePageScrollbars": True,
        # 打开运行日志，[page] 那一级才会落盘（host_log.h:240）。
        "RuntimeLogEnabled": True,
        "WindowWidth": 1100,
        "WindowHeight": 800,
        "WindowX": 120,
        "WindowY": 60,
        "CacheDirectory": str(run / "gbf-cache"),
        "CookiesDirectory": str(profile / "WebView2"),
    }), encoding="utf-8")

    log = run / "grancypher_host.log"
    lines: list[str] = []
    problems: list[str] = []
    env = dict(os.environ, LOCALAPPDATA=str(run),
               GRANCYPHER_PROBE_SECOND_WINDOW="1")
    switches = ["--host-resolver-rules=MAP %s 127.0.0.1:%d" % (GAME_HOST, port),
                "--no-proxy-server"]

    def text(require_running=True):
        if require_running and process.poll() is not None:
            raise RuntimeError("宿主提前退出: 0x%08x" %
                               (process.returncode & 0xffffffff))
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (run / "stderr.log").open("w", encoding="utf-8") as out:
        process = subprocess.Popen([str(binary), "--profile", "FitMulti", *switches],
                                   cwd=run, env=env, stdout=out, stderr=out,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            # 1. 两个外壳窗口都起来，两条消息通道都挂上。
            if not wait_for(lambda: "外壳窗口已创建: id=2" in text(False),
                            60, "第二个外壳窗口", lines):
                problems.append("第二个外壳窗口没起来，测不了")
                raise Bail
            deadline = time.monotonic() + 60
            while time.monotonic() < deadline and text(False).count(ATTACHED) < 2:
                time.sleep(0.25)
            lines.append("消息通道挂载数=%d（两个窗口各一条）" %
                         text(False).count(ATTACHED))
            if text(False).count(ATTACHED) < 2:
                problems.append("只挂了 %d 条消息通道，两窗口期没建立" %
                                text(False).count(ATTACHED))

            # 2. 两窗口共存期间：假游戏页反复回报，自适应得落地。
            wait_for(lambda: FIT in text(), 40, "第一条「%s」" % FIT, lines)
            base_fit = text().count(FIT)
            base_timeout = text().count(TIMEOUT)
            windows = shell_windows(process.pid)
            lines.append("两窗口期：适配=%d 超时=%d 窗口=%s" % (
                base_fit, base_timeout,
                [(w[0], w[1], hex(w[2])) for w in windows]))
            if base_fit == 0:
                problems.append("两窗口期就没有一条适配，后面的对比失去意义")
            if len(windows) < 2:
                problems.append("只枚举到 %d 个带内核的外壳窗口" % len(windows))

            # 3. 只关第二个窗口（级联偏移 +32，位置更靠右下的那个）。
            second = windows[-1]
            close_one(second[2])
            lines.append("已给第二个窗口发 WM_CLOSE：hwnd=%s 位置=(%d,%d)" % (
                hex(second[2]), second[0], second[1]))
            if not wait_for(lambda: DESTROYED in text(), 30, "「%s」" % DESTROYED,
                            lines):
                problems.append("第二个窗口没被正常关掉")

            # 关窗这一瞬间在途的那轮超时会落进日志，属于既有流程；把它
            # 们的数量记下来，判断只看「之后有没有新的适配」。
            after_close = text()
            lines.append("关窗后立刻：适配=%d 超时=%d" % (
                after_close.count(FIT), after_close.count(TIMEOUT)))

            # 4. 剩下的窗口继续每 2.5 秒换一次画布宽度；观察 30 秒。
            fit_before = after_close.count(FIT)
            timeout_before = after_close.count(TIMEOUT)
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                body = text(False)
                if process.poll() is not None:
                    problems.append("宿主在观察期退出了")
                    break
                if body.count(FIT) - fit_before >= 2:
                    break
                time.sleep(0.5)
            final = text(False)
            gained_fit = final.count(FIT) - fit_before
            gained_timeout = final.count(TIMEOUT) - timeout_before
            lines.append("关掉第二个窗口之后 30s：新增适配=%d 新增超时=%d "
                         "（余 %d 个窗口）" % (gained_fit, gained_timeout,
                                             len(shell_windows(process.pid))))
            tail = [l.strip() for l in final.splitlines()
                    if FIT in l or TIMEOUT in l or "布局变化" in l]
            lines.append("相关日志尾部：")
            lines.extend("  " + l for l in tail[-10:])
            # 假页面每 2.5 秒换一次宽度，30 秒里该有十来次上报。落不到两次
            # 就说明活下来的窗口仍然没把上报接到自己的控制器上。
            if gained_fit < 2:
                problems.append(
                    "关掉第二个窗口后剩下的窗口只适配了 %d 次（期望 ≥2，"
                    "新增超时 %d 条）——上报没接到存活的观察者" % (
                        gained_fit, gained_timeout))
            if gained_timeout:
                problems.append("关掉第二个窗口后还有 %d 条适配测量超时" %
                                gained_timeout)
            # 送达与否不用另外找证据：适配行只有「页面消息进桥 → 接到观察者
            # → 算出差值 → 改窗口」这条路走通才会打出来。这里只把桥侧的
            # [page] 行数记下来当旁证（页面报告布局变化是 zoom 信号，条数
            # 取决于页面什么时候改 zoom，不能当送达判据）。
            arriving = [l for l in final.splitlines() if "页面报告布局变化" in l]
            redetected = [l for l in final.splitlines()
                          if "布局变化 →" in l]
            lines.append("[page] 页面报告布局变化=%d 条；[app] 布局变化 → =%d 条"
                         "（后者只有观察者活着才会打）" % (
                             len(arriving), len(redetected)))
            if not redetected:
                problems.append("观察者一侧一条「布局变化 →」都没有，"
                                "上报像是仍被丢在桥和观察者之间")

            # 收尾：关掉剩下那个，正常退出。
            for _left, _top, hwnd in shell_windows(process.pid):
                close_one(hwnd)
            if process.poll() is None:
                try:
                    process.wait(timeout=25)
                except subprocess.TimeoutExpired:
                    problems.append("关完窗口 25s 还没退出")
            lines.append("退出码=%s" % process.returncode)
        except Bail:
            pass
        finally:
            server.shutdown()
            if process.poll() is None:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)
            lines.append("日志：%s" % log)
            lines.append("产物：%s" % run)

    body = "\n".join(lines + ["", "PROBLEMS: %d" % len(problems)] +
                     ["  " + p for p in problems])
    out_path = ROOT / "harness/out/fit-multiwindow-probe.log"
    out_path.write_text(body + "\n", encoding="utf-8")
    print(body)
    print("完整输出：%s" % out_path)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
