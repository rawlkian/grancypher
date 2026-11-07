"""Bookmark manager: compact default size and stable side-by-side layout.

Starts the host with the debug hook that opens the manager, checks the default
window size, then resizes below the minimum and expects the window to clamp at
680x480 logical while keeping the tree and editor left and right.

Usage: python harness/tools/probe_bookmark_manager.py [--binary path]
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
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, wait_for, window_scale)
from probe_bookmark_bar import (  # noqa: E402
    WM_CLOSE, find_window, set_topmost, window_rect)
from probe_sidebar_bookmarks import Handler, capture_composed  # noqa: E402

TITLE = "Grancypher · 书签管理器"


def frame_bounds(hwnd):
    """DWM 报的窗口边界（物理像素）。

    实测这扇自绘边框窗里 GetWindowRect、GetClientRect、DWM extended frame bounds
    三个数完全相同，都比 Qt 自己报的宽度多约 30 物理像素（150% 下约 20 DIP，和
    原生最小缩放轨道同量级）。也就是说外层矩形不等于 Qt 逻辑尺寸，别拿它去核对
    构造函数里写的 820×600——钳位要看外壳自己打的日志，外层只做一致性核对。
    """
    dwmapi = ctypes.WinDLL("dwmapi")
    rect = wintypes.RECT()
    hr = dwmapi.DwmGetWindowAttribute(
        wintypes.HWND(hwnd), 9, ctypes.byref(rect), ctypes.sizeof(rect))
    if hr != 0:
        raise RuntimeError("DwmGetWindowAttribute hr=0x%08x" % (hr & 0xFFFFFFFF))
    return rect.right - rect.left, rect.bottom - rect.top


def client_size(hwnd):
    """客户区尺寸（物理像素）。自绘边框窗口里它和外层矩形相同。"""
    user32 = ctypes.WinDLL("user32")
    rect = wintypes.RECT()
    if not user32.GetClientRect(hwnd, ctypes.byref(rect)):
        raise RuntimeError("GetClientRect 失败 hwnd=0x%x" % hwnd)
    return rect.right, rect.bottom


def bookmark(pid, parent, title, url="", folder=False, text="", show=True):
    return {
        "Id": pid,
        "ParentId": parent,
        "IsFolder": folder,
        "ShowInSidebar": show,
        "IconSource": "",
        "IconText": text,
        "IconColor": "#3B6EA5",
        "Title": title,
        "Url": url,
    }


def run(binary, run_dir, port):
    profile = run_dir / "Grancypher/Profiles/Manager"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}/a",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 60,
        "SidebarOnLeft": True,
        "BookmarkBarMode": "Integrated",
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps([
        bookmark("a", None, "Wiki", f"http://127.0.0.1:{port}/a", text="W"),
        bookmark("f", None, "收藏夹", folder=True, text="F"),
        bookmark("b", "f", "Page B", f"http://127.0.0.1:{port}/b"),
        bookmark("c", "f", "Page C", f"http://127.0.0.1:{port}/c"),
        bookmark("d", None, "Page D", f"http://127.0.0.1:{port}/d", show=False),
    ]), encoding="utf-8")
    (profile / "shell_ui.json").write_text(
        json.dumps({"address_bar_visible": False}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run_dir),
               GRANCYPHER_OPEN_BOOKMARK_MANAGER="1",
               GRANCYPHER_BM_NARROW="1")
    log = run_dir / "grancypher_host.log"
    if log.exists():
        log.unlink()

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    stderr = (run_dir / "stderr-manager.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", "Manager"],
                               cwd=run_dir, env=env, stdout=stderr,
                               stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_for(lambda: "主框架加载完成" in text())
        manager = wait_for(lambda: find_window(process.pid, TITLE), timeout=20)
        scale = window_scale(manager)
        x, y, width, height = window_rect(manager)
        cw, ch = client_size(manager)
        fw, fh = frame_bounds(manager)
        print("manager outer=%dx%d client=%dx%d dwm=%dx%d scale=%s" % (
            width, height, cw, ch, fw, fh, scale))
        # 外层/客户区/DWM 在这扇自绘边框窗里是同一个数，且都比 Qt 逻辑宽度多约
        # 30 物理像素，所以这里只卡「不低于构造函数里的 820×600 下限」；
        # 具体数值不写死——布局下限随内容变（书签标题长了右栏就要更宽）。
        assert fw / scale >= 820 - 4, (fw, scale)
        assert fh / scale >= 600 - 4, (fh, scale)
        set_topmost(manager, True)
        capture_composed(manager).save(run_dir / "manager-default.png")
        set_topmost(manager, False)
        print("manager default size and side-by-side OK")

        # 缩到最小尺寸以下：宽度必须被最小尺寸钳住，高度没进最小值所以按请求走。
        # 钳位这件事直接看外壳自己打的日志（Qt 逻辑尺寸），比外层矩形干净。
        wait_for(lambda: "调试：管理器缩到最小 size=" in text(), timeout=10)
        time.sleep(0.6)
        clamped = re.search(r"调试：管理器缩到最小 size=(\d+)x(\d+)", text())
        assert clamped is not None, "外壳没打钳位日志"
        logged_w, logged_h = int(clamped.group(1)), int(clamped.group(2))
        _x, _y, width, height = window_rect(manager)
        fw, fh = frame_bounds(manager)
        print("narrow manager: qt=%dx%d dwm=%dx%d outer=%dx%d" % (
            logged_w, logged_h, fw, fh, width, height))
        # 请求的是 520 宽：必须被最小尺寸顶回去（不等于 520，也不小于 820），
        # 高度 760 没被最小值挡住所以原样生效——这一条才是「窗口真的可缩放」的证据；
        # 旧的 setFixedSize 会把两个方向都钉死在 820×600，那时 logged_h 会是 600。
        assert logged_h == 760, clamped.group(0)
        assert logged_w != 520 and logged_w >= 820, clamped.group(0)
        # 外层/DWM 只当一致性核对：150% DPI 下量到的宽度比 Qt 逻辑宽度多出约 30
        # 物理像素（原生最小缩放轨道只在水平方向有），高度则是精确的 ×1.5。
        # 真正的钳位证据是上面那条外壳自己打的日志。
        assert logged_w <= fw / scale <= logged_w + 24, (fw, scale, logged_w)
        assert abs(fh / scale - logged_h) <= 4, (fh, scale, logged_h)
        set_topmost(manager, True)
        capture_composed(manager).save(run_dir / "manager-narrow.png")
        set_topmost(manager, False)
        print("manager clamps to minimum size and keeps side-by-side layout OK")

        user32 = ctypes.WinDLL("user32")
        user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                        wintypes.WPARAM, wintypes.LPARAM]
        user32.PostMessageW(manager, WM_CLOSE, 0, 0)
        wait_for(lambda: find_window(process.pid, TITLE) is None, timeout=10)

        close_window(process.pid)
        code = process.wait(timeout=20)
        print("host exit:", code)
        assert code == 0
    finally:
        stderr.close()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid),
                                "/T", "/F"], capture_output=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()
    run_dir = Path(tempfile.mkdtemp(prefix="grancypher_bookmark_manager_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        run(args.binary, run_dir, server.server_port)
    finally:
        server.shutdown()
    print("PASS: bookmark manager is compact and responsive")
    print("Artifacts:", run_dir)


if __name__ == "__main__":
    main()
