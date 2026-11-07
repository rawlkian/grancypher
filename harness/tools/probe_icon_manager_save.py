"""Verify icon-manager draft, save, cancel, and close semantics in an isolated profile."""
import ctypes
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes

sys.path.insert(0, str(Path(__file__).resolve().parent))
from probe_sidebar_icons import find_window, post_mouse, WM_CLOSE
from probe_sidebar_bookmarks import post_click, capture_composed
from probe_dual_pane_fit import close_window, enable_dpi_awareness, wait_for, window_scale

ROOT = Path(__file__).resolve().parents[2]
BINARY = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "harness/out/grancypher_ui_fixes.exe"

def main():
    enable_dpi_awareness()
    run = Path(tempfile.mkdtemp(prefix="grancypher-icon-save-"))
    profile = run / "Grancypher/Profiles/IconSave"
    profile.mkdir(parents=True)
    saved = profile / "settings.json"
    saved.write_text(json.dumps({"HomeUrl": "about:blank", "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True, "HiddenTools": [], "WindowWidth": 900,
        "WindowHeight": 820, "ColorMode": "Light"}), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_OPEN_ICON_MANAGER="1")
    for mode in ("cancel", "close", "save"):
        baseline = json.loads(saved.read_text(encoding="utf-8"))
        with (run / (mode + ".log")).open("w", encoding="utf-8") as output:
            process = subprocess.Popen([str(BINARY), "--profile", "IconSave"], cwd=run,
                env=env, stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            manager = wait_for(lambda: find_window(process.pid, "图标管理"), timeout=40)
            assert manager, "manager did not open"
            time.sleep(1)
            scale = window_scale(manager)
            rect = wintypes.RECT()
            ctypes.windll.user32.GetClientRect(wintypes.HWND(manager), ctypes.byref(rect))
            capture_composed(manager).save(ROOT / "harness/out/verify_icon_save.png")
            # First navigation checkbox. Header, section title, then the first row.
            post_click(manager, round(43 * scale), round(168 * scale))
            time.sleep(.4)
            assert json.loads(saved.read_text(encoding="utf-8")) == baseline, "draft wrote to disk"
            if mode == "close":
                post_mouse(manager, WM_CLOSE, 0, 0, 0)
            else:
                x = rect.right - round((62 if mode == "save" else 154) * scale)
                y = rect.bottom - round(32 * scale)
                post_click(manager, x, y)
            wait_for(lambda: find_window(process.pid, "图标管理") is None, timeout=10)
            actual = json.loads(saved.read_text(encoding="utf-8"))
            if mode == "save":
                assert actual.get("HiddenTools") == ["navigation:quick-access"], actual.get("HiddenTools")
            else:
                assert actual == baseline, mode + " kept draft changes"
            print(mode + ": PASS")
        finally:
            close_window(process.pid)
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(timeout=10)
    print("PASS: no disk writes while editing; cancel/close discard; save persists")
    print("Artifacts:", run)

if __name__ == "__main__":
    main()
