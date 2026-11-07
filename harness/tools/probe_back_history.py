"""Back button: does one rail click walk more than one history entry?

用户报告「后退只能后退一次」。这条探针把两件事分开量：

  1. 内核的历史栈本身对不对 —— 用 6 个互相链接的本地页面，靠页面里的
     <a> 点击前进 5 层，history.length 应该是 6；
  2. 竖栏那两颗按钮对不对 —— 在导航段里扫出后退/前进按钮的位置，然后
     **连点同一个坐标**：后退从 /p6 一路到 /p1，再前进原路回到 /p6，每次都
     用 CDP 读回 location.pathname。

按钮位置从截图里量（`侧栏段` 日志的坐标不含标题栏 + 内嵌书签栏那段偏移，
照着投消息会点空），并且先点一次「刷新」作对照：日志里多出一条「主框架加载
完成」才说明点击真的送到了竖栏按钮上，否则「后退没反应」和「根本没点到」
分不开。

这条探针同时也是 cef_host.cc `ShellNavigateHistory` 的回归测试。当初查
「后退只能退一次」时量到：这份 CEF 156 的 `CefBrowser::GoBack()` 是空转——
`CanGoBack()` 返回 true，调用后既不开始加载也不提交，在按钮信号栈里调和放
进 TID_UI 任务里调都一样；而浏览器进程那边的会话历史是好的（CDP
`Page.getNavigationHistory` 有全部条目，`Page.navigateToHistoryEntry` 走得
动），renderer 的 `history.go(-1)` 也走得动。所以外壳的历史导航走
`history.go()`。哪天换的内核把 GoBack 修回去了，这条照样该 PASS。

Usage: python harness/tools/probe_back_history.py [--binary path]
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from cdp import CDP  # noqa: E402
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)
from probe_sidebar_bookmarks import capture_composed, post_click  # noqa: E402

PAGES = 6


def page_bytes(index):
    next_tag = ""
    if index < PAGES:
        next_tag = "<a id=\"next\" href=\"/p{}\">next</a>".format(index + 1)
    body = ("<!doctype html><meta charset='utf-8'><title>page{}</title>"
            "<body style='background:#123'>page {} {}</body>").format(
                index, index, next_tag)
    return body.encode("utf-8")


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        match = re.fullmatch(r"/p([1-9])", self.path)
        index = int(match.group(1)) if match else 1
        payload = page_bytes(index)
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def log_message(self, *_args):
        pass


def evaluate(page_url, expression):
    try:
        with CDP(page_url) as page:
            result = page.send("Runtime.evaluate", {
                "expression": expression,
                "returnByValue": True,
            })
    except (RuntimeError, OSError):
        return None
    if "exceptionDetails" in result:
        return None
    return result.get("result", {}).get("value")


def read_state(page_url):
    """pathname + history.length，导航途中 evaluate 可能失败，重试几次。"""
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        path = evaluate(page_url, "location.pathname")
        if path:
            return path, evaluate(page_url, "history.length")
        time.sleep(0.2)
    return None, None


def cdp_call(page_url, method, params=None):
    try:
        with CDP(page_url) as page:
            return page.send(method, params or {})
    except (RuntimeError, OSError):
        return None


def glyph_bands(shot, rail_width, min_hits=3, min_height=8):
    """竖栏里每个图标的中心 y（物理像素，可直接投给 HWND）。

    图标是强调色的蓝，背景是接近白的浅灰，按 b-r 的差区分。每行至少要凑够
    `min_hits` 个像素才算图标行 —— 竖栏右缘那条 1~2 像素的分隔线不然会把
    整列连成一段。段高再过滤一次，剩下的是按钮，分隔条和「更多」的三条
    横线都会被滤掉。
    """
    pixels = shot.load()
    rows = []
    for y in range(shot.height):
        hits = 0
        for x in range(0, max(1, rail_width)):
            red, _, blue = pixels[x, y]
            if blue - red > 30 and blue > 120:
                hits += 1
        rows.append(hits >= min_hits)
    centers = []
    start = None
    for y, hit in enumerate(rows + [False]):
        if hit and start is None:
            start = y
        elif not hit and start is not None:
            if y - start >= min_height:
                centers.append((start + y - 1) // 2)
            start = None
    return centers


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()

    run = Path(tempfile.mkdtemp(prefix="grancypher_back_history_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    base = "http://127.0.0.1:{}".format(server.server_port)

    profile = run / "Grancypher/Profiles/BackHistory"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": base + "/p1",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 50,
        "SidebarOnLeft": True,
        "SidebarWidth": 34,
        # 导航段放最前面，段原点就是扫后退按钮的起点。
        "SidebarSectionOrder": ["Navigation", "Tools", "Bookmarks"],
        "SidebarSectionWeights": {"Navigation": 0.5, "Tools": 0.25,
                                  "Bookmarks": 0.25},
        "NavigationOrder": ["navigation:back", "navigation:reload",
                            "navigation:home"],
        "BookmarkBarMode": "Integrated",
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text("[]", encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")

    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_LOG_SIDEBAR="1")
    log = run / "grancypher_host.log"

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return (log.read_text(encoding="utf-8", errors="replace")
                if log.exists() else "")

    def nav_section():
        # 侧栏段 2 = SidebarSection::kNavigation
        for match in re.finditer(r"侧栏段 2 @ (\d+),(\d+) (\d+)x(\d+)", text()):
            x, y, w, h = (int(g) for g in match.groups())
            return (x, y, w, h)
        return None

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(args.binary), "--profile", "BackHistory"],
                                   cwd=run, env=env, stdout=output,
                                   stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "主框架加载完成" in text(), timeout=60)
            wait_for(lambda: nav_section(), timeout=20)
            port = int(re.findall(r"调试端口: (\d+)", text())[-1])
            page_url = None
            for _attempt in range(20):
                for target in CDP.list_targets(port):
                    if target.get("type") == "page" and base in (
                            target.get("url") or ""):
                        page_url = target["webSocketDebuggerUrl"]
                        break
                if page_url:
                    break
                time.sleep(0.5)
            assert page_url, "no CDP page target for the fixture"

            # CDP 长连接会随跨文档导航断掉，这里每次读写都新开一条。
            path, length = read_state(page_url)
            assert path == "/p1", path

            # 1) 像用户那样点链接前进 5 层
            for step in range(2, PAGES + 1):
                evaluate(page_url, "document.getElementById('next').click()")
                path, length = read_state(page_url)
                print("forward ->", path, "history.length =", length)
                assert path == "/p{}".format(step), (step, path)
            assert length == PAGES, length

            # 2) 找出后退按钮在哪
            #
            # 不用日志里的段坐标：`侧栏段 N @ x,y` 是 mapTo(window()) 的结果，
            # 而标题栏 + 内嵌书签栏把竖栏整体往下推了几十 DIP，照着它投消息
            # 会点在按钮上方。截图是物理像素，直接从像素里量图标位置。
            x, y, w, h = nav_section()
            top = main_window(process.pid)
            assert top, "no shell window"
            scale = window_scale(top)
            print("nav section:", (x, y, w, h), "scale:", scale)
            shot = capture_composed(top)
            shot.save(ROOT / "harness/out/verify_back_rail.png")
            bands = glyph_bands(shot, round(w * scale))
            print("rail glyph centres:", bands)
            # 导航段在最上面，段里 5 个按钮（前进是归一化补进来的）依次是
            # 后退 / 前进 / 刷新 / 主页 / 速达。
            assert len(bands) >= 5, bands
            click_x = round(w * scale / 2)
            back_y, reload_y = bands[0], bands[2]

            # 对照：点「刷新」应当多出一条主框架加载完成。少了这一步，
            # 「后退没反应」和「点击根本没送到按钮上」分不开。
            loads_before = text().count("主框架加载完成")
            post_click(top, click_x, reload_y)
            time.sleep(2.0)
            loads_after = text().count("主框架加载完成")
            print("reload click: 主框架加载完成 {} -> {}".format(
                loads_before, loads_after))
            assert loads_after > loads_before, "rail clicks never reach buttons"

            path, length = read_state(page_url)
            assert path == "/p6", ("reload moved us", path)

            # 浏览器进程那一侧的会话历史：CDP 读的是真正的
            # NavigationController，和 renderer 的 history.length 不是一回事。
            hist = cdp_call(page_url, "Page.getNavigationHistory") or {}
            entries = hist.get("entries") or []
            index = hist.get("currentIndex", -1)
            print("CDP 历史栈 {} 项，当前第 {} 项: {}".format(
                len(entries), index,
                " ".join(e.get("url", "").split("/")[-1] for e in entries)))

            post_click(top, click_x, back_y)
            time.sleep(1.2)
            path, length = read_state(page_url)
            print("back click ->", path, "history.length =", length)
            if path != "/p5":
                # 后退按钮没起作用时，把「是不是根本没走到内核」钉死：
                # 用 CDP 直接走同一条历史，再点一次主页按钮。
                if entries and index > 0:
                    cdp_call(page_url, "Page.navigateToHistoryEntry",
                             {"entryId": entries[index - 1]["id"]})
                    time.sleep(1.5)
                    print("  CDP 走上一条 ->", read_state(page_url)[0])
                post_click(top, click_x, bands[3])
                time.sleep(1.0)
                print("  点主页 ->", read_state(page_url)[0])
            assert path == "/p5", (back_y, path)

            # 3) 同一个坐标连点：应当一层一层退到 /p1
            walk = ["/p5"]
            for _ in range(PAGES - 2):
                post_click(top, click_x, back_y)
                time.sleep(0.5)
                path, length = read_state(page_url)
                walk.append(path)
                print("back ->", path, "history.length =", length)
                if path == "/p1":
                    break
            assert walk[-1] == "/p1", walk
            # history.length 一路都是 6：说明这是真的历史导航，不是按条目
            # URL 重新 LoadURL——后者会把后面的条目截掉，前进就没了。
            assert length == PAGES, length

            # 4) 到栈底后再点后退不该有动作（CanGoBack 那道闸）
            post_click(top, click_x, back_y)
            time.sleep(0.6)
            assert read_state(page_url)[0] == "/p1", "后退越过了栈底"

            # 5) 前进按钮（后退下面那颗）应当原路走回 /p6
            forward_walk = []
            for _ in range(PAGES - 1):
                post_click(top, click_x, bands[1])
                time.sleep(0.5)
                path, length = read_state(page_url)
                forward_walk.append(path)
                print("forward again ->", path, "history.length =", length)
                if path == "/p6":
                    break
            assert forward_walk[-1] == "/p6", forward_walk
            print("PASS: 后退 /p5→/p1，前进原路回到 " +
                  " ".join(forward_walk))
        finally:
            close_window(process.pid)
            assert process.wait(timeout=20) == 0
            server.shutdown()
            print("Artifacts:", run)


if __name__ == "__main__":
    sys.exit(main())
