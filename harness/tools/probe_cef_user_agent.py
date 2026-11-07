"""Verify UserAgentMode actually reaches Chromium.

Same 2026-10-31 root cause as probe_cef_proxy.py: value switches were appended
as one "name=value" token, which CefCommandLine::AppendSwitch treats as a
boolean switch literally named "user-agent=...". Chromium never saw it, so
every mode except Default silently kept the native identity.

Each case starts an isolated profile on a data: URL and reads
navigator.userAgent over CDP.

Usage: python harness/tools/probe_cef_user_agent.py
"""

import json
import os
import re
import subprocess
import tempfile
import time
from pathlib import Path

from cdp import CDP, _http_get

ROOT = Path(__file__).resolve().parents[2]
HOME_URL = "data:text/html,<title>ua-probe</title><p>UA probe</p>"


def run_case(name, mode, predicate, timeout=40):
    binary = ROOT / "harness/out/grancypher_qt.exe"
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix=f"grancypher_ua_{name}_"))
    profile = run / "Grancypher/Profiles/UASmoke"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": HOME_URL,
        "ProxyMode": "System",
        "UserAgentMode": mode,
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run))
    log = run / "grancypher_host.log"

    def log_text():
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen(
            [str(binary), "--profile", "UASmoke"],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        try:
            deadline = time.monotonic() + timeout
            port = None
            while time.monotonic() < deadline:
                assert process.poll() is None, (
                    f"{name}: host exited 0x{process.returncode & 0xffffffff:08x}")
                match = re.search(r"调试端口: (\d+)", log_text())
                if match:
                    port = int(match.group(1))
                    break
                time.sleep(0.2)
            assert port, f"{name}: debugging port never appeared"

            targets = []
            while time.monotonic() < deadline:
                targets = [t for t in _http_get("/json/list", port)
                           if t["type"] == "page"]
                if targets:
                    break
                time.sleep(0.2)
            assert targets, f"{name}: no page target"

            with CDP(targets[0]["webSocketDebuggerUrl"]) as channel:
                result = channel.send(
                    "Runtime.evaluate", {"expression": "navigator.userAgent"})
            user_agent = result["result"]["value"]
            assert predicate(user_agent), (
                f"{name}: unexpected user agent: {user_agent}")
        finally:
            if process.poll() is None:
                subprocess.run(
                    ["taskkill", "/PID", str(process.pid), "/T", "/F"],
                    capture_output=True)
    return user_agent, run


def main():
    native, default_run = run_case(
        "default", "Default",
        lambda ua: "Android" not in ua and "iPhone" not in ua)
    print(f"PASS: Default kept the native user agent ({native[:60]}...)")

    android, android_run = run_case(
        "android", "AndroidChrome",
        lambda ua: "Android 10" in ua and "Mobile Safari" in ua)
    print(f"PASS: AndroidChrome reached the page ({android[:60]}...)")

    ios, ios_run = run_case(
        "ios", "IosSafari",
        lambda ua: "iPhone OS 17_5" in ua and "Version/17.5" in ua)
    print(f"PASS: IosSafari reached the page ({ios[:60]}...)")

    print("Artifacts:", default_run)
    print("Artifacts:", android_run)
    print("Artifacts:", ios_run)


if __name__ == "__main__":
    main()
