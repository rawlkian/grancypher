"""Game pane + rail are one window surface with DWM-rounded corners.

The game webview and the rail fill the whole client area below the title bar
(no gutter, no page-side corner mask). The window itself rounds its four
corners via DWMWCP_ROUND, which clips the composed child surfaces, and the
rail paints no background so it shows the same window surface as the title
bar. This probe starts the Qt host against a solid-color fixture and, for both
rail sides, checks:

  * no page-side corner mask / globals are injected;
  * the game content reaches the window edges (no shell-colored notch);
  * the rail shows the window surface (top ≈ title bar, bottom ≈ WindowBase);
  * the window's bottom corners are transparent in the composed frame, i.e.
    DWM clipped the game/rail content there.

Usage: python harness/tools/probe_game_corners.py [--binary path]
"""
import argparse
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    _descendants, close_window, enable_dpi_awareness, main_window, wait_for)
from cdp import CDP, _http_get  # noqa: E402

PAGE = (b"<!doctype html><meta charset='utf-8'><title>corners</title>"
        b"<style>html,body{margin:0;width:100%;height:100%;background:#ff8800}"
        b"</style><body></body>")
PAGE_RGB = (255, 136, 0)
# ElaSkybound Dawn 窗口渐变底端（WindowBase 混入默认强调色后）的实测值。
SHELL_RGB = (227, 234, 238)
APP_BAR_DIP = 30
RAIL_W_DIP = 34


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *_args):
        pass


def pane_rects(top):
    user32 = ctypes.WinDLL("user32")
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    out = []
    for hwnd in _descendants(top):
        name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, name, 256)
        if not name.value.startswith("Chrome_WidgetWin"):
            continue
        rect = wintypes.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        if rect.right - rect.left > 100 and rect.bottom - rect.top > 100:
            out.append((rect.left, rect.top, rect.right, rect.bottom))
    return sorted(out)


def close_rgb(pixel, expected, tolerance=8):
    return max(abs(a - b) for a, b in zip(pixel[:3], expected)) <= tolerance


def capture_composed(top):
    """Grab the composed window without depending on screen z-order.

    Windows Graphics Capture reads the window's own composition, including the
    CEF child rendered through DirectComposition, and keeps DWM's rounded-corner
    alpha in the frame buffer instead of showing desktop pixels.
    """
    from windows_capture import WindowsCapture
    ready = threading.Event()
    frames = []
    capture = WindowsCapture(window_hwnd=top, cursor_capture=False,
                             draw_border=False, secondary_window=False)

    @capture.event
    def on_frame_arrived(frame, _control):
        frames[:] = [frame.frame_buffer.copy()]
        ready.set()

    @capture.event
    def on_closed():
        ready.set()

    control = capture.start_free_threaded()
    try:
        assert ready.wait(10) and frames, "no composed window frame"
        return Image.fromarray(frames[-1][:, :, [2, 1, 0, 3]])
    finally:
        control.stop()


def run_case(binary, url, sidebar_on_left):
    name = "CornersLeft" if sidebar_on_left else "CornersRight"
    run = Path(tempfile.mkdtemp(prefix=f"grancypher_{name}_"))
    profile = run / "Grancypher/Profiles" / name
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": url,
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 60,
        "SidebarOnLeft": sidebar_on_left,
        "SidebarWidth": RAIL_W_DIP,
    }), encoding="utf-8")
    # 地址栏是盖在游戏区顶部的独立窗口，会挡住上面两个角。
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run))
    log = run / "grancypher_host.log"
    process = None

    def text():
        if process.poll() is not None:
            raise RuntimeError(f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    print(f"== case: sidebar {'left' if sidebar_on_left else 'right'} ==")
    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(binary), "--profile", name],
                                   cwd=run, env=env, stdout=output, stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            match = wait_for(lambda: re.search(r"调试端口: (\d+)", text()))
            port = int(match.group(1))
            wait_for(lambda: "主框架加载完成" in text())
            target = wait_for(lambda: next(
                (t for t in _http_get("/json/list", port) if t["type"] == "page"),
                None))

            # 页面里不应再有角遮罩（旧方案会注入 #grancypher-pane-corners）。
            with CDP(target["webSocketDebuggerUrl"]) as channel:
                def value(expression):
                    return channel.send(
                        "Runtime.evaluate",
                        {"expression": expression, "returnByValue": True}
                    )["result"].get("value")
                wait_for(lambda: value("document.readyState") == "complete")
                mask = value("""(() => JSON.stringify({
                    node: !!document.getElementById('grancypher-pane-corners'),
                    radius: typeof window.__grancypherPaneCornerRadius,
                    corners: typeof window.__grancypherPaneCornerCorners,
                }))()""")
            info = json.loads(mask)
            print("page corner state:", info)
            assert not info["node"], info
            assert info["radius"] == "undefined", info
            assert info["corners"] == "undefined", info

            top = main_window(process.pid)
            assert top, "no shell window"
            wait_for(lambda: pane_rects(top), timeout=20)
            pane = pane_rects(top)[0]
            user32 = ctypes.WinDLL("user32")
            scale = user32.GetDpiForWindow(top) / 96.0
            outer = wintypes.RECT()
            user32.GetWindowRect(top, ctypes.byref(outer))
            win_w = outer.right - outer.left
            win_h = outer.bottom - outer.top
            x0 = pane[0] - outer.left
            y0 = pane[1] - outer.top
            pane_w = pane[2] - pane[0]
            pane_h = pane[3] - pane[1]

            time.sleep(0.4)
            for attempt in range(20):
                raw = capture_composed(top)
                center = raw.getpixel((x0 + pane_w // 2, y0 + pane_h // 2))
                if close_rgb(center, PAGE_RGB):
                    break
                print(f"capture not painted yet ({attempt}):", center)
                time.sleep(0.3)
            raw.save(run / "window.png")
            image = raw.convert("RGB")
            width, height = image.size
            print("window:", (win_w, win_h), "pane at:", (x0, y0, pane_w, pane_h),
                  "scale:", scale)

            # 游戏区四角都不再有外壳色缺口：
            #   上两角在标题栏下面，下两角贴着窗口边。
            # 底部弧外的像素会被 DWM 裁掉，采样点要落在弧内。
            inset = round(18 * scale)
            pane_points = {
                "lt": (x0 + 1, y0 + 1),
                "rt": (x0 + pane_w - 2, y0 + 1),
                "lb": (x0 + inset, y0 + pane_h - inset),
                "rb": (x0 + pane_w - 2 - inset, y0 + pane_h - inset),
            }
            for corner, point in pane_points.items():
                pixel = image.getpixel(point)
                print(f"pane {corner} {point}:", pixel)
                assert close_rgb(pixel, PAGE_RGB), (corner, pixel)

            # 竖栏不铺自己的底色，透出窗口表面：顶端和标题栏同色，
            # 底端等于窗口渐变终点。暖白（BasicBase）会让蓝色分量低于红色。
            rail_w = round(RAIL_W_DIP * scale)
            rail_x = rail_w // 2 if sidebar_on_left else width - rail_w // 2
            appbar = round(APP_BAR_DIP * scale)
            title_px = image.getpixel((width // 2, appbar // 2))
            rail_top = image.getpixel((rail_x, appbar + 6))
            rail_bottom = image.getpixel((rail_x, height - 8))
            print("title:", title_px, "rail top:", rail_top,
                  "rail bottom:", rail_bottom)
            assert close_rgb(title_px, rail_top, tolerance=8), (title_px, rail_top)
            assert close_rgb(rail_bottom, SHELL_RGB, tolerance=6), rail_bottom
            assert rail_top[2] >= rail_top[0], rail_top
            assert 0 <= rail_top[0] - rail_bottom[0] <= 10, (rail_top, rail_bottom)

            # 窗口底部两角由 DWM 圆角裁掉：合成帧里角外是透明的
            # （alpha < 255）。再往里 20 DIP 应该是实心内容/表面。
            def alpha(x, y):
                return raw.getpixel((x, y))[3]

            for corner, point in {
                "win-bl": (2, height - 3),
                "win-br": (width - 3, height - 3),
            }.items():
                print(corner, "alpha:", alpha(*point))
                assert alpha(*point) < 160, (corner, alpha(*point))
            deep = round(20 * scale)
            for point in [(deep, height - deep), (width - 1 - deep, height - deep)]:
                assert alpha(*point) == 255, (point, alpha(*point))

            # 供人工核对：整窗 + 底部两角放大图。
            for tag, box in {
                "bl": (0, height - round(60 * scale), round(90 * scale), height),
                "br": (width - round(120 * scale), height - round(60 * scale),
                       width, height),
            }.items():
                image.crop(box).resize(
                    ((box[2] - box[0]) * 4, (box[3] - box[1]) * 4),
                    Image.NEAREST).save(run / f"win-{tag}.png")

            close_window(process.pid)
            assert process.wait(timeout=20) == 0
            print(f"PASS: {name}")
            print("Artifacts:", run)
        finally:
            if process.poll() is None:
                close_window(process.pid)
                try:
                    process.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                                   capture_output=True)
            print("Log:", log)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    url = f"http://127.0.0.1:{server.server_port}/"
    try:
        for sidebar_on_left in (False, True):
            run_case(args.binary, url, sidebar_on_left)
    finally:
        server.shutdown()


if __name__ == "__main__":
    main()
