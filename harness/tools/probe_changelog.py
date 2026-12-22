"""Update changelog: version-gated startup popup, opt-out persistence, About entry."""
import json
import os
import re
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from probe_profiles_ui import DRIVER
from probe_dual_pane_fit import close_window, enable_dpi_awareness, wait_for
from probe_popup_window import top_level_windows


ROOT = Path(__file__).resolve().parents[2]
VERSION = re.search(r'kAppVersion\[\]\s*=\s*"([0-9.]+)"',
                    (ROOT / 'grancypher/core/update_check.h').read_text(encoding='utf-8'))[1]
TITLE = "更新日志"
ABOUT_TITLE = "关于"


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else (
        ROOT / "harness/out/grancypher_qt.exe")
    # The startup popup is suppressed for profiles under the system temp
    # directory (probe runs); use a repo-local temp root so the real gate applies.
    (ROOT / "tmp").mkdir(exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix="grancypher_changelog_",
                                dir=ROOT / "tmp"))
    driver = run / "driver.ps1"
    driver.write_text(DRIVER + r'''
if($Mode -eq 'text') {
 foreach($element in $found.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)) {
  $pattern=$null
  if($element.TryGetCurrentPattern([System.Windows.Automation.TextPattern]::Pattern,[ref]$pattern)) {
   Write-Output $pattern.DocumentRange.GetText(-1)
  }
 }
}
''', encoding="utf-8-sig")
    profile = run / "Grancypher/Profiles/Changelog"
    profile.mkdir(parents=True)
    settings_file = profile / "settings.json"
    # Simulate a 1.0.5 user upgrading: no ChangelogSeenVersion field.
    settings_file.write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>changelog</title>changelog",
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        "WindowWidth": 850, "WindowHeight": 900,
        "WindowX": 120, "WindowY": 80,
    }), encoding="utf-8")
    base_env = {k: v for k, v in os.environ.items()
                if not k.startswith("GRANCYPHER_")}
    base_env["LOCALAPPDATA"] = str(run)
    log = run / "grancypher_host.log"
    process = None

    def launch(extra=None):
        nonlocal process
        if log.exists():
            log.unlink()
        env = dict(base_env)
        env.update(extra or {})
        output = (run / "stderr.log").open("a", encoding="utf-8")
        process = subprocess.Popen(
            [str(binary), "--profile", "Changelog"], cwd=run, env=env,
            stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)

    def log_text():
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    def windows():
        return top_level_windows(process.pid) if process is not None else []

    def open_title(part):
        return next((w for w in windows() if part in w["title"]), None)

    def ui(mode="list", name=""):
        result = subprocess.run(
            ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass",
             "-File", str(driver), "-AppPid", str(process.pid),
             "-Mode", mode, "-Name", name],
            capture_output=True, encoding="utf-8", errors="replace",
            timeout=20)
        assert result.returncode == 0, result.stdout + result.stderr
        return result.stdout

    def shutdown():
        nonlocal process
        close_window(process.pid)
        assert process.wait(timeout=25) == 0
        process = None

    try:
        # ---- 1. upgrade user: popup appears; plain OK does not opt out ----
        launch()
        wait_for(lambda: open_title(TITLE), timeout=40)
        wait_for(lambda: "更新日志：已打开 " + VERSION in log_text(), timeout=10)
        listing = ui()
        assert "|下次更新前不再弹出" in listing, listing
        assert "|确定" in listing, listing
        body = ui("text", TITLE)
        assert VERSION in body and "扩展管理" in body and "开发者模式" in body, body
        assert "侧栏宽度" in body and "窗口边缘" in body, body
        version_headings = re.findall(r"(?m)^(\d+\.\d+\.\d+)(?: [^\d\s]+)?[^\S\n]*$", body)
        assert version_headings == [VERSION], body
        assert ui("state", "下次更新前不再弹出").strip() == "True|Off"
        ui("invoke", "确定")
        wait_for(lambda: not open_title(TITLE), timeout=10)
        assert json.loads(settings_file.read_text(
            encoding="utf-8")).get("ChangelogSeenVersion", "") != VERSION
        print("PASS: upgrade popup shown")
        shutdown()

        # ---- 2. unchecked: popup appears again on the next launch ----
        launch()
        wait_for(lambda: open_title(TITLE), timeout=40)
        assert ui("state", "下次更新前不再弹出").strip() == "True|Off"
        ui("toggle", "下次更新前不再弹出")
        ui("invoke", "确定")
        wait_for(lambda: not open_title(TITLE), timeout=10)
        wait_for(lambda: json.loads(settings_file.read_text(
            encoding="utf-8")).get("ChangelogSeenVersion") == VERSION,
            timeout=10)
        print("PASS: unchecked keeps prompting, opt-out saved")
        shutdown()

        # ---- 3. next launch: opt-out suppresses the popup ----
        launch()
        wait_for(lambda: "主框架加载完成" in log_text(), timeout=40)
        time.sleep(4)
        assert not open_title(TITLE), "changelog reappeared after opt-out"
        assert "更新日志：已打开" not in log_text()
        print("PASS: opt-out survives restart")
        shutdown()

        # ---- 4. About window link opens the log without the checkbox ----
        launch({"GRANCYPHER_ABOUT": "1"})
        wait_for(lambda: open_title(ABOUT_TITLE), timeout=40)
        wait_for(lambda: "ControlType.Button|更新日志" in ui(), timeout=15)
        ui("invoke", "更新日志")
        wait_for(lambda: open_title(TITLE), timeout=15)
        wait_for(lambda: "更新日志：已打开 " + VERSION in log_text(), timeout=10)
        listing = ui()
        assert "|下次更新前不再弹出" not in listing, listing
        ui("invoke", "确定")
        wait_for(lambda: not open_title(TITLE), timeout=10)
        assert json.loads(settings_file.read_text(
            encoding="utf-8")).get("ChangelogSeenVersion") == VERSION
        print("PASS: About entry reopens changelog")
        shutdown()
        print("Artifacts:", run)
    finally:
        if process is not None and process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid),
                                "/T", "/F"], capture_output=True)
        print("Log:", log)


if __name__ == "__main__":
    main()
