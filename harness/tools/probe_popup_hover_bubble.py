"""验证扩展界面里「链接悬停状态气泡」不出现，两个表面都测。

背景（2026-11-02 用户截图）：ZeroOmega 的 popup 悬停一行，左下角浮出一条
`chrome-extension://…` 的地址条，压住最后一行。实测它不是外壳画的，也不是画在
popup 里的——是内核浏览器 UI 建的一个**独立顶层窗口**（Chrome_WidgetWin_1，
扩展样式 LAYERED|TOOLWINDOW|NOACTIVATE|TRANSPARENT），贴在内容窗口左下角，
按 URL 长度变宽。Chrome 在 action popup / side panel 里都不画它，CEF 没有这层
判断；关掉它靠 `CefBrowserSettings::chrome_status_bubble = STATE_DISABLED`
（内核官方开关，Chrome 风格有效），外壳给扩展界面的辅助浏览器传 false。

这条探针断言三件事：
  1. 日志里出现「辅助浏览器状态气泡已关闭」——证明开关真的走到了辅助浏览器；
  2. 悬停落地（链接底色变红）——否则「没气泡」可能只是没悬停上；
  3. 悬停前后、两次悬停都没有那个贴左下角的顶层窗口。

这里用自己写的 fixture 而不是真实 ZeroOmega：断言的「悬停→无气泡」与扩展内容
无关，而 ZeroOmega 的页面状态会让悬停落到不同的行，出现「这轮没复现」的假绿。
fixture 的链接铺满内容区，`a:hover` 换成纯红——红了才说明悬停真的落地。

两个表面：
  * popup：独立顶层窗口，用 OnAutoResize 报的尺寸（顺带核对窗口 == 内容尺寸）。
  * panel：主窗口里的子窗口；主窗口在自动化里默认不是前台，悬停不会到达内核，
    所以要先走外壳的 GRANCYPHER_FOCUS_MAIN 调试钩子把它拉到前台。

用法：
    python harness/tools/probe_popup_hover_bubble.py [--surface popup|panel]
"""

from __future__ import annotations

import argparse
import ctypes
import ctypes.wintypes as wt
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(Path(__file__).resolve().parent))

from probe_bookmark_bar import find_window, top_windows, window_rect  # noqa: E402
from probe_dual_pane_fit import enable_dpi_awareness, window_scale  # noqa: E402
from probe_sidebar_bookmarks import capture_composed  # noqa: E402

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

POPUP_TITLE = "Grancypher Extension Popup"
LONG_URL = "https://example.com/" + "very-long-segment/" * 8 + "end"
SUPPRESS_LOG = "辅助浏览器状态气泡已关闭: "


def child_windows(hwnd):
    user32 = ctypes.WinDLL("user32")
    found = []
    callback_type = ctypes.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)

    @callback_type
    def visit(child, _):
        rect = wt.RECT()
        user32.GetWindowRect(child, ctypes.byref(rect))
        name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(child, name, 256)
        found.append((child, name.value,
                      rect.left, rect.top,
                      rect.right - rect.left, rect.bottom - rect.top,
                      bool(user32.IsWindowVisible(child))))
        return True

    user32.EnumChildWindows.argtypes = [wt.HWND, callback_type, wt.LPARAM]
    user32.GetWindowRect.argtypes = [wt.HWND, ctypes.POINTER(wt.RECT)]
    user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
    user32.IsWindowVisible.argtypes = [wt.HWND]
    user32.EnumChildWindows(hwnd, visit, 0)
    return found


def window_inventory(pid):
    """进程名下所有可见窗口（顶层 + 每个顶层的子窗口），用来做悬停前后 diff。"""
    user32 = ctypes.WinDLL("user32")
    user32.IsWindowVisible.argtypes = [wt.HWND]
    user32.GetClassNameW.argtypes = [wt.HWND, wt.LPWSTR, ctypes.c_int]
    inventory = {}
    for hwnd, title in top_windows(pid):
        rect = window_rect(hwnd)
        name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, name, 256)
        inventory[hwnd] = ("top", name.value, title, rect)
        for child, cname, _l, _t, w, h, visible in child_windows(hwnd):
            inventory[child] = ("child", cname, "", (_l, _t, w, h), visible)
    return inventory


def hover_at(x, y):
    """真实光标移动：Chromium 只认这条路径（SendInput 在这台机器上被拦）。"""
    user32 = ctypes.WinDLL("user32")
    user32.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]
    user32.SetCursorPos(int(max(0, x)), int(max(0, y)))


def anchored_bubbles(inventory, left, top, width, height):
    """贴在内容窗口左下角的小顶层窗口 = 状态气泡。

    ZeroOmega 这类页面的 tooltip 也是独立的 Chrome_WidgetWin_1，但它跟着光标走
    （x 不在内容左缘），不能算进来。
    """
    found = []
    for hwnd, value in inventory.items():
        if value[0] != "top" or value[1] != "Chrome_WidgetWin_1":
            continue
        l, t, w, h = value[3]
        if w >= width and h >= height:
            continue
        if abs(l - left) <= 12 and abs(t + h - (top + height)) <= 12:
            found.append((hwnd, value[3]))
    return found


def write_fixture(work, surface):
    ext = work / (surface + "-ext")
    ext.mkdir()
    if surface == "popup":
        manifest = {
            "manifest_version": 3, "name": "Bubble Fixture", "version": "1.0",
            "action": {"default_popup": "popup.html"},
        }
        html = ("<!doctype html><meta charset=utf-8>"
                "<style>html,body{margin:0;background:#00ff00}"
                "a{display:block;width:260px;height:180px;background:#00ff00;"
                "font-size:16px;color:#000}a:hover{background:#ff0000}</style>"
                "<a id=l href=\"%s\">bubble fixture link</a>" % LONG_URL)
        (ext / "popup.html").write_text(html, encoding="utf-8")
    else:
        manifest = {
            "manifest_version": 3, "name": "Bubble Fixture", "version": "1.0",
            "side_panel": {"default_path": "panel.html"},
        }
        html = ("<!doctype html><meta charset=utf-8>"
                "<style>html,body{margin:0;height:100%;background:#00ff00}"
                "a{display:block;height:100%;background:#00ff00;font-size:16px;"
                "color:#000}a:hover{background:#ff0000}</style>"
                "<a id=l href=\"@URL@\">bubble fixture link</a>"
                ).replace("@URL@", LONG_URL)
        (ext / "panel.html").write_text(html, encoding="utf-8")
    (ext / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
    return ext


def launch(binary, work, ext, surface):
    profile = work / "Grancypher/Profiles/Bubble"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "about:blank",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 120,
        "WindowY": 80,
        "SidebarOnLeft": True,
        "ExtensionFolders": [str(ext)],
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(work),
               GRANCYPHER_DISABLE_GPU="1")
    if surface == "popup":
        env["GRANCYPHER_OPEN_EXT_POPUP"] = "1"
        env["GRANCYPHER_LOG_POPUP"] = "1"
    else:
        env["GRANCYPHER_TOGGLE_SIDE_PANEL"] = "1"
        # 侧栏没有自己的顶层窗口，主窗口不激活时 SetCursorPos 的悬停到不了内核。
        env["GRANCYPHER_FOCUS_MAIN"] = "9000"
    stderr = (work / "stderr.log").open("w", encoding="utf-8")
    enable_dpi_awareness()
    return subprocess.Popen([str(binary), "--profile", "Bubble"], cwd=work,
                            env=env, stdout=stderr, stderr=stderr,
                            creationflags=subprocess.CREATE_NO_WINDOW)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--surface", choices=("popup", "panel"),
                        default="popup")
    args = parser.parse_args()
    binary = args.binary
    assert binary.exists(), "先构建 Qt 外壳：%s" % binary

    work = Path(tempfile.mkdtemp(prefix="grancypher_popup_bubble_"))
    ext = write_fixture(work, args.surface)
    process = launch(binary, work, ext, args.surface)

    def text():
        if process.poll() is not None:
            raise RuntimeError("host exited 0x%08x" %
                               (process.returncode & 0xffffffff))
        return "\n".join(p.read_text(encoding="utf-8", errors="replace")
                         for p in work.rglob("grancypher_host.log"))

    problems = []
    try:
        if args.surface == "popup":
            deadline = time.monotonic() + 60
            popup = None
            while time.monotonic() < deadline:
                popup = find_window(process.pid, POPUP_TITLE)
                if popup and "扩展 popup 内容就绪后显示" in text():
                    break
                time.sleep(0.4)
            assert popup, "popup 窗口没建出来，日志：\n" + text()[-2000:]
            time.sleep(1.2)
            left, top, width, height = window_rect(popup)
            scale = window_scale(popup)
            reported = [(int(m.group(1)), int(m.group(2))) for m in
                        re.finditer(r"扩展 popup 内容尺寸 (\d+)x(\d+)", text())]
            print("reported content sizes (DIP): %s" % reported)
            print("popup window: %dx%d px = %.0fx%.0f DIP @ %d,%d scale=%s" %
                  (width, height, width / scale, height / scale, left, top, scale))
            if not reported:
                problems.append("内核一次都没报内容尺寸 —— 窗口停在外壳的初始猜测")
            elif (abs(width / scale - reported[-1][0]) > 3 or
                  abs(height / scale - reported[-1][1]) > 3):
                problems.append("窗口 %.0fx%.0f 和最后一次内容尺寸 %dx%d 不一致" %
                                (width / scale, height / scale, *reported[-1]))
            hover = (left + width // 2, top + height // 2)
            shot_target, shot_origin = popup, (left, top)
        else:
            main = None
            deadline = time.monotonic() + 60
            while time.monotonic() < deadline:
                main = find_window(process.pid, "Grancypher")
                if main and "扩展侧边栏已展开" in text():
                    break
                time.sleep(0.4)
            assert main, "主窗口没建出来，日志：\n" + text()[-2000:]
            time.sleep(14)  # 等面板打开 + 焦点钩子
            scale = window_scale(main)
            panel = None
            for hwnd, name, l, t, w, h, visible in child_windows(main):
                if (name == "Chrome_WidgetWin_1" and visible and
                        300 <= w / scale <= 340 and h / scale > 300):
                    panel = (hwnd, l, t, w, h)
            assert panel, "侧栏浏览器子窗口没找到"
            browser, left, top, width, height = panel
            print("panel browser: %dx%d px = %.0fx%.0f DIP @ %d,%d scale=%s" %
                  (width, height, width / scale, height / scale, left, top, scale))
            hover = (left + width // 2, top + height // 4)
            shot_target, shot_origin = main, window_rect(main)[:2]

        def bubbles_now():
            return anchored_bubbles(window_inventory(process.pid),
                                    left, top, width, height)

        def pixel():
            """悬停落地的证据：链接 hover 会把底色换成纯红。"""
            try:
                image = capture_composed(shot_target)
            except Exception as exc:
                print("  抓图失败: %s" % exc)
                return None
            px = hover[0] - shot_origin[0]
            py = hover[1] - shot_origin[1]
            return image.getpixel((px, py))

        # 光标停在窗口上会提前触发气泡（上一轮跑完光标就留在那儿），先挪开。
        hover_at(10, 10)
        time.sleep(0.5)
        idle = bubbles_now()
        print("悬停前的候选气泡: %s" % (idle or "无"))

        hover_at(*hover)
        time.sleep(1.0)
        hovered = bubbles_now()
        color = pixel()
        print("第一次悬停: 气泡=%s 悬停像素=%s" % (hovered or "无", color))
        if color is None or not (color[0] > 200 and color[1] < 80 and color[2] < 80):
            problems.append("悬停没有落地（像素不是 hover 红 %s）——"
                            "这轮不能证明气泡被按住" % (color,))

        # 第二次：气泡开关是建浏览器时给内核的，第二次悬停只是复查它没漏出来。
        hover_at(10, 10)
        time.sleep(0.6)
        hover_at(*hover)
        time.sleep(1.0)
        again = bubbles_now()
        print("第二次悬停: 气泡=%s" % (again or "无"))

        disabled = re.findall(re.escape(SUPPRESS_LOG) + r"(\S+)", text())
        print("内核气泡开关已关闭的浏览器: %s" % (disabled or "没有这行日志"))
        if not disabled:
            problems.append("日志里没有「%s」：辅助浏览器可能没拿到这个设置，"
                            "那样这条探针只是在测「没复现」" % SUPPRESS_LOG.strip())
        elif not any(url.startswith("chrome-extension://") for url in disabled):
            problems.append("关掉气泡的浏览器里没有扩展页面: %s" % disabled)
        if idle or hovered or again:
            problems.append("链接悬停状态气泡仍然可见（悬停前 %s / 第一次 %s / "
                            "第二次 %s）" % (idle, hovered, again))
        print("Artifacts: %s" % work)
        for line in problems:
            print("PROBLEM: %s" % line)
        print("PROBLEMS: %d" % len(problems))
        return 0 if not problems else 1
    finally:
        subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                       capture_output=True)


if __name__ == "__main__":
    sys.exit(main())
