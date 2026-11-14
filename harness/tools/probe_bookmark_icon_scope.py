"""图标管理「书签区」的显隐 / 顺序必须对贴边栏和悬浮栏生效。

竖栏书签段早就读 ToolOrder / HiddenTools；贴边栏（Top / Bottom）和悬浮栏
过去无条件画「书签菜单」和「收藏当前页面」。这里分别验证：

  * Top 栏隐藏书签菜单后只剩一格工具按钮，点它开的是收藏对话框；
  * ToolOrder 把收藏排到前面后，第一格也是收藏；
  * 悬浮栏隐藏任一条目后少一行（用窗口高度差量出来）。

Usage: python harness/tools/probe_bookmark_icon_scope.py [--binary path]
"""
import argparse
import ctypes
import json
import os
import re
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)
from probe_popup_window import top_level_windows  # noqa: E402
from probe_sidebar_bookmarks import bookmark, post_click  # noqa: E402
from probe_sidebar_icons import WM_CLOSE, find_window  # noqa: E402

DUMMY = "data:text/html,<title>icon scope fixture</title><p>fixture</p>"


def launch(binary, name, settings, bookmarks):
    run = Path(tempfile.mkdtemp(prefix="grancypher_icon_scope_"))
    profile = run / "Grancypher/Profiles" / name
    profile.mkdir(parents=True)
    settings = dict(settings, HomeUrl=DUMMY, CheckForUpdatesOnStartup=False,
                    RuntimeLogEnabled=True, ColorMode="Light",
                    WindowWidth=900, WindowHeight=780,
                    WindowX=80, WindowY=60)
    (profile / "settings.json").write_text(json.dumps(settings),
                                           encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps(bookmarks),
                                            encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_LOG_SIDEBAR="1")
    log = run / "grancypher_host.log"
    stderr = (run / "stderr.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", name], cwd=run,
                               env=env, stdout=stderr, stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    try:
        wait_for(lambda: "主框架加载完成" in text(), timeout=40)
    except Exception:
        stderr.close()
        raise
    return process, run, text, stderr


def settle_cells(text):
    """窗口初建时栏宽会变几次，取连续两次相同的格子宽列表。"""
    previous = None
    for _ in range(40):
        matches = re.findall(r"书签栏格子宽:([^\n]*)", text())
        current = matches[-1] if matches else None
        if current is not None and current == previous:
            return [int(v) for v in current.split()]
        previous = current
        time.sleep(0.25)
    raise AssertionError("cell widths never settled")


def first_cell(text):
    matches = re.findall(r"书签栏星标 @ (\d+),(\d+) (\d+)x(\d+)", text())
    assert matches, "bar star geometry not logged"
    return tuple(int(v) for v in matches[-1])


def close_dialog(process, title):
    dialog = find_window(process.pid, title)
    if dialog is not None:
        ctypes.windll.user32.PostMessageW(wintypes.HWND(dialog), WM_CLOSE, 0, 0)
        wait_for(lambda: find_window(process.pid, title) is None, timeout=10)


def finish(process, stderr):
    close_window(process.pid)
    assert process.wait(timeout=20) == 0
    stderr.close()


def docked_cases(binary):
    bookmarks = [bookmark(i + 1, title, "about:blank")
                 for i, title in enumerate(["甲", "乙", "丙"])]
    top = {"BookmarkBarMode": "Top", "BookmarkEmbeddedDisplay": "Icons",
           "BookmarkEmbeddedMaxRows": 1}

    # 1) 书签菜单隐藏：只留收藏一格。
    process, run, text, stderr = launch(
        binary, "ScopeDock", dict(top, HiddenTools=["bookmarks:menu"]),
        bookmarks)
    try:
        wait_for(lambda: "书签栏格子宽:" in text(), timeout=30)
        widths = settle_cells(text)
        print("菜单隐藏 cells:", widths)
        assert len(widths) == 1 + len(bookmarks), widths
        top_window = main_window(process.pid)
        assert top_window, "no shell window"
        scale = window_scale(top_window)
        sx, sy, sw, sh = first_cell(text)
        post_click(top_window, round((sx + sw / 2) * scale),
                   round((sy + sh / 2) * scale))
        wait_for(lambda: find_window(process.pid, "收藏当前页面"), timeout=15)
        close_dialog(process, "收藏当前页面")
        print("菜单隐藏：第一格 = 收藏，OK")
    finally:
        finish(process, stderr)

    # 2) 顺序调换：收藏排第一，第二格仍是书签菜单。
    process, run, text, stderr = launch(
        binary, "ScopeOrder",
        dict(top, ToolOrder=["bookmarks:add", "bookmarks:menu"]), bookmarks)
    try:
        wait_for(lambda: "书签栏格子宽:" in text(), timeout=30)
        widths = settle_cells(text)
        print("收藏优先 cells:", widths)
        assert len(widths) == 2 + len(bookmarks), widths
        top_window = main_window(process.pid)
        assert top_window, "no shell window"
        scale = window_scale(top_window)
        sx, sy, sw, sh = first_cell(text)
        post_click(top_window, round((sx + sw / 2) * scale),
                   round((sy + sh / 2) * scale))
        wait_for(lambda: find_window(process.pid, "收藏当前页面"), timeout=15)
        close_dialog(process, "收藏当前页面")
        post_click(top_window, round((sx + sw + sw / 2) * scale),
                   round((sy + sh / 2) * scale))
        wait_for(lambda: "书签菜单: 收藏入口=1" in text(), timeout=15)
        print("收藏优先：第一格 = 收藏，第二格 = 菜单，OK")
    finally:
        finish(process, stderr)


def floating_height(binary, name, hidden):
    settings = {"BookmarkBarMode": "Floating", "BookmarkFloatDisplay": "Icons",
                "BookmarkFloatSide": "Left", "BookmarkFloatDocked": True,
                "HiddenTools": hidden}
    process, run, text, stderr = launch(binary, name, settings, [])
    try:
        top_window = main_window(process.pid)
        assert top_window, "no shell window"
        scale = window_scale(top_window)

        def panel():
            windows = [w for w in top_level_windows(process.pid)
                       if w["hwnd"] != top_window]
            return windows[0] if windows else None

        wait_for(panel, timeout=30)
        time.sleep(0.5)
        window = panel()
        height = window["rect"][3]
        print(name, "悬浮栏高:", height, "px")
        return height, scale
    finally:
        finish(process, stderr)


def floating_cases(binary):
    both, scale = floating_height(binary, "ScopeFloatBoth", [])
    no_add, _ = floating_height(binary, "ScopeFloatNoAdd", ["bookmarks:add"])
    no_menu, _ = floating_height(binary, "ScopeFloatNoMenu",
                                 ["bookmarks:menu"])
    # 悬浮栏行高 28 DIP；窗口总高 = 2 + 行数 × 行高，差一行就是差一行。
    row_px = round(28 * scale)
    assert abs((both - no_add) - row_px) <= 3, (both, no_add, row_px)
    assert abs((both - no_menu) - row_px) <= 3, (both, no_menu, row_px)
    print("悬浮栏：隐藏任一条目都少一行，OK")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()
    docked_cases(args.binary)
    floating_cases(args.binary)
    print("PASS: 书签区显隐 / 顺序对贴边栏和悬浮栏生效")


if __name__ == "__main__":
    main()
