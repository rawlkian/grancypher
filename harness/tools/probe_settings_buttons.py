"""Regression: settings window 取消 / 应用 / 确定 semantics.

Three launches on an isolated LOCALAPPDATA:

  1. Move the opacity slider. Nothing may change on the live window until
     应用/确定 is pressed (apply-only, decided 2026-10-31). Press 取消: the
     window is still at the value on disk (1.0) and settings.json untouched.
  2. Move the slider, press 应用. Only here the live window changes and
     settings.json is written while the dialog stays open; then move it again
     without applying and press 取消. Disk and main window keep the applied
     0.35 (cancel returns to the last apply, not to dialog-open state).
  3. Move the slider, press 确定. Dialog closes, then settings.json and the
     live window both show the new value.

Also checks the three buttons exist in the footer (same row, bottom edge).

Buttons/slider are located from GRANCYPHER_DUMP_SETTINGS geometry and driven
with PostMessage, so no physical mouse input is needed.

Usage: python harness/tools/probe_settings_buttons.py
"""
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, start_server,
    window_scale,
)

WM_MOUSEMOVE = 0x0200
WM_LBUTTONDOWN = 0x0201
WM_LBUTTONUP = 0x0202
MK_LBUTTON = 0x0001
GWL_EXSTYLE = -20
WS_EX_LAYERED = 0x00080000


def wait_until(predicate, what, timeout=60):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError(f"Timed out waiting for {what}")


def post_mouse(hwnd, message, x, y, buttons=0):
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    lparam = ((y & 0xFFFF) << 16) | (x & 0xFFFF)
    user32.PostMessageW(hwnd, message, buttons, lparam)


def click(hwnd, x, y):
    post_mouse(hwnd, WM_MOUSEMOVE, x, y)
    time.sleep(0.05)
    post_mouse(hwnd, WM_LBUTTONDOWN, x, y, MK_LBUTTON)
    time.sleep(0.05)
    post_mouse(hwnd, WM_LBUTTONUP, x, y)
    time.sleep(0.25)


def window_alpha(hwnd):
    user32 = ctypes.WinDLL("user32")
    user32.GetWindowLongPtrW.argtypes = [wintypes.HWND, ctypes.c_int]
    user32.GetWindowLongPtrW.restype = ctypes.c_ssize_t
    ex_style = user32.GetWindowLongPtrW(hwnd, GWL_EXSTYLE)
    if not ex_style & WS_EX_LAYERED:
        return 255
    alpha = ctypes.c_ubyte()
    flags = wintypes.DWORD()
    user32.GetLayeredWindowAttributes.argtypes = [
        wintypes.HWND, ctypes.POINTER(wintypes.DWORD),
        ctypes.POINTER(ctypes.c_ubyte), ctypes.POINTER(wintypes.DWORD)]
    if not user32.GetLayeredWindowAttributes(hwnd, None, ctypes.byref(alpha),
                                             ctypes.byref(flags)):
        return 255
    return alpha.value


def find_titled_window(pid, title):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND,
                                       wintypes.LPARAM)
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                                ctypes.POINTER(wintypes.DWORD)]
    user32.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR,
                                      ctypes.c_int]
    found = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value != pid:
            return True
        name = ctypes.create_unicode_buffer(256)
        user32.GetWindowTextW(hwnd, name, 256)
        if name.value == title:
            found.append(hwnd)
        return True

    user32.EnumWindows(visit, 0)
    return found[0] if found else None


def dump_rows(text):
    """[(class_name, x, y, w, h, label)] from the SETTINGS dump."""
    rows = []
    section = text.split("---- 设置窗口控件 ----")[-1]
    for line in section.splitlines():
        marker = line.find("SETTINGS ")
        if marker < 0:
            continue
        line = line[marker:]
        head, _, label = line.partition(" text=")
        parts = head.split()
        # SETTINGS Class [obj] x,y WxH
        position = parts[-2]
        size = parts[-1]
        x_text, _, y_text = position.partition(",")
        w_text, _, h_text = size.partition("x")
        rows.append((parts[1], int(x_text), int(y_text), int(w_text),
                     int(h_text), label))
    return rows


def row_for_label(rows, text):
    for row in rows:
        if row[5] == text:
            return row
    raise AssertionError(f"label not found: {text}")


def button_row(rows, text):
    for row in rows:
        if row[0] == "ElaPushButton" and row[5] == text:
            return row
    raise AssertionError(f"button not found: {text}")


def opacity_slider(rows):
    label = row_for_label(rows, "窗口不透明度")
    candidates = [row for row in rows
                  if row[0] == "ElaSlider" and abs(row[2] - label[2]) < 40]
    assert candidates, "opacity slider not found"
    return max(candidates, key=lambda row: row[3])


def click_at_row(hwnd, row, x_offset, scale):
    # Dump geometry is Qt logical pixels; WM_LBUTTON* carries client pixels.
    click(hwnd, round((row[1] + x_offset) * scale),
          round((row[2] + row[4] / 2) * scale))


def click_row(hwnd, row, scale):
    click_at_row(hwnd, row, row[3] / 2, scale)


def read_opacity(path):
    return json.loads(path.read_text(encoding="utf-8"))["WindowOpacity"]


def launch(binary, run, log, switches, offset):
    env = dict(os.environ, LOCALAPPDATA=str(run),
               GRANCYPHER_SETTINGS_PAGE="外观",
               GRANCYPHER_DUMP_SETTINGS="1")
    output = (run / "stderr.log").open("a", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", "SettingsButtons",
                                *switches],
                               cwd=run, env=env, stdout=output, stderr=output,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
        if not log.exists():
            return ""
        with log.open("rb") as stream:
            stream.seek(offset)
            return stream.read().decode("utf-8", "replace")

    wait_until(lambda: "---- 设置窗口控件结束 ----" in text(),
             what="settings dump")
    return process, output, text


def finish(process, output):
    close_window(process.pid)
    assert process.wait(timeout=20) == 0
    output.close()


def kill_orphans(run):
    """The Qt shell exits before CEF's helper processes in this session.

    Stop only helpers whose command line points at this probe's isolated
    profile directory; other host instances must not be touched.
    """
    marker = str(run).replace("'", "''")
    script = (
        "Get-CimInstance Win32_Process -Filter \"name='grancypher_qt.exe'\" | "
        "Where-Object { $_.CommandLine -like '*" + marker + "*' } | "
        "ForEach-Object { Stop-Process -Id $_.ProcessId -Force }")
    subprocess.run(["powershell", "-NoProfile", "-Command", script],
                   capture_output=True)


def main():
    enable_dpi_awareness()
    binary = ROOT / "harness/out/grancypher_qt.exe"
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_settings_buttons_"))
    profile = run / "Grancypher/Profiles/SettingsButtons"
    profile.mkdir(parents=True)
    settings_path = profile / "settings.json"
    settings_path.write_text(json.dumps({
        "HomeUrl": "https://game.granbluefantasy.jp/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "WindowOpacity": 1.0,
        "WindowWidth": 900,
        "WindowHeight": 760,
        "WindowX": 100,
        "WindowY": 80,
    }), encoding="utf-8")
    log = run / "grancypher_host.log"
    server, port = start_server(run)
    switches = [
        f"--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]

    def open_settings():
        offset = log.stat().st_size if log.exists() else 0
        process, output, text = launch(binary, run, log, switches, offset)
        wait_until(lambda: find_titled_window(process.pid, "设置"),
                 what="settings window")
        dialog = find_titled_window(process.pid, "设置")
        rows = dump_rows(text())
        return process, output, dialog, rows, window_scale(dialog)

    try:
        # 1. Cancel discards an unapplied opacity change.
        process, output, dialog, rows, scale = open_settings()
        shell = main_window(process.pid)
        cancel = button_row(rows, "取消")
        apply = button_row(rows, "应用")
        ok = button_row(rows, "确定")
        assert cancel[2] == apply[2] == ok[2], (cancel, apply, ok)
        assert cancel[1] < apply[1] < ok[1], (cancel, apply, ok)

        slider = opacity_slider(rows)
        assert window_alpha(shell) == 255
        click_at_row(dialog, slider, 3, scale)
        # apply-only：没按「应用」之前，正在跑的那扇窗一格都不该动，
        # settings.json 也不该被写。以前这里等的是实时预览，那是被否掉的语义。
        time.sleep(1.5)
        assert window_alpha(shell) == 255, \
            "滑条实时改了活动窗口的透明度（应为只在 应用/确定 生效）"
        assert read_opacity(settings_path) == 1.0, \
            "没按应用就把透明度写进了 settings.json"
        click_row(dialog, cancel, scale)
        wait_until(lambda: not find_titled_window(process.pid, "设置"),
                 what="cancel closed the dialog")
        assert window_alpha(shell) == 255, "取消之后窗口透明度不对"
        assert read_opacity(settings_path) == 1.0
        finish(process, output)
        print("PASS 1: 滑条不动活窗口，取消也没写 settings.json（apply-only）")

        # 2. Apply persists without closing; a later cancel keeps applied state.
        process, output, dialog, rows, scale = open_settings()
        shell = main_window(process.pid)
        cancel = button_row(rows, "取消")
        apply = button_row(rows, "应用")
        slider = opacity_slider(rows)
        click_at_row(dialog, slider, 3, scale)
        click_row(dialog, apply, scale)
        wait_until(lambda: window_alpha(shell) < 250,
                 what="应用 之后活动窗口才变透明")
        wait_until(lambda: read_opacity(settings_path) < 0.99,
                 what="apply wrote settings.json")
        assert find_titled_window(process.pid, "设置") is not None, \
            "应用 must not close the dialog"
        applied = read_opacity(settings_path)
        assert abs(applied - 0.35) < 0.01, applied

        # 再拖回 100%：不点应用就不许动，取消之后仍是上一次应用的值。
        click_at_row(dialog, slider, slider[3] - 3, scale)
        time.sleep(1.0)
        assert abs(window_alpha(shell) - round(applied * 255)) <= 1, \
            "第二次拖滑条没点应用就实时改了窗口"
        click_row(dialog, cancel, scale)
        wait_until(lambda: not find_titled_window(process.pid, "设置"),
                 what="cancel closed the dialog")
        expected_alpha = round(applied * 255)
        wait_until(lambda: abs(window_alpha(shell) - expected_alpha) <= 1,
                 what="applied opacity restored after cancel")
        assert read_opacity(settings_path) == applied
        finish(process, output)
        print("PASS 2: 应用 persists in place, 取消 keeps the applied value")

        # 3. OK applies and closes.
        process, output, dialog, rows, scale = open_settings()
        shell = main_window(process.pid)
        ok = button_row(rows, "确定")
        slider = opacity_slider(rows)
        click_at_row(dialog, slider, slider[3] - 3, scale)
        click_row(dialog, ok, scale)
        wait_until(lambda: not find_titled_window(process.pid, "设置"),
                 what="确定 closed the dialog")
        wait_until(lambda: read_opacity(settings_path) == 1.0,
                 what="确定 wrote settings.json")
        wait_until(lambda: window_alpha(shell) == 255,
                 what="确定 之后活动窗口才回到 100%")
        finish(process, output)
        print("PASS 3: 确定 applies and closes")
        print("Artifacts:", run)
    finally:
        server.shutdown()
        kill_orphans(run)


if __name__ == "__main__":
    main()
