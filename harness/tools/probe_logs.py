"""Verify legacy log layout: per-profile Logs/app-YYYYMMDD.log and debug.log.

Isolated LOCALAPPDATA; never touches real profiles.
Usage: python harness/tools/probe_logs.py [--binary harness/out/grancypher_qt.exe]
"""
import argparse
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[2]


def wait_for(predicate, timeout=60, label=""):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError("Timed out waiting for " + label)


def close_window(pid):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                                ctypes.POINTER(wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    windows = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            name = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, name, 256)
            if name.value.startswith("Qt"):
                windows.append(hwnd)
        return True

    user32.EnumWindows(visit, 0)
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)
    return len(windows)


def runtime_log(profile):
    matches = sorted((profile / "Logs").glob("app-*.log"))
    return matches[-1] if matches else None


def read(path):
    if not path or not path.exists():
        return ""
    return path.read_text(encoding="utf-8", errors="replace")


def launch(binary, run, profile_name, extra_env=None):
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_DISABLE_GPU="1")
    if extra_env:
        env.update(extra_env)
    log = run / "grancypher_host.log"
    # 同一临时目录里 host 日志是追加的，必须只看本次启动新写入的部分。
    offset = len(read(log))
    output = (run / f"stderr-{profile_name}.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", profile_name],
                               cwd=run, env=env, stdout=output, stderr=output,
                               creationflags=subprocess.CREATE_NO_WINDOW)
    return process, log, offset


def stop(process, log, offset=0):
    # 等主框架加载完再关：启动阶段窗口还没完全 show 出来时投的 WM_CLOSE
    # 可能被丢掉，等页面稳定后再投最可靠。
    wait_for(lambda: "主窗格主框架加载完成" in read(log)[offset:], timeout=90,
             label="main frame before close")
    deadline = time.monotonic() + 40
    while time.monotonic() < deadline:
        if process.poll() is not None:
            break
        if close_window(process.pid) > 0:
            try:
                code = process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                continue
            assert code == 0, f"host exited with {code}"
            assert "已退出" in read(log), "missing graceful shutdown line"
            return code
        time.sleep(0.5)
    if process.poll() is None:
        raise TimeoutError("no Qt window appeared for WM_CLOSE")
    raise RuntimeError(f"host exited before closing, code {process.returncode}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", default="harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    binary = (ROOT / args.binary).resolve()
    assert binary.exists(), f"missing binary: {binary}"

    run = Path(tempfile.mkdtemp(prefix="grancypher_logs_"))
    profile = run / "Grancypher/Profiles/ParityLogs"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>log-probe</title><p>log probe</p>",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
    }), encoding="utf-8")
    (profile / "debug.enabled").write_text("enabled", encoding="utf-8")

    # ---- 第一次启动：运行日志 + Debug 日志都要出现 ----
    process, host_log, offset = launch(binary, run, "ParityLogs")
    try:
        wait_for(lambda: runtime_log(profile) is not None, label="app log")
        app_log = runtime_log(profile)
        # 运行日志开关要等 settings.json 读出来才知道，所以按旧版语义，
        # app 日志从「已读取配置」之后的消息开始记录。
        wait_for(lambda: "窗口几何" in read(app_log), label="app log content")
        wait_for(lambda: "CefInitialize 成功" in read(profile / "Logs/debug.log"),
                 label="debug log content")
        debug = read(profile / "Logs/debug.log")
        assert "Debug logging enabled." not in debug, "marker existed before toggle"
        assert "[PID " in debug, debug
        assert re.search(r"^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}[+-]\d{2}:\d{2}",
                         debug, re.M), "debug log lacks ISO timestamp"
        first_pid = int(re.search(r"\[PID (\d+)\]", debug).group(1))
        stop(process, host_log, offset)
    finally:
        if process.poll() is None:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True)

    # ---- 第二次启动：标记仍在，debug.log 追加另一进程的记录 ----
    process, host_log, offset = launch(binary, run, "ParityLogs")
    try:
        wait_for(lambda: len(set(re.findall(r"\[PID (\d+)\]",
                                            read(profile / "Logs/debug.log")))) >= 2,
                 label="second process debug line")
        pids = set(re.findall(r"\[PID (\d+)\]",
                              read(profile / "Logs/debug.log")))
        assert str(first_pid) in pids, pids
        stop(process, host_log, offset)
    finally:
        if process.poll() is None:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True)

    # ---- 菜单动作：开启 Debug 模式走真实 QAction，不预置标记 ----
    toggle = run / "Grancypher/Profiles/ParityToggle"
    toggle.mkdir(parents=True)
    (toggle / "settings.json").write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>log-toggle</title>",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": False,
    }), encoding="utf-8")
    process, host_log, offset = launch(binary, run, "ParityToggle",
                                       {"GRANCYPHER_DEBUG_TOGGLE": "on"})
    try:
        wait_for(lambda: (toggle / "debug.enabled").exists(), timeout=60,
                 label="debug marker from menu action")
        wait_for(lambda: "Debug logging enabled." in read(toggle / "Logs/debug.log"),
                 label="debug enable line")
        assert "调试：触发 Debug 模式开关（开启）" in read(host_log)[offset:]
        assert runtime_log(toggle) is None, "runtime log written while disabled"
        stop(process, host_log, offset)
    finally:
        if process.poll() is None:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True)

    # ---- 关闭开关：新配置既无运行日志也无 Debug 日志 ----
    off = run / "Grancypher/Profiles/ParityLogsOff"
    off.mkdir(parents=True)
    (off / "settings.json").write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>log-off</title>",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": False,
    }), encoding="utf-8")
    process, host_log, offset = launch(binary, run, "ParityLogsOff")
    try:
        wait_for(lambda: "CefInitialize 成功" in read(host_log)[offset:],
                 label="second profile")
        stop(process, host_log, offset)
    finally:
        if process.poll() is None:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True)
    assert runtime_log(off) is None, "runtime log written while disabled"
    assert not (off / "Logs/debug.log").exists(), "debug log written without marker"

    print("PASS: per-profile runtime/debug logs, timestamp, cross-restart marker")
    print("Profile:", profile)
    print("App log:", runtime_log(profile))
    print("Debug log:", profile / "Logs/debug.log")


if __name__ == "__main__":
    main()
