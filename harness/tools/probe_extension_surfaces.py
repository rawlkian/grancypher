"""Check shared side-panel chrome and native browser content after tab switching."""
import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time
from probe_bookmark_bar import find_window, window_rect
from probe_sidebar_bookmarks import capture_composed
from probe_dual_pane_fit import enable_dpi_awareness, window_scale
from probe_popup_window import user32, wait_for

ROOT = Path(__file__).resolve().parents[2]


def find_panel(pid, title):
    """Find the embedded panel by its native parentage and fixed width.

    Qt does not publish windowTitle as HWND text for a child widget.
    """
    root = find_window(pid, "Grancypher")
    if not root:
        return None
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.IsWindowVisible.argtypes = [wintypes.HWND]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    expected_width = 320 * window_scale(root)
    rx, ry, rw, rh = window_rect(root)
    found = []
    @callback_type
    def visit(hwnd, _):
        text = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, text, 256)
        if user32.IsWindowVisible(hwnd) and text.value.startswith("Qt"):
            x, y, width, height = window_rect(hwnd)
            # A right-hand rail occupies the outer edge; the panel is inset
            # by the default rail width. With a left-hand rail it reaches right.
            right_inset = rx + rw - x - width
            if (abs(width - expected_width) <= 2 and height > rh / 2
                    and min(abs(right_inset), abs(right_inset - 34 * window_scale(root))) <= 2):
                found.append(hwnd)
        return True
    user32.EnumChildWindows.argtypes = [wintypes.HWND, callback_type, wintypes.LPARAM]
    user32.EnumChildWindows(root, visit, 0)
    return found[0] if found else None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--split", action="store_true")
    parser.add_argument("--left-rail", action="store_true")
    args = parser.parse_args()
    enable_dpi_awareness()
    work = Path(tempfile.mkdtemp(prefix="grancypher_extension_surfaces_"))
    folders = []
    for name in ("Alpha", "Beta"):
        ext = work / name
        ext.mkdir()
        (ext / "manifest.json").write_text(json.dumps({"manifest_version":3,
            "name":"Panel " + name,"version":"1.0", "permissions":["sidePanel"],
            "side_panel":{"default_path":"panel.html"}}),encoding="utf-8")
        (ext / "panel.html").write_text('<!doctype html><html><body style="margin:0;background:#1a1a2e;color:white;height:100vh">Panel ' + name + '</body></html>',encoding="utf-8")
        folders.append(str(ext))
    profile = work / "Grancypher/Profiles/Surfaces"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({"HomeUrl":"about:blank",
        "CheckForUpdatesOnStartup":False,"AutoCropGameContentOnPageLoad":False,
        "RuntimeLogEnabled":True,"WindowWidth":900,"WindowHeight":780,
        "ColorMode":"Light","SidebarOnLeft":args.left_rail,
        "StartInSplitView":args.split,"ExtensionFolders":folders}),encoding="utf-8")
    env = dict(os.environ,LOCALAPPDATA=str(work),GRANCYPHER_SIDE_PANEL_TABS_TEST="1",
               GRANCYPHER_DISABLE_GPU="1")
    with (work / "stderr.log").open("w") as output:
        process = subprocess.Popen([str(args.binary.resolve()),"--profile","Surfaces"],
            cwd=work,env=env,stdout=output,stderr=output,creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            log = work / "grancypher_host.log"
            wait_for(lambda: log.exists() and "主窗格主框架加载完成" in
                     log.read_text(encoding="utf-8", errors="replace"))
            root = wait_for(lambda: find_window(process.pid, "Grancypher"))
            original_frame = window_rect(root)
            deadline = time.monotonic() + 40
            while time.monotonic() < deadline:
                log = work / "grancypher_host.log"
                text = log.read_text(encoding="utf-8",errors="replace") if log.exists() else ""
                if "切换后侧栏 URL" in text:
                    assert "扩展侧边栏拖动自检 PASS" in text, text[-2500:]
                    hwnd = find_panel(process.pid,"Panel Beta")
                    assert hwnd, "Side panel title did not follow selected extension"
                    root = find_window(process.pid,"Grancypher")
                    assert root
                    rect = window_rect(hwnd)
                    rx, _, rw, _ = window_rect(root)
                    expected_inset = 0 if args.left_rail else 34 * window_scale(root)
                    assert abs(rx + rw - rect[0] - rect[2] - expected_inset) <= 2, (
                        "Rail must remain outside the panel", rect, window_rect(root))
                    print("Panel and owner:",rect,window_rect(root),flush=True)
                    capture_composed(root).save(work / "side-panel.png")
                    assert abs(rect[2] / window_scale(hwnd) - 320) <= 2, rect
                    visible = wintypes.RECT()
                    dwm = ctypes.WinDLL("dwmapi")
                    dwm.DwmGetWindowAttribute.argtypes = [wintypes.HWND,wintypes.DWORD,ctypes.c_void_p,wintypes.DWORD]
                    assert dwm.DwmGetWindowAttribute(root,9,ctypes.byref(visible),ctypes.sizeof(visible)) == 0
                    # Qt frameGeometry excludes Windows' invisible resize border.
                    assert visible.left <= rect[0] < rect[0] + rect[2] <= visible.right, rect
                    assert visible.top <= rect[1] < rect[1] + rect[3] <= visible.bottom, rect
                    assert not find_window(process.pid, "Panel Beta"), "Side panel is a floating window"
                    capture_composed(root).save(work / "side-panel.png")
                    # A user move while the sidebar is open must survive the close.
                    dx, dy = -42, 24
                    x, y, _, _ = window_rect(root)
                    assert user32.SetWindowPos(root, None, x + dx, y + dy, 0, 0, 0x15)
                    # Click the embedded close button, rather than closing the main HWND.
                    from probe_sidebar_bookmarks import post_click
                    scale = window_scale(hwnd)
                    post_click(hwnd, rect[2] - round(19 * scale), round(17 * scale))
                    time.sleep(0.6)
                    assert not find_panel(process.pid,"Panel Beta"), "Panel close failed"
                    expected_frame = (original_frame[0] + dx, original_frame[1] + dy,
                                      original_frame[2], original_frame[3])
                    closed_frame = window_rect(root)
                    assert max(abs(a - b) for a, b in zip(expected_frame, closed_frame)) <= 2, (
                        original_frame, expected_frame, closed_frame)
                    print("PASS: side-panel switching and divider resize; closing preserves the user move")
                    print("Artifacts:",work)
                    return
                time.sleep(0.4)
            raise AssertionError("Side panel probe timed out: " + str(work))
        finally:
            subprocess.run(["taskkill","/PID",str(process.pid),"/T","/F"],capture_output=True)


if __name__ == "__main__":
    main()
