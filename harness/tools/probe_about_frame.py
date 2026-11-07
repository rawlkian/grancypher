"""Grab the About window plus its surroundings to inspect the outer frame."""
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

from PIL import ImageGrab

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for)


def find(pid, part):
    user32 = ctypes.WinDLL("user32")
    proc = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    found = []

    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid and user32.IsWindowVisible(hwnd):
            buffer = ctypes.create_unicode_buffer(512)
            user32.GetWindowTextW(hwnd, buffer, 512)
            found.append((hwnd, buffer.value))
        return True

    user32.EnumWindows(proc(visit), 0)
    for hwnd, title in found:
        if part in title:
            return hwnd
    return None


def rect(hwnd):
    user32 = ctypes.WinDLL("user32")
    box = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(box))
    return box.left, box.top, box.right, box.bottom


def set_topmost(hwnd, enabled):
    # 截图是抓屏幕：被浏览器/游戏盖住就拍到别的窗口了。HWND_TOPMOST 是
    # 伪句柄 -1，必须按指针宽度传，否则 64 位上会被零扩展成错误句柄。
    user32 = ctypes.WinDLL("user32")
    user32.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND,
                                    ctypes.c_int, ctypes.c_int,
                                    ctypes.c_int, ctypes.c_int,
                                    wintypes.UINT]
    user32.SetWindowPos.restype = wintypes.BOOL
    insert_after = ctypes.c_void_p(-1 if enabled else -2)
    flags = 0x0001 | 0x0002 | 0x0010  # NOSIZE | NOMOVE | NOACTIVATE
    ok = user32.SetWindowPos(hwnd, insert_after, 0, 0, 0, 0, flags)
    print("topmost" if enabled else "untopmost", bool(ok))


def main():
    enable_dpi_awareness()
    run = Path(tempfile.mkdtemp(prefix="grancypher_about_frame_"))
    profile = run / "Grancypher/Profiles/AboutFrame"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "AccentColor": "#E58E9C",
        "WindowWidth": 900, "WindowHeight": 700,
        "WindowX": 80, "WindowY": 60,
        "SidebarOnLeft": True,
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_ABOUT="1")
    log = run / "grancypher_host.log"
    out = ROOT / "harness/out/about_frame_region.png"
    output = (run / "stderr.log").open("w", encoding="utf-8")
    process = subprocess.Popen(
        [str(ROOT / "harness/out/grancypher_qt.exe"), "--profile",
         "AboutFrame"], cwd=run, env=env, stdout=output, stderr=output,
        creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_for(lambda: find(process.pid, "关于"), timeout=30)
        time.sleep(1.0)
        about = find(process.pid, "关于")
        set_topmost(about, True)
        time.sleep(0.8)
        box = rect(about)
        print("about rect:", box)
        grab = (box[0] - 40, box[1] - 40, box[2] + 40, box[3] + 40)
        ImageGrab.grab(bbox=grab, all_screens=True).save(out)
        print("saved:", out)
        set_topmost(about, False)
        close_window(process.pid)
        process.wait(timeout=20)
    finally:
        output.close()
        if process.poll() is None:
            close_window(process.pid)


if __name__ == "__main__":
    main()
