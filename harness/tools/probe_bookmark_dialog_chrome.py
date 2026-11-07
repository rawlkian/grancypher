# -*- coding: utf-8 -*-
"""Audit the bookmark manager and its custom-icon dialog title controls."""
import argparse
import base64
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import subprocess
import tempfile
import sys
sys.stdout.reconfigure(encoding='utf-8')

from probe_bookmark_bar import find_window, top_windows
from probe_dual_pane_fit import enable_dpi_awareness
from probe_side_panel_api import wait_for
from probe_sidebar_bookmarks import capture_composed

ROOT = Path(__file__).resolve().parents[2]


def find_window_by_substring(pid, substring):
    """Find window whose title contains the given substring."""
    for hwnd, text in top_windows(pid):
        print(f"DEBUG: Checking window: {repr(text)} for substring: {repr(substring)}", flush=True)
        if substring in text:
            return hwnd
    return None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    enable_dpi_awareness()
    work = Path(tempfile.mkdtemp(prefix="grancypher_bookmark_dialog_chrome_"))
    profile = work / "Grancypher/Profiles/BookmarkChrome"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl":"about:blank", "RuntimeLogEnabled":True,
        "WindowWidth":900, "WindowHeight":780,
        "AutoCropGameContentOnPageLoad":False, "ColorMode":"Light",
        "CheckForUpdatesOnStartup":False,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps([{
        "Id":"wiki", "Title":"Wiki", "Url":"https://example.com",
        "IsFolder":False, "ShowInSidebar":True, "IconText":"W",
    }]), encoding="utf-8")
    with (work / "output.log").open("w") as output:
        process = subprocess.Popen([str(args.binary.resolve()), "--profile", "BookmarkChrome"],
            cwd=work, env=dict(os.environ, LOCALAPPDATA=str(work), GRANCYPHER_DISABLE_GPU="1",
                GRANCYPHER_OPEN_BOOKMARK_MANAGER="1", GRANCYPHER_BM_TEXTICON="1"),
            stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            manager = wait_for(lambda: find_window_by_substring(process.pid, "书签管理器"), "manager")
            icon = wait_for(lambda: find_window_by_substring(process.pid, "自定义文字图标"), "custom icon dialog")
            get_style = ctypes.WinDLL("user32").GetWindowLongPtrW
            get_style.argtypes = [wintypes.HWND, ctypes.c_int]
            get_style.restype = ctypes.c_ssize_t
            for name, hwnd in (("manager", manager), ("custom-icon", icon)):
                assert not get_style(hwnd, -20) & 8, name + " is always on top"
                script = f"""
Add-Type -AssemblyName UIAutomationClient
$root = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]{hwnd})
$condition = [System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::Button)
$top = $root.Current.BoundingRectangle.Top
$buttons = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants,$condition)
$count = 0
foreach ($button in $buttons) {{
  $r = $button.Current.BoundingRectangle
  if (-not $button.Current.IsOffscreen -and $r.Top -lt $top+40 -and $r.Height -gt 0) {{ $count++ }}
}}
Write-Output $count
"""
                command = base64.b64encode(script.encode("utf-16le")).decode("ascii")
                result = subprocess.run(["powershell.exe", "-NoProfile", "-EncodedCommand", command], capture_output=True)
                assert result.returncode == 0, result.stderr
                count = int(result.stdout.decode().strip())
                assert count == 1, (name, "title buttons", count)
                capture_composed(hwnd).save(work / (name + ".png"))
            print("PASS: manager and custom icon dialog have only Close, with no default topmost state")
            print("Artifacts:", work)
        finally:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"], capture_output=True)


if __name__ == "__main__":
    main()
