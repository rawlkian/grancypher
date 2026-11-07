"""Check both split-pane address bars toggle together and navigate independently."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import urllib.request

from probe_bookmark_bar import top_windows, window_rect
from probe_dual_pane_fit import enable_dpi_awareness
from probe_side_panel_api import wait_for

ROOT = Path(__file__).resolve().parents[2]


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path, default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--navigation", action="store_true")
    args = parser.parse_args()
    enable_dpi_awareness()
    work = Path(tempfile.mkdtemp(prefix="grancypher_split_address_"))
    profile = work / "Grancypher/Profiles/SplitAddress"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl":"about:blank", "StartInSplitView":True,
        "CheckForUpdatesOnStartup":False, "RuntimeLogEnabled":True,
        "WindowWidth":1200, "WindowHeight":780,
    }), encoding="utf-8")
    (profile / "shell_ui.json").write_text('{"address_bar_visible":false}', encoding="utf-8")
    with (work / "stderr.log").open("w") as output:
        process = subprocess.Popen([str(args.binary.resolve()), "--profile", "SplitAddress"],
            cwd=work, env=dict(os.environ, LOCALAPPDATA=str(work),
                GRANCYPHER_DISABLE_GPU="1", GRANCYPHER_TOGGLE_ADDRESS_BAR="once" if args.navigation else "twice"),
            stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            def bars():
                return sorted([h for h, title in top_windows(process.pid) if title == "地址栏"],
                              key=lambda h: window_rect(h)[0])
            handles = wait_for(lambda: bars() if len(bars()) == 2 else None, "both address bars", 8)
            rects = [window_rect(h) for h in handles]
            assert rects[0][0] + rects[0][2] < rects[1][0], rects
            print("Both bars:", rects, flush=True)
            if not args.navigation:
                wait_for(lambda: not bars(), "both bars hidden", 5)
                print("PASS: both bars toggle together")
                return
            for hwnd, rect, label in zip(handles, rects, ("Address-Left", "Address-Right")):
                script = f"""
Add-Type -AssemblyName UIAutomationClient
$root = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]{hwnd})
$editCondition = [System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::ControlTypeProperty, [System.Windows.Automation.ControlType]::Edit)
$edit = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $editCondition)
$value = $edit.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern)
$value.SetValue('data:text/html,<title>{label}</title>')
$buttonCondition = [System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::NameProperty, '跳转')
$button = $root.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $buttonCondition)
$invoke = $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)
$invoke.Invoke()
"""
                import base64
                command = base64.b64encode(script.encode("utf-16le")).decode("ascii")
                completed = subprocess.run(["powershell.exe", "-NoProfile", "-EncodedCommand", command], capture_output=True)
                assert completed.returncode == 0, completed.stderr
            log = (work / "grancypher_host.log").read_text(encoding="utf-8", errors="replace")
            port = int(re.findall(r"调试端口: (\d+)", log)[-1])
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            def page_titles():
                with opener.open(f"http://127.0.0.1:{port}/json/list", timeout=3) as response:
                    return {t.get("title") for t in json.load(response) if t["type"] == "page"}
            wait_for(lambda: {"Address-Left", "Address-Right"}.issubset(page_titles()), "independent address navigation", 8)
            print("PASS: the two address bars navigate separate panes")
        finally:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"], capture_output=True)
    print("Artifacts:", work)


if __name__ == "__main__":
    main()
