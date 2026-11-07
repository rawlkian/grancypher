"""Accent color: applied at cold start and tinting the shell surfaces.

Launches the Qt host twice per theme (light/dark), once with a warm orange
accent and once with a cool blue one, never opening the settings dialog:

  * the rail (BasicBase, 12% tint) must move toward the configured accent;
  * the title bar (vendor gradient, 16% tint) must do the same;
  * a run where the accent is ignored would produce identical pixels for
    both accents, so the comparison itself proves the accent is read at
    startup rather than only when the settings page is constructed.

Usage: python harness/tools/probe_accent_color.py [--binary path]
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
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)
from probe_sidebar_bookmarks import (  # noqa: E402
    Handler, capture_composed, client_origin_in_image)
from cdp import _http_get  # noqa: E402

# 旧版 AppearanceService 的预设色，方向差异最大的一对：橙 vs 蓝。
WARM = "#D98E73"
COOL = "#88AEE0"
TITLE_X_FRACTIONS = (0.35, 0.45, 0.55, 0.65)


def median(values):
    ordered = sorted(values)
    return ordered[len(ordered) // 2]


def median_pixel(image, origin, scale, xs, y):
    reds, greens, blues = [], [], []
    for fraction in xs:
        pixel = image.getpixel((origin[0] + round(fraction * image.width),
                                origin[1] + round(y * scale)))
        reds.append(pixel[0])
        greens.append(pixel[1])
        blues.append(pixel[2])
    return (median(reds), median(greens), median(blues))


def launch(binary, run, port, mode, accent, tag):
    profile = run / f"Grancypher/Profiles/Accent{tag}"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}/a",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "HidePageScrollbars": False,
        "RuntimeLogEnabled": True,
        "ColorMode": mode,
        "AccentColor": accent,
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 60,
        "SidebarOnLeft": True,
        "SidebarWidth": 34,
        "SidebarSectionOrder": ["Bookmarks", "Tools", "Navigation"],
        "SidebarSectionWeights": {"Bookmarks": 0.4, "Tools": 0.3,
                                  "Navigation": 0.3},
        "SidebarLayoutLocked": False,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text("[]", encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run))
    log = run / "grancypher_host.log"
    if log.exists():
        log.unlink()

    def text():
        if process.poll() is not None:
            raise RuntimeError(f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    stderr = (run / f"stderr-{tag}.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", f"Accent{tag}"],
                               cwd=run, env=env, stdout=stderr, stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_for(lambda: "主框架加载完成" in text())
        match = wait_for(lambda: re.search(r"调试端口: (\d+)", text()))
        target = wait_for(lambda: next(
            (t for t in _http_get("/json/list", int(match.group(1)))
             if t["type"] == "page"), None))
        assert target, "no debug target"
        # 冷启动即生效：不要打开设置窗口，像素检查必须看到强调色。
        assert "设置窗口控件" not in text()
        top = main_window(process.pid)
        assert top, "no shell window"
        scale = window_scale(top)
        # 等 CEF 把页面画出来，截图里才不会只剩黑底（不影响取样点）。
        time.sleep(1.2)
        image = capture_composed(top)
        image.save(run / f"window-{tag}.png")
        origin = client_origin_in_image(top)
        rail = image.getpixel((origin[0] + round(20 * scale),
                               origin[1] + round(200 * scale)))
        title = median_pixel(image, origin, scale, TITLE_X_FRACTIONS, 18)
        print(tag, "title:", title, "rail:", rail)
        close_window(process.pid)
        assert process.wait(timeout=20) == 0
        return title, rail
    finally:
        stderr.close()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)


def check_direction(mode, surface, warm, cool, min_red, max_blue_delta):
    d_red = warm[0] - cool[0]
    d_blue = warm[2] - cool[2]
    print(mode, surface, "warm-cool delta: (%+d,%+d,%+d)"
          % (d_red, warm[1] - cool[1], d_blue))
    assert d_red >= min_red, (mode, surface, warm, cool)
    assert d_blue <= max_blue_delta, (mode, surface, warm, cool)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    run = Path(tempfile.mkdtemp(prefix="grancypher_accent_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    enable_dpi_awareness()
    try:
        for mode in ("Light", "Dark"):
            warm_title, warm_rail = launch(
                args.binary, run, server.server_port, mode, WARM,
                f"{mode}Warm")
            cool_title, cool_rail = launch(
                args.binary, run, server.server_port, mode, COOL,
                f"{mode}Cool")
            # 统一表面模型下整窗共用一块 WindowBase 表面，强调色以 4% 混入；
            # 竖栏不再单独铺 BasicBase（12%），所以两者方向一致、幅度更小。
            check_direction(mode, "rail", warm_rail, cool_rail,
                            min_red=2, max_blue_delta=-2)
            check_direction(mode, "title", warm_title, cool_title,
                            min_red=2, max_blue_delta=-2)
    finally:
        server.shutdown()
    print("PASS: accent applies on cold start and tints rail + title bar")
    print("Artifacts:", run)


if __name__ == "__main__":
    main()
