"""F12 开发者工具：旧版有、重写版没有，这里按日志原文和像素量回来。

旧版（WinUI3 + WebView2）里这个能力是两件事：`AreDevToolsEnabled = true`
带来的 F12，和 MoreFlyout 第一项「开发者工具」（`OpenDevToolsWindow()`）。
重写版两条都不存在，快捷键表里也没有这一项。

盯的四件事：
  1. F12 在「游戏区有焦点」和「页面输入框里有焦点」两种情况下都开得到 DevTools
     窗口，再按一次关得掉；菜单那条路也开得到。外壳有个 CBT 钩子会把「内核在建
     的默认弹窗帧」提前藏起来（WS_VISIBLE 摘掉 + 分层透明 0 + 拦掉
     SWP_SHOWWINDOW），而 DevTools 前端窗口的样式和那种帧一模一样，所以这一条
     量的不只是「内核开了窗」，还有「那个窗没被外壳按弹窗处理掉」；
  2. 那个窗口里**真的画出了 DevTools 前端**。这份 CEF 是最小发行包，Resources
     里没有 devtools_resources.pak，libcef.dll 里也搜不到这个名字——只开出一个
     错误页等于没有；
  3. DevTools 自己的 browser 不被外壳当成游戏窗格（OnAfterCreated 计数不变、
     g_browser 不被换掉）；
  4. DevTools 开着的时候进程内 CDP 仍然成功。探针用 Emulation.setScrollbarsHidden
     （每次主框架加载完成都会发一次，日志「已隐藏页面滚动条」），太郎、用户脚本、
     静音走的是同一条通道。

用法：
    python harness/tools/probe_devtools_f12.py [--binary path]
    python harness/tools/probe_devtools_f12.py --cases f12,input
产物：harness/out/devtools-<case>-*.png
"""
from __future__ import annotations

import argparse
import ctypes as c
from ctypes import wintypes as w
from collections import Counter
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for)
from probe_sidebar_bookmarks import capture_composed  # noqa: E402

OUT = ROOT / "harness" / "out"
u = c.WinDLL("user32")
u.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
u.IsWindowVisible.argtypes = [w.HWND]
u.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
u.GetForegroundWindow.restype = w.HWND
u.PostMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
u.PostMessageW.restype = w.BOOL
u.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
u.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
u.EnumWindows.argtypes = [c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM), w.LPARAM]
ENUM_CB = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)

GEOMETRY = {"WindowX": 120, "WindowY": 90, "WindowWidth": 980,
            "WindowHeight": 660}
PASS = 0
FAIL = 0


def check(name, ok, detail=""):
    global PASS, FAIL
    if ok:
        PASS += 1
        print(f"  PASS {name}")
    else:
        FAIL += 1
        print(f"  FAIL {name} {detail}")
    return ok


def title(hwnd) -> str:
    buf = c.create_unicode_buffer(256)
    u.GetWindowTextW(hwnd, buf, 256)
    return buf.value


def rect(hwnd):
    r = w.RECT()
    u.GetWindowRect(hwnd, c.byref(r))
    return (r.left, r.top, r.right, r.bottom)


WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101


def top_windows_all(pid):
    """本进程的所有顶层窗口，不过滤窗口类。

    探针公共库里的 find_top_windows 只认 Qt 类名，而 DevTools 是内核自己建的
    顶层窗口，类名是 Chrome_WidgetWin_1——按 Qt 过滤就永远数不到它，日志明明
    写着「已打开」。这里按 pid 全量枚举，类名一起返回供核对。
    """
    out = []

    @ENUM_CB
    def visit(hwnd, _):
        owner = w.DWORD()
        u.GetWindowThreadProcessId(hwnd, c.byref(owner))
        if owner.value != pid:
            return True
        buf = c.create_unicode_buffer(256)
        u.GetClassNameW(hwnd, buf, 256)
        out.append((hwnd, buf.value))
        return True

    u.EnumWindows(visit, 0)
    return out


def post_key(hwnd, vk, scancode):
    """把按键投给**我们自己**的窗口。

    不用 keybd_event / SendInput：那类注入是按前台窗口投递的，而前台很可能是
    用户正在用的别的程序（实测抢前台会输，Endfield / Chrome 会把焦点抢回去），
    那时点也点在我们窗口上、键却打进别人的程序里。改成 PostMessage 直投游戏
    浏览器的 HWND：CEF 的窗口过程照常收到 WM_KEYDOWN，OnPreKeyEvent 走的是
    同一条路径，且完全不碰用户的前台窗口。
    """
    down = 1 | (scancode << 16) | 0x01000000  # repeat=1 + scancode + extended
    up = down | 0xC0000000                    # previous state + transition
    u.PostMessageW(hwnd, WM_KEYDOWN, vk, down)
    time.sleep(0.05)
    u.PostMessageW(hwnd, WM_KEYUP, vk, up)


def game_browser_hwnd(text):
    """从日志的 OnAfterCreated 行里取最后一个 popup=0 的 hwnd。

    坐标 / 句柄只能从日志里读，不能拿窗口标题猜：外壳的游戏区是主窗的子窗口，
    顶层枚举根本看不到它。
    """
    found = None
    for line in text().splitlines():
        match = re.search(r"OnAfterCreated #\d+ id=\d+.*popup=0 .*?hwnd=0x([0-9A-Fa-f]+)",
                          line)
        if match:
            found = int(match.group(1), 16)
    return found


def press_key(text, vk, scancode, target=None):
    hwnd = target or game_browser_hwnd(text)
    if not hwnd:
        raise RuntimeError("投递目标窗口不存在")
    post_key(hwnd, vk, scancode)
    return hwnd


def foreground():
    return u.GetForegroundWindow()


def wait_log(text, needle, timeout=4.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if needle in text():
            return True
        time.sleep(0.2)
    return False


def toggle_f12_until(process, main, text, baseline, needle, want_window,
                     attempts=3, to=None):
    """投一次 F12，直到**这一次**按键打出 |needle| 那行日志。

    |to| 指定投给谁：默认投游戏浏览器（OnPreKeyEvent 那条路），传外壳主窗则走
    Qt 的 QShortcut 那条路。DevTools 开着的时候不能再投游戏浏览器——实测焦点被
    前端窗口拿走后，投过去的 WM_KEYDOWN 一条按键回调都不产生（真用户会点回页面，
    那是探针做不到的），而 QShortcut 那条不受页面焦点影响。

    判定只看「needle 的条数比按之前多了没有」，不能看「日志里有没有 needle」：
    这是个开关，按第二下会把上一轮的「已打开」换成「已关闭」，而日志是追加写
    的，旧行一直留在文件里。之前按「有没有」重试，等于把刚开好的窗口又关回去。
    """
    got = []
    for attempt in range(1, attempts + 1):
        before = sum(1 for row in text().splitlines() if needle in row)
        target = press_key(text, 0x7B, 0x44, target=to)
        print(f"  第 {attempt} 次投 F12 → hwnd={target:#x}（前台是别人的窗口="
              f"{foreground() != main}，前台={title(foreground())!r}）")
        deadline = time.monotonic() + 4.0
        while time.monotonic() < deadline and \
                sum(1 for row in text().splitlines() if needle in row) == before:
            time.sleep(0.2)
        for line in [row for row in text().splitlines() if "按键" in row][-2:]:
            print(f"    {line}")
        got = devtools_windows(process.pid, baseline)
        new_line = sum(1 for row in text().splitlines() if needle in row) > before
        if new_line and bool(got) == want_window:
            return got
        print(f"  第 {attempt} 次不符：本轮日志到={new_line} "
              f"新窗口={len(got)} 期望窗口={want_window}")
    return got


def devtools_windows(pid, baseline):
    """DevTools 是内核自己建的顶层窗口。

    不按标题认：CEF 的窗口标题可能跟着界面语言走，硬写 "DevTools" 会误判成
    「没开出来」。改成按「按键之前不存在、之后新出现的可见顶层窗口」认，
    标题只打印出来供核对。
    """
    out = []
    for hwnd, _class in top_windows_all(pid):
        if hwnd in baseline or not u.IsWindowVisible(hwnd):
            continue
        left, top, right, bottom = rect(hwnd)
        if right - left < 80 or bottom - top < 80:
            continue
        out.append(hwnd)
    return out


def dump_windows(pid, baseline=()):
    for hwnd, cls in top_windows_all(pid):
        print(f"    hwnd={hwnd:#x} class={cls!r} "
              f"visible={bool(u.IsWindowVisible(hwnd))} rect={rect(hwnd)} "
              f"title={title(hwnd)!r} "
              f"{'新窗口' if hwnd not in baseline else '基线里已有'}")


class Page(BaseHTTPRequestHandler):
    """三个夹具：/ 纯色可滚动页，/input 整屏一个输入框，/tick 每 2 秒自己重载。"""

    def do_GET(self):  # noqa: N802
        if self.path.startswith("/input"):
            # 页面自己把焦点放进输入框：探针不碰真鼠标，也就不会把点击打到
            # 用户正在用的别的程序上。
            body = ("<body style='margin:0' onfocus='this.blur()' "
                    "onclick='return false'><input id='x' autofocus "
                    "style='width:100vw;height:100vh;font-size:40px' "
                    "value='focus me'>"
                    "<script>addEventListener('load',function(){"
                    "document.getElementById('x').focus();});</script>"
                    "</body>")
            status = 200
        elif self.path.startswith("/tick"):
            # 自己每 2 秒重载一次的主框架。DevTools 一开，键盘焦点就进了前端
            # 窗口：实测往游戏浏览器的 HWND 投 WM_KEYDOWN 已经不产生任何按键
            # 回调（真用户是点回页面，那是探针做不了的），所以「CDP 还活着」
            # 这条改用页面自己导航来触发，不靠按键扳机。
            body = ("<head><meta http-equiv='refresh' content='2'></head>"
                    "<body style='margin:0;background:#28536B'>"
                    "<div style='height:4000px'></div></body>")
            status = 200
        elif self.path.startswith("/favicon"):
            self.send_response(404)
            self.end_headers()
            return
        else:
            body = ("<body style='margin:0;background:#28536B'>"
                    "<div style='height:4000px'></div></body>")
            status = 200
        html = f"<html><head><title>DevTools 夹具</title></head>{body}</html>"
        data = html.encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def log_message(self, *args):  # noqa: D102
        return


def shoot(image_tag, hwnd, save=True):
    path = OUT / f"devtools-{image_tag}.png"
    for attempt in range(4):
        try:
            image = capture_composed(hwnd)
            break
        except Exception as error:  # noqa: BLE001
            if attempt == 3:
                print(f"  !! 截图失败 {image_tag}: {error}")
                return None
            time.sleep(0.6)
    if save:
        image.save(str(path))
    width, height = image.size
    # 判「画出了什么」不看近白占比：DevTools 默认是浅色主题，实测整屏 73%
    # 接近纯白，和错误页一个样。改成数颜色种类——前端铺满面板时是几百种，
    # 没画出来 / 只有底色时是个位数（实测未加载完 13 种）。
    counter = Counter()
    near_white = 0
    sampled = 0
    for y in range(2, height - 2, 7):
        for x in range(2, width - 2, 7):
            color = image.getpixel((x, y))[:3]
            counter[color] += 1
            sampled += 1
            if min(color) >= 245:
                near_white += 1
    dominant = counter.most_common(1)[0][0] if counter else (0, 0, 0)
    share = near_white / sampled if sampled else 1.0
    if save:
        print(f"  截图 {image_tag}: {width}x{height} 色数={len(counter)} "
              f"主色={dominant} 近白占比={share:.2f} -> {path.name}")
    return {"colours": len(counter), "dominant": dominant,
            "white_share": share, "path": path if save else None}


def wait_devtools_painted(tag, hwnd, timeout=30.0):
    """等前端真的画出内容，别拿固定 sleep 赌。

    两个信号都要：标题从内核建窗时的 'DevToolsApp' 变成前端页面自己的标题
    （说明 devtools:// 那份文档加载完了），以及截图色数上得去（说明画面也到了）。
    实测 2.5 秒不够：同一份夹具，12 秒那次 425 色，2.5 秒那次 13 色。
    """
    initial = title(hwnd)
    stats = None
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        stats = shoot(tag, hwnd, save=False)
        if stats and stats["colours"] >= 60 and title(hwnd) != initial:
            break
        time.sleep(1.0)
    if stats:
        # 判定用的那一张要留盘：色数够不够是算出来的，画面到底是不是 DevTools
        # 得有人眼看过才算数。
        saved = shoot(tag, hwnd, save=True)
        stats = saved or stats
        print(f"  前端画面 {tag}: 色数={stats['colours']} "
              f"近白占比={stats['white_share']:.2f} "
              f"标题={initial!r} -> {title(hwnd)!r}")
    return stats


def wait_more_loads(count, needle, at_least=2, timeout=25.0):
    """等 |needle| 这条日志再多出 at_least 条，返回多出来的条数。

    /tick 夹具每 2 秒自己重载一次，所以这里不需要任何按键扳机。
    """
    before = count(needle)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if count(needle) - before >= at_least:
            break
        time.sleep(0.4)
    return count(needle) - before


def run_case(binary, run, port, tag, home_path, steps):
    profile = run / "Grancypher/Profiles" / tag
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}{home_path}",
        "ProxyMode": "System",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "HidePageScrollbars": True,
        "WindowOpacity": 1.0,
        "ColorMode": "Dark",
        "SurfaceMode": "Solid",
        "BookmarkBarMode": "Hidden",
        **GEOMETRY,
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_LOG_KEYS="1")
    log = run / "grancypher_host.log"
    if log.exists():
        log.unlink()
    stderr = (run / f"stderr-{tag}.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", tag], cwd=run,
                               env=env, stdout=stderr, stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    def count(needle):
        return sum(1 for line in text().splitlines() if needle in line)

    try:
        wait_for(lambda: "主框架加载完成" in text())
        main = wait_for(lambda: main_window(process.pid))
        time.sleep(1.5)
        print(f"== {tag} home={home_path}")
        return steps(process, main, text, count)
    finally:
        try:
            close_window(process.pid)
            process.wait(timeout=25)
        except Exception as error:  # noqa: BLE001
            print(f"  !! 收尾：{error}")
            for child in subprocess.run(
                    ["taskkill", "/T", "/F", "/PID", str(process.pid)],
                    capture_output=True, text=True).stdout.splitlines():
                print(f"  taskkill: {child}")
        stderr.close()


def case_f12(process, main, text, count):
    created_before = count("OnAfterCreated #")
    hidden_before = count("已隐藏页面滚动条")
    baseline = set(hwnd for hwnd, _ in top_windows_all(process.pid))
    got = toggle_f12_until(process, main, text, baseline,
                           "开发者工具：已打开", True)
    check("F12 走的是按键路径", "开发者工具：F12 触发" in text())
    check("F12 打开了 DevTools", "开发者工具：已打开" in text())
    # 外壳那个「把默认弹窗帧藏起来」的 CBT 钩子按样式认窗口，DevTools 前端
    # 窗口样式一模一样（顶层 + Chrome_WidgetWin_1 + 标题栏 + 可拉伸）。实测
    # 创建那一刻 CREATESTRUCT 的标题还是空串，所以只能靠 ShowDevTools 外围
    # 的放行标记；这两行就是「放行生效」和「没被顺手藏掉」的原文证据。
    check("DevTools 窗口走了放行路径",
          "开发者工具窗口交给内核显示" in text())
    check("DevTools 窗口没被当成默认弹窗帧藏起来",
          count("Chrome source frame hidden before first display") == 0,
          f"命中={count('Chrome source frame hidden before first display')}")
    for hwnd in got:
        print(f"  新窗口：hwnd={hwnd:#x} title={title(hwnd)!r} rect={rect(hwnd)}")
    check("F12 之后只多出一个新窗口", len(got) == 1, f"got={len(got)}")
    if not got:
        print("  没有可见的新窗口，本进程顶层窗口（不过滤窗口类）：")
        dump_windows(process.pid, baseline)
        print("  日志里最后 8 条和浏览器创建 / 开发者工具有关的行：")
        rows = [line for line in text().splitlines()
                if "OnAfterCreated" in line or "开发者工具" in line
                or "DevTools" in line]
        for line in rows[-8:]:
            print("    " + line)
        return
    window = got[0]
    stats = wait_devtools_painted(f"{process.pid}-open", window)
    if stats is not None:
        check("DevTools 前端画出了内容（不是空白 / 错误页）",
              stats["colours"] >= 60,
              f"色数={stats['colours']} 近白占比={stats['white_share']:.2f}")
        if stats["path"]:
            print(f"  画面留盘：{stats['path']}")
    check("DevTools browser 没被当成游戏窗格收进外壳",
          count("OnAfterCreated #") == created_before,
          f"before={created_before} after={count('OnAfterCreated #')}")

    # DevTools 开着的时候，进程内 CDP 还要能用：/tick 每 2 秒自己重载一次，
    # 每次主框架加载完成都会再发一次 Emulation.setScrollbarsHidden（太郎、
    # 用户脚本、静音走的是同一条通道）。
    loads = wait_more_loads(count, "主框架加载完成")
    time.sleep(1.5)
    check("DevTools 开着时页面还在正常加载", loads >= 2, f"新增={loads}")
    check("DevTools 开着时进程内 CDP 仍然成功",
          count("已隐藏页面滚动条") > hidden_before
          and count("设置滚动条可见性失败") == 0,
          f"hidden={hidden_before}->{count('已隐藏页面滚动条')} "
          f"失败={count('设置滚动条可见性失败')}")

    got = toggle_f12_until(process, main, text, baseline,
                           "开发者工具：已关闭", False, to=main)
    deadline = time.monotonic() + 6.0
    while time.monotonic() < deadline and devtools_windows(process.pid, baseline):
        time.sleep(0.5)
    check("再按一次 F12 关掉了 DevTools 窗口",
          "开发者工具：已关闭" in text()
          and not devtools_windows(process.pid, baseline),
          f"still={len(devtools_windows(process.pid, baseline))}")


def case_input(process, main, text, count):
    """夹具页整屏是一个自动聚焦的输入框。

    OnPreKeyEvent 在输入框聚焦时不拦任何按键（打字不能被打断），F12 是唯一
    例外——这条量的是那个例外真的存在。
    先用 F5 当对照组：它必须被记成「输入框内，交给页面」，否则说明焦点根本
    不在输入框里，F12 能开就只是恰好走通了普通路径。
    """
    baseline = set(hwnd for hwnd, _ in top_windows_all(process.pid))
    press_key(text, 0x74, 0x3F)
    check("对照组：输入框聚焦时 F5 被交给页面",
          wait_log(text, "按键 F5 → 输入框内，交给页面", timeout=8))
    got = toggle_f12_until(process, main, text, baseline,
                           "开发者工具：已打开", True)
    check("页面输入框聚焦时 F12 照样打开 DevTools",
          "开发者工具：已打开" in text())
    check("输入框场景开出了 DevTools 窗口", len(got) == 1, f"got={len(got)}")
    for hwnd in got:
        print(f"  新窗口：hwnd={hwnd:#x} title={title(hwnd)!r}")
    if got:
        stats = wait_devtools_painted(f"{process.pid}-input", got[0])
        check("输入框场景的前端也画出了内容",
              stats is not None and stats["colours"] >= 60,
              f"stats={stats}")


def case_menu(process, main, text, count):
    baseline = set(hwnd for hwnd, _ in top_windows_all(process.pid))
    driver = ROOT / "harness" / "tools" / "probe_devtools_menu.ps1"
    result = subprocess.run(
        ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
         "-File", str(driver), "-MainHwnd", str(main),
         "-AppPid", str(process.pid), "-ButtonChar", "E8E9",
         "-ItemName", "开发者工具"],
        capture_output=True, text=True, encoding="utf-8", errors="replace")
    print("  驱动：" + (result.stdout or "").strip()[-400:])
    if result.returncode != 0:
        print("  驱动报错：" + (result.stderr or "").strip()[-400:])
    check("菜单项存在且被触发", result.returncode == 0)
    opened = wait_for(lambda: "开发者工具：已打开" in text(), timeout=12)
    check("菜单打开 DevTools 成功", bool(opened))
    check("这条路径没有走 F12 分支", "开发者工具：F12 触发" not in text())
    time.sleep(2.0)  # 等 QMenu 弹窗自己拆掉，别让它的句柄混进新窗口计数
    got = devtools_windows(process.pid, baseline)
    check("菜单场景开出了 DevTools 窗口", len(got) == 1, f"got={len(got)}")
    for hwnd in got:
        print(f"  新窗口：hwnd={hwnd:#x} title={title(hwnd)!r}")
    if got:
        stats = wait_devtools_painted(f"{process.pid}-menu", got[0])
        check("菜单场景的前端也画出了内容",
              stats is not None and stats["colours"] >= 60,
              f"stats={stats}")


CASES = {"/": case_f12, "/input": case_input}


def main():
    global FAIL
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default=str(OUT / "grancypher_qt.exe"))
    parser.add_argument("--cases", default="f12,input,menu")
    args = parser.parse_args()
    enable_dpi_awareness()

    binary = Path(args.binary)
    if not binary.exists():
        print(f"找不到二进制：{binary}")
        return 2
    server = ThreadingHTTPServer(("127.0.0.1", 0), Page)
    port = server.server_address[1]
    threading.Thread(target=server.serve_forever, daemon=True).start()

    runners = {
        # /tick 会自己重载：这条量的是「DevTools 开着时 CDP 还活着」，
        # 扳机不能是按键（前端窗口拿走焦点后投给页面的按键不产生回调）。
        "f12": lambda run: run_case(binary, run, port, "dt-f12", "/tick",
                                    case_f12),
        "input": lambda run: run_case(binary, run, port, "dt-input", "/input",
                                      case_input),
        "menu": lambda run: run_case(binary, run, port, "dt-menu", "/",
                                     case_menu),
    }
    selected = [name for name in args.cases.split(",") if name in runners]
    for attempt in range(1, 4):
        with tempfile.TemporaryDirectory(prefix="gc-devtools-") as tmp:
            run = Path(tmp)
            try:
                for name in selected:
                    runners[name](run)
                break
            except Exception as error:  # noqa: BLE001
                import traceback
                traceback.print_exc()
                print(f"!! 第 {attempt} 次跑崩：{error}")
                if attempt == 3:
                    FAIL += 1
    print(f"== 合计 PASS={PASS} FAIL={FAIL}")
    server.shutdown()
    return 1 if FAIL else 0


if __name__ == "__main__":
    sys.exit(main())
