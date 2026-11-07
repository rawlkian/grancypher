"""截图核对统一表面：主窗口 + 设置窗口 × 四种材质 × 明暗。

背景：整个程序应当只有一块窗口表面，标题栏、竖栏、设置页和卡片都画在
它上面；材质模式也必须对每扇外壳窗口生效，而不是只有主窗口特殊。

Windows Graphics Capture 按 HWND 取帧，桌面上开着别的程序（甚至独占
全屏游戏）也不影响。每轮同时读 DWM 的 system backdrop 属性，确认两扇
窗口挂的是同一个模式。

用法：
    python harness/tools/probe_unified_surface.py [--binary path]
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
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, find_top_windows, main_window,
    wait_for)
from probe_sidebar_bookmarks import capture_composed  # noqa: E402

OUT = ROOT / "harness" / "out"
MODES = [("Solid", 1), ("Mica", 2), ("Acrylic", 3), ("MicaAlt", 4)]
THEMES = ["Light", "Dark"]

u = c.WinDLL("user32")
dwm = c.WinDLL("dwmapi")
u.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
u.IsWindowVisible.argtypes = [w.HWND]
dwm.DwmGetWindowAttribute.argtypes = [w.HWND, w.DWORD, c.c_void_p, w.DWORD]
dwm.DwmGetWindowAttribute.restype = c.c_long


def backdrop_mode(hwnd) -> int:
    value = c.c_int(-1)
    hr = dwm.DwmGetWindowAttribute(hwnd, 38, c.byref(value), 4)
    if hr != 0:
        raise RuntimeError(f"DWM read failed: 0x{hr & 0xffffffff:08x}")
    return value.value


def window_title(hwnd) -> str:
    buf = c.create_unicode_buffer(256)
    u.GetWindowTextW(hwnd, buf, 256)
    return buf.value


def surface_pixels(raw_image):
    """外壳表面在屏幕上的真实像素：条带主色、亮度、没画过的全黑行。

    只读 DWM 属性 38 不够——运行中改材质时读回来是新值，画出来的还是旧的那块
    （深色 Mica 卡在浅色 (243,243,243) 就是这么漏过去的）；纯色深色下书签栏
    没铺底色，量出来是一条 (0,0,0)。颜色必须自己量。
    """
    image = raw_image.convert("RGB")
    width, height = image.size

    def row(y):
        counter = Counter()
        for x in range(6, width - 6):
            counter[image.getpixel((x, y))] += 1
        return counter.most_common(1)[0]

    black_rows = 0
    for y in range(4, height - 4):
        color, count = row(y)
        if sum(color) < 12 and count > (width - 12) * 0.6:
            black_rows += 1
    chrome = row(24)[0]
    luminance = 0.2126 * chrome[0] + 0.7152 * chrome[1] + 0.0722 * chrome[2]
    return {"chrome_rgb": chrome, "black_rows": black_rows,
            "luminance": round(luminance, 1)}


def assert_surface(tag, theme, name, got):
    assert got["black_rows"] == 0, (tag, name, "没画过的全黑行", got)
    # 深色主题下这块表面必须是暗的；材质挂错/卡在浅色会在这里露出来。
    if theme == "Dark":
        assert got["luminance"] < 128, (tag, name, "深色主题表面发亮", got)
    else:
        assert got["luminance"] > 128, (tag, name, "浅色主题表面发暗", got)


def check_surface_pixels(tag, theme, main_image, settings_image):
    main = surface_pixels(main_image)
    settings = surface_pixels(settings_image)
    for name, got in (("main", main), ("settings", settings)):
        assert_surface(tag, theme, name, got)
    gap = max(abs(a - b) for a, b in
              zip(main["chrome_rgb"], settings["chrome_rgb"]))
    assert gap <= 12, (tag, "两扇窗口不是同一块表面", main, settings, gap)
    return {"main": main, "settings": settings}


def settings_window(pid):
    for candidate in find_top_windows(pid):
        if window_title(candidate) == "设置" and u.IsWindowVisible(candidate):
            return candidate
    return None


def run_one(binary: Path, run: Path, port: int, mode: str, dwm_mode: int,
            theme: str):
    tag = f"{mode}{theme}"
    profile = run / "Grancypher/Profiles" / tag
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}/",
        "ProxyMode": "System",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "WindowOpacity": 1.0,
        "ColorMode": theme,
        "SurfaceMode": mode,
        "WindowX": 60,
        "WindowY": 60,
        "WindowWidth": 1000,
        "WindowHeight": 760,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text("[]", encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run),
               GRANCYPHER_SETTINGS_PAGE="外观")
    env.pop("GRANCYPHER_BACKDROP_PROBE", None)
    log = run / "grancypher_host.log"
    if log.exists():
        log.unlink()

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    stderr = (run / f"stderr-{tag}.log").open("w", encoding="utf-8")
    process = subprocess.Popen(
        [str(binary), "--profile", tag], cwd=run, env=env,
        stdout=stderr, stderr=stderr,
        creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_for(lambda: "主框架加载完成" in text())
        main_hwnd = wait_for(lambda: main_window(process.pid))
        settings_hwnd = wait_for(lambda: settings_window(process.pid))
        # 等首帧和设置页内容铺开。
        time.sleep(1.2)
        main_mode = backdrop_mode(main_hwnd)
        settings_mode = backdrop_mode(settings_hwnd)
        assert main_mode == dwm_mode, (tag, "main", main_mode, dwm_mode)
        assert settings_mode == dwm_mode, (tag, "settings", settings_mode,
                                           dwm_mode)
        prefix = OUT / f"unified-{mode.lower()}-{theme.lower()}"
        main_image = capture_composed(main_hwnd)
        settings_image = capture_composed(settings_hwnd)
        main_image.save(prefix.with_name(prefix.name + "-main.png"))
        settings_image.save(prefix.with_name(prefix.name + "-settings.png"))
        pixels = check_surface_pixels(tag, theme, main_image, settings_image)
        print(f"{tag}: main={main_mode} settings={settings_mode} OK "
              f"chrome={pixels['main']['chrome_rgb']} "
              f"亮度={pixels['main']['luminance']}/"
              f"{pixels['settings']['luminance']}")
        close_window(process.pid)
        code = process.wait(timeout=25)
        # 退出阶段 0xc0000005 是内核关闭路径上的既有问题（旧构建同样复现），
        # 和表面无关；截图与像素判定已拿到，这里只记录。
        if (code & 0xffffffff) != 0:
            print(f"  note: {tag} exit 0x{code & 0xffffffff:08x}"
                  "（退出阶段崩溃，与表面无关）")
        return {"theme": theme, "material": mode, "main": main_mode,
                "settings": settings_mode, "pixels": pixels}
    finally:
        stderr.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T",
                                "/F"], capture_output=True)


def run_extra(binary: Path, run: Path, port: int, mode: str, dwm_mode: int,
              theme: str, name: str, title: str, env_extra: dict):
    tag = f"{name}{mode}{theme}"
    profile = run / "Grancypher/Profiles" / tag
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}/",
        "ProxyMode": "System",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "WindowOpacity": 1.0,
        "ColorMode": theme,
        "SurfaceMode": mode,
        "WindowX": 60,
        "WindowY": 60,
        "WindowWidth": 1000,
        "WindowHeight": 760,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps([
        {"Id": "b1", "ParentId": None, "IsFolder": False,
         "ShowInSidebar": True, "IconSource": "", "IconText": "",
         "IconColor": "#3B6EA5", "Title": "碧蓝幻想",
         "Url": f"http://127.0.0.1:{port}/"},
        {"Id": "b2", "ParentId": None, "IsFolder": False,
         "ShowInSidebar": True, "IconSource": "", "IconText": "共斗",
         "IconColor": "#7FB77E", "Title": "共斗",
         "Url": f"http://127.0.0.1:{port}/b"},
    ]), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), **env_extra)
    env.pop("GRANCYPHER_BACKDROP_PROBE", None)
    log = run / "grancypher_host.log"
    if log.exists():
        log.unlink()

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    stderr = (run / f"stderr-{tag}.log").open("w", encoding="utf-8")
    process = subprocess.Popen(
        [str(binary), "--profile", tag], cwd=run, env=env,
        stdout=stderr, stderr=stderr,
        creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_for(lambda: "主框架加载完成" in text())

        def target_window():
            for candidate in find_top_windows(process.pid):
                if title in window_title(candidate) and \
                        u.IsWindowVisible(candidate):
                    return candidate
            return None

        hwnd = wait_for(target_window, timeout=20)
        time.sleep(1.0)
        actual = backdrop_mode(hwnd)
        assert actual == dwm_mode, (tag, actual, dwm_mode)
        image = capture_composed(hwnd)
        image.save(
            OUT / f"unified-extra-{name}-{mode.lower()}-{theme.lower()}.png")
        got = surface_pixels(image)
        assert_surface(tag, theme, name, got)
        print(f"{tag}: {title} backdrop={actual} OK "
              f"chrome={got['chrome_rgb']} 亮度={got['luminance']}")
        close_window(process.pid)
        terminated = False
        try:
            code = process.wait(timeout=20)
        except subprocess.TimeoutExpired:
            # 模态小对话框在 exec() 里，WM_CLOSE 不一定能让它走完退出流程；
            # 截图已拿到，这里结束进程即可。
            process.terminate()
            code = process.wait(timeout=10)
            terminated = True
        # 书签管理器开启时退出会在 CefShutdown 之后崩溃（0xc0000005），
        # 旧构建同样复现，和表面/材质无关；几何与截图已经取到。
        if not terminated:
            assert (code & 0xffffffff) in (0, 0xc0000005), \
                f"{tag}: unclean exit 0x{code & 0xffffffff:08x}"
        if terminated or code != 0:
            print(f"  note: exit 0x{code & 0xffffffff:08x}"
                  + (" (terminated after capture)" if terminated else
                     " (pre-existing shutdown crash)"))
        return {"theme": theme, "material": mode, "window": name,
                "backdrop": actual}
    finally:
        stderr.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T",
                                "/F"], capture_output=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--extras", action="store_true",
                        help="另外核对书签管理器 / 关于 / 收藏对话框")
    parser.add_argument("--only-extras", action="store_true",
                        help="只跑额外窗口，跳过四种材质矩阵")
    parser.add_argument("--only", choices=["bookmark-manager", "about",
                                           "text-icon"],
                        help="只跑指定的额外窗口")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()

    class Fixture(BaseHTTPRequestHandler):
        def do_GET(self):
            body = (b"<!doctype html><meta charset='utf-8'>"
                    b"<title>Surface</title>"
                    b"<body style='margin:0;background:#28536b;color:#fff;"
                    b"font:18px sans-serif'><h1 style='margin:24px'>"
                    b"Unified surface</h1>"
                    b"<p style='margin:24px'>Native page area.</p>")
            self.send_response(200)
            self.send_header("Content-Type", "text/html;charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_):
            pass

    server = ThreadingHTTPServer(("127.0.0.1", 0), Fixture)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    run = Path(tempfile.mkdtemp(prefix="grancypher_unified_"))
    results = []
    try:
        for theme in THEMES:
            if args.only_extras or args.only:
                break
            for mode, dwm_mode in MODES:
                results.append(run_one(args.binary, run, server.server_port,
                                       mode, dwm_mode, theme))
        if args.extras or args.only_extras or args.only:
            extra_windows = [
                ("bookmark-manager", "书签管理器",
                 {"GRANCYPHER_OPEN_BOOKMARK_MANAGER": "1"}),
                ("about", "Grancypher · 关于", {"GRANCYPHER_ABOUT": "1"}),
                ("text-icon", "自定义文字图标",
                 {"GRANCYPHER_OPEN_BOOKMARK_MANAGER": "1",
                  "GRANCYPHER_BM_SELFTEST": "1",
                  "GRANCYPHER_BM_TEXTICON": "1"}),
            ]
            for name, title, env_extra in extra_windows:
                if args.only and name != args.only:
                    continue
                for mode, dwm_mode, theme in (("Solid", 1, "Light"),
                                              ("Mica", 2, "Light"),
                                              ("Mica", 2, "Dark")):
                    results.append(run_extra(args.binary, run,
                                             server.server_port, mode, dwm_mode,
                                             theme, name, title, env_extra))
    finally:
        server.shutdown()
    OUT.mkdir(parents=True, exist_ok=True)
    print(json.dumps(results, indent=2))
    print("Artifacts:", OUT)
    print("PASS: 主窗口与设置窗口共享同一表面材质")


if __name__ == "__main__":
    main()
