"""K acceptance: update check against the real GitHub release feed.

In-process update tests use `GRANCYPHER_UPDATE_API` pointed at a local HTTP
server. This probe deliberately leaves that override unset: the host must reach
`https://api.github.com/repos/rawlkian/grancypher-release/releases/latest`
through Qt's network stack, send the GitHub headers, parse the real JSON and
log either "已是最新（当前 <version>）" or "发现新版本 <tag>".

The probe fetches the same endpoint once from Python so it can compare the tag
the host reports with the tag the API actually returned. A mismatch between
`kAppVersion` and the latest tag is fine — both outcomes are accepted; a
failure is not.

Requires outbound HTTPS to api.github.com. Uses isolated LOCALAPPDATA and maps
the game host to 127.0.0.1 so CEF never touches the real game.

Usage: python harness/tools/probe_update_check_live.py
"""
import ctypes
import json
import os
import re
import subprocess
import tempfile
import time
import urllib.request
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BINARY = ROOT / "harness/out/grancypher_qt.exe"
VERSION_HEADER = ROOT / "grancypher/core/update_check.h"
REPOSITORY = "rawlkian/grancypher-release"
GAME_HOST = "game.granbluefantasy.jp"


def close_window(pid):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND,
                                       wintypes.LPARAM)
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                                ctypes.POINTER(wintypes.DWORD)]
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    windows = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            windows.append(hwnd)
        return True

    user32.EnumWindows(visit, 0)
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)


def wait_for(predicate, timeout=90, what="condition"):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError(f"Timed out waiting for {what}")


def local_version():
    text = VERSION_HEADER.read_text(encoding="utf-8")
    match = re.search(r'kAppVersion\[\]\s*=\s*"([^"]+)"', text)
    assert match, "kAppVersion not found"
    return match.group(1)


def fetch_latest_release():
    request = urllib.request.Request(
        f"https://api.github.com/repos/{REPOSITORY}/releases/latest",
        headers={
            "User-Agent": "Grancypher-Updater/1.0",
            "Accept": "application/vnd.github+json",
            "X-GitHub-Api-Version": "2022-11-28",
        })
    with urllib.request.urlopen(request, timeout=30) as response:
        return json.loads(response.read().decode("utf-8"))


def main():
    assert BINARY.exists(), "Build the Qt host first"
    current = local_version()
    release = fetch_latest_release()
    tag = release.get("tag_name", "")
    assert tag, release
    print("local version:", current)
    print("latest release:", tag)

    run = Path(tempfile.mkdtemp(prefix="grancypher_update_live_"))
    profile_dir = run / "Grancypher/Profiles/UpdateLive"
    profile_dir.mkdir(parents=True)
    (profile_dir / "settings.json").write_text(json.dumps({
        "HomeUrl": f"https://{GAME_HOST}/",
        "CheckForUpdatesOnStartup": True,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
    }), encoding="utf-8")

    log = run / "grancypher_host.log"
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_DISABLE_GPU="1")
    env.pop("GRANCYPHER_UPDATE_API", None)
    env.pop("GRANCYPHER_UPDATE_TEST", None)
    switches = [
        f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    process = None
    try:
        with (run / "stderr.log").open("w", encoding="utf-8") as output:
            process = subprocess.Popen(
                [str(BINARY), "--profile", "UpdateLive", *switches],
                cwd=run, env=env, stdout=output, stderr=output,
                creationflags=subprocess.CREATE_NO_WINDOW)

            def text():
                if process.poll() is not None:
                    raise RuntimeError(
                        "Host exited early: "
                        f"0x{process.returncode & 0xffffffff:08x}")
                return log.read_text(encoding="utf-8", errors="replace") \
                    if log.exists() else ""

            endpoint = ("开始检查更新: https://api.github.com/repos/" +
                        REPOSITORY + "/releases/latest")
            wait_for(lambda: endpoint in text(), timeout=60,
                     what="real endpoint request log")

            patterns = [
                r"检查更新：已是最新（当前 ([^）]+)）",
                r"检查更新：发现新版本 ([^（]+)（tag ([^，）]+)",
                r"检查更新失败：(.+)",
            ]

            def outcome():
                body = text()
                for pattern in patterns:
                    match = re.search(pattern, body)
                    if match:
                        return pattern, match
                return None

            pattern, match = wait_for(outcome, timeout=60,
                                      what="update check outcome")

            body = text()
            assert pattern != patterns[2], \
                "real check failed: " + match.group(1) + "\n" + body[-1500:]

            if pattern == patterns[0]:
                assert match.group(1) == current, match.group(1)
                assert tag.lstrip("vV") == current, (
                    f"API says latest is {tag} but host reports up to date "
                    f"at {current}")
                result = "no-update"
            else:
                reported = match.group(1)
                reported_tag = match.group(2)
                assert reported_tag == tag, (reported_tag, tag)
                assert reported.lstrip("vV") == tag.lstrip("vV"), (reported, tag)
                result = "update"

            print("PASS: real GitHub update check (", result, ")")
            print("  endpoint logged:", endpoint in body)
            print("  result:", match.group(0))
        assert process is not None
        close_window(process.pid)
        assert process.wait(timeout=30) == 0, "non-zero exit"
    finally:
        if process is not None and process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid),
                                "/T", "/F"], capture_output=True)
        print("Log:", log)


if __name__ == "__main__":
    main()
