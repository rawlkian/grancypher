"""Opt-in Qt + CHROME CEF backdrop experiment, isolated from user profiles.

Validates real HWND style/material readback, visible CEF pixels, navigation,
resize, minimize/restore and clean shutdown. Screen captures are restricted to
the owned test window, with occlusion checks; they are needed because PrintWindow
does not include the DWM backdrop. Does not claim old strength/focus parity.
"""
import ctypes as c
from ctypes import wintypes as w
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import threading
import time

from PIL import Image, ImageGrab, ImageChops, ImageStat
from cdp import CDP, _http_get
from probe_dual_pane_fit import main_window, game_pane_widths, enable_dpi_awareness, close_window

ROOT = Path(__file__).resolve().parents[2]
TEST_X, TEST_Y = 800, 200
u = c.WinDLL("user32", use_last_error=True)
dwm = c.WinDLL("dwmapi")
u.GetWindowLongPtrW.argtypes = [w.HWND, c.c_int]
u.GetWindowLongPtrW.restype = c.c_ssize_t
u.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
u.SendMessageW.restype = c.c_ssize_t
u.ShowWindow.argtypes = [w.HWND, c.c_int]
u.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
u.GetClientRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
u.ClientToScreen.argtypes = [w.HWND, c.POINTER(w.POINT)]
u.SetWindowPos.argtypes = [w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT]
u.GetAncestor.argtypes = [w.HWND, w.UINT]
u.GetAncestor.restype = w.HWND
u.WindowFromPoint.argtypes = [w.POINT]
u.WindowFromPoint.restype = w.HWND
u.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
u.SetForegroundWindow.argtypes = [w.HWND]
u.GetForegroundWindow.restype = w.HWND
u.GetWindowThreadProcessId.restype = w.DWORD
dwm.DwmGetWindowAttribute.argtypes = [w.HWND, w.DWORD, c.c_void_p, w.DWORD]
dwm.DwmGetWindowAttribute.restype = c.c_long
dwm.DwmSetWindowAttribute.argtypes = [w.HWND, w.DWORD, c.c_void_p, w.DWORD]
dwm.DwmSetWindowAttribute.restype = c.c_long


class BackgroundFixture:
    """Own native solid backdrop, so Acrylic never samples unrelated desktop content."""
    def __init__(self):
        gdi = c.WinDLL("gdi32")
        gdi.CreateSolidBrush.argtypes = [w.DWORD]; gdi.CreateSolidBrush.restype = w.HBRUSH
        gdi.DeleteObject.argtypes = [w.HGDIOBJ]
        u.GetDC.argtypes = [w.HWND]; u.GetDC.restype = w.HDC
        u.ReleaseDC.argtypes = [w.HWND, w.HDC]
        u.FillRect.argtypes = [w.HDC, c.POINTER(w.RECT), w.HBRUSH]
        u.GetClientRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
        u.ValidateRect.argtypes = [w.HWND, c.c_void_p]
        u.DefWindowProcW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
        u.DefWindowProcW.restype = c.c_ssize_t
        callback = c.WINFUNCTYPE(c.c_ssize_t, w.HWND, w.UINT, w.WPARAM, w.LPARAM)
        self.color = 0x4040E0
        @callback
        def proc(hwnd, msg, wp, lp):
            if msg == 0xF:
                rect = w.RECT(); u.GetClientRect(hwnd, c.byref(rect))
                dc = u.GetDC(hwnd); brush = gdi.CreateSolidBrush(self.color)
                u.FillRect(dc, c.byref(rect), brush)
                gdi.DeleteObject(brush); u.ReleaseDC(hwnd, dc)
                u.ValidateRect(hwnd, None)
                return 0
            if msg == 0x14: return 1
            return u.DefWindowProcW(hwnd, msg, wp, lp)
        self.proc = proc
        class WC(c.Structure):
            _fields_ = [("style", w.UINT), ("proc", callback), ("cls", c.c_int), ("win", c.c_int),
                        ("instance", w.HINSTANCE), ("icon", w.HICON), ("cursor", w.HANDLE),
                        ("brush", w.HBRUSH), ("menu", w.LPCWSTR), ("name", w.LPCWSTR)]
        self.name = f"GrancypherBackdropFixture{os.getpid()}"
        wc = WC(); wc.proc = proc; wc.name = self.name
        u.RegisterClassW.argtypes = [c.POINTER(WC)]
        assert u.RegisterClassW(c.byref(wc))
        u.CreateWindowExW.argtypes = [w.DWORD, w.LPCWSTR, w.LPCWSTR, w.DWORD,
            c.c_int, c.c_int, c.c_int, c.c_int, w.HWND, w.HMENU, w.HINSTANCE, c.c_void_p]
        u.CreateWindowExW.restype = w.HWND
        self.hwnd = u.CreateWindowExW(0x08000080, self.name, "Controlled material background",
            0x80000000, TEST_X, TEST_Y, 790, 725, None, None, None, None)
        assert self.hwnd
    def show(self, color):
        self.color = color
        u.SetWindowPos(self.hwnd, w.HWND(-1), TEST_X, TEST_Y-45, 790, 725, 0x50)
        u.InvalidateRect.argtypes = [w.HWND, c.c_void_p, w.BOOL]
        u.UpdateWindow.argtypes = [w.HWND]
        u.InvalidateRect(self.hwnd, None, False); u.UpdateWindow(self.hwnd)
    def close(self):
        u.DestroyWindow.argtypes = [w.HWND]
        u.DestroyWindow(self.hwnd)
        u.UnregisterClassW.argtypes = [w.LPCWSTR, w.HINSTANCE]
        u.UnregisterClassW(self.name, None)


def wait_for(fn, timeout=40):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = fn()
        if result:
            return result
        time.sleep(.15)
    raise TimeoutError("backdrop probe timed out")


def material(hwnd):
    value = c.c_int()
    assert dwm.DwmGetWindowAttribute(hwnd, 38, c.byref(value), 4) == 0
    assert not (u.GetWindowLongPtrW(hwnd, -20) & 0x80000), "unexpected layered HWND"
    return value.value


def check_custom_frame(hwnd):
    outer, client, origin = w.RECT(), w.RECT(), w.POINT()
    u.GetWindowRect(hwnd, c.byref(outer)); u.GetClientRect(hwnd, c.byref(client))
    u.ClientToScreen(hwnd, c.byref(origin))
    assert (origin.x, origin.y) == (outer.left, outer.top), "native frame strips remain"
    assert (client.right, client.bottom) == (outer.right-outer.left, outer.bottom-outer.top)
    style = u.GetWindowLongPtrW(hwnd, -16)
    assert not (style & 0x00C00000), "native caption layer still covers material"
    assert style & 0x00040000, "native resize style lost"
    native_paint = c.c_int()
    assert dwm.DwmGetWindowAttribute(hwnd, 1, c.byref(native_paint), 4) == 0
    assert native_paint.value == 0, "native accent caption paint still enabled"
    # Border/corner setters don't have a supported Get contract on all builds;
    # check their HRESULTs in the host log instead of assuming a readback API.
    # Test actual native hit results; no mouse/keyboard events are injected.
    # Keep positions outside the title-bar buttons and the native CEF child.
    checks = [(outer.left+1, outer.top+client.bottom//2, 10),
              (outer.right-2, outer.top+client.bottom//2, 11),
              (outer.left+client.right//2, outer.bottom-2, 15),
              (outer.left+60, outer.top+1, 12)]
    for x, y, expected in checks:
        actual = u.SendMessageW(hwnd, 0x84, 0, (x & 0xffff) | ((y & 0xffff) << 16))
        assert actual == expected, ("resize hit test", x, y, actual, expected)
    return {"client_fills_frame": True, "native_border": "suppressed",
            "corners": "system rounded", "resize_edges": "left/right/top/bottom passed"}


def capture_owned(hwnd, path):
    # A short topmost interval is scoped to this freshly spawned test instance.
    u.ShowWindow(hwnd, 9)
    try:
        assert u.SetWindowPos(hwnd, w.HWND(-1), 0, 0, 0, 0, 0x13)
        time.sleep(.35)
        rect = w.RECT()
        assert u.GetWindowRect(hwnd, c.byref(rect))
        bbox = (rect.left + 10, rect.top + 10, rect.right - 10, rect.bottom - 10)
        # Refuse to capture if another window covers any sampled part of it.
        owner_pid = w.DWORD()
        u.GetWindowThreadProcessId(hwnd, c.byref(owner_pid))
        for iy in range(9):
            for ix in range(9):
                point = w.POINT(bbox[0] + (bbox[2]-bbox[0]-1)*ix//8,
                                bbox[1] + (bbox[3]-bbox[1]-1)*iy//8)
                hit = u.WindowFromPoint(point)
                hit_pid = w.DWORD()
                u.GetWindowThreadProcessId(hit, c.byref(hit_pid))
                assert hit_pid.value == owner_pid.value, ("test window occluded", point.x, point.y, hit_pid.value, owner_pid.value)
        image = ImageGrab.grab(bbox=bbox, all_screens=True)
        image.save(path)
        # Fixture is #28536b. A CDP screenshot alone would miss the blank-child bug.
        matching = sum(1 for r, g, b in image.convert("RGB").get_flattened_data()
                       if abs(r-40)<4 and abs(g-83)<4 and abs(b-107)<4)
        assert matching > image.width*image.height*.25, ("CEF pixels missing", matching)
        return image
    finally:
        u.SetWindowPos(hwnd, w.HWND(-2), 0, 0, 0, 0, 0x13)


def capture_soft_chrome(hwnd, path, background):
    # Windows Graphics Capture targets only this HWND, including its alpha
    # cutouts. It works while another application covers the test window.
    from windows_capture import WindowsCapture
    ready = threading.Event()
    frames = []
    capture = WindowsCapture(window_hwnd=hwnd, cursor_capture=False,
                             draw_border=False, secondary_window=False)
    @capture.event
    def on_frame_arrived(frame, control):
        frames.append(frame.frame_buffer.copy())
        ready.set()
        control.stop()
    @capture.event
    def on_closed():
        ready.set()
    control = capture.start_free_threaded()
    try:
        assert ready.wait(10) and frames, "no window capture frame"
        bgra = frames[-1]
        image = Image.fromarray(bgra[:, :, [2, 1, 0, 3]])
        image.save(path)
        corners = [image.getpixel(pos)[3] for pos in ((0, 0), (image.width-1, 0),
                   (0, image.height-1), (image.width-1, image.height-1))]
        # DWM includes a shadow in the cutouts (~9..31 light, ~19..64 dark).
        assert all(alpha < 128 for alpha in corners), ("rounded cutouts missing", corners)
        assert image.getpixel((20, 20))[3] > 200, "window interior unexpectedly transparent"
        mean = ImageStat.Stat(image.convert("RGB").crop((250, 12, 400, 25))).mean[:3]
        edge = ImageStat.Stat(image.convert("RGB").crop((2, 120, 5, image.height-40))).mean[:3]
        return {"corner_alpha": corners, "caption_rgb": mean,
                "edge_rgb": edge, "four_corners": "captured alpha cutouts"}
    finally:
        control.stop()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--baseline", action="store_true", help="verify ordinary solid startup without probe enabled")
    parser.add_argument("--activate", action="store_true", help="request foreground for material appearance testing on an idle desktop")
    parser.add_argument("--binary", type=Path, default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--no-screen", action="store_true", help="runtime deployment check without desktop capture; does not verify visible pixels")
    parser.add_argument("--check-frame", action="store_true", help="check custom frame bounds, DWM border and resize hit tests")
    parser.add_argument("--soft-chrome", action="store_true", help="visually check rounded corners and neutral caption after injected accent")
    parser.add_argument("--dark", action="store_true", help="start fixture in dark theme")
    parser.add_argument("--settings-mode", choices=["Mica", "MicaAlt", "Acrylic"], help="load material from settings, without launcher overrides/test messages")
    parser.add_argument("--settings-ui", action="store_true", help="change materials using the actual appearance settings dialog")
    parser.add_argument("--nc-policy", type=int, choices=[0,1,2], help="isolated DWM non-client policy experiment")
    args = parser.parse_args()
    enable_dpi_awareness()
    binary = args.binary.resolve()
    assert binary.is_file(), binary
    run = Path(tempfile.mkdtemp(prefix="grancypher_backdrop_"))
    profile = run / "Grancypher/Profiles/BackdropProbe"
    profile.mkdir(parents=True)
    class Fixture(BaseHTTPRequestHandler):
        def do_GET(self):
            body = b"<!doctype html><meta charset='utf-8'><title>Material coexistence</title><body style='margin:24px;background:#28536b;color:white;font:18px sans-serif'><h1>CEF material coexistence</h1><input id='entry' placeholder='Input probe'><p>Native CEF remains opaque.</p>"
            self.send_response(200)
            self.send_header("Content-Type", "text/html;charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        def log_message(self, *_): pass
    server = ThreadingHTTPServer(("127.0.0.1", 0), Fixture)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{server.server_port}/",
        "ProxyMode": "System", "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False, "RuntimeLogEnabled": True,
        "WindowOpacity": 1.0,
        "ColorMode": "Dark" if args.dark else "Light",
        "SurfaceMode": args.settings_mode or "Solid",
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_BACKDROP_PROBE="Mica")
    if args.baseline or args.settings_mode:
        env.pop("GRANCYPHER_BACKDROP_PROBE", None)
    if args.settings_ui:
        assert args.settings_mode, "--settings-ui requires --settings-mode"
        env["GRANCYPHER_SETTINGS_PAGE"] = "外观"
    previous_foreground = u.GetForegroundWindow()
    background = BackgroundFixture()
    def capture(hwnd, path):
        return None if args.no_screen else capture_owned(hwnd, path)
    log = run / "grancypher_host.log"
    def text():
        assert process.poll() is None, "host exited early"
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(binary), "--profile", "BackdropProbe"],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            port = int(wait_for(lambda: re.search(r"调试端口: (\d+)", text())).group(1))
            if not args.baseline:
                assert "active=1 layered=0 framed=1 alpha=1 opa=1.00 hr=0x00000000" in text(), text()
            targets = wait_for(lambda: [t for t in _http_get("/json/list", port) if t["type"] == "page"])
            def shell():
                candidate = main_window(process.pid)
                return candidate if candidate and game_pane_widths(candidate) else None
            hwnd = wait_for(shell)
            if args.check_frame:
                assert "custom-frame border=0x00000000 corners=0x00000000" in text(), text()
            u.SetWindowPos(hwnd, None, TEST_X, TEST_Y, 790, 680, 0x14)
            if args.activate:
                u.SetForegroundWindow(hwnd)
            with CDP(targets[0]["webSocketDebuggerUrl"]) as channel:
                wait_for(lambda: channel.send("Runtime.evaluate", {"expression":"document.readyState"})["result"].get("value") == "complete")
                # Set again after parsing so data URL quoting cannot affect the fixture.
                channel.send("Runtime.evaluate", {"expression":"document.body.style.background='#28536b'"})
                channel.send("Runtime.evaluate", {"expression":"document.querySelector('#entry').focus()"})
                channel.send("Input.insertText", {"text":"CEF input works"})
                assert channel.send("Runtime.evaluate", {"expression":"document.querySelector('#entry').value"})["result"].get("value") == "CEF input works"
                if args.settings_ui:
                    from probe_dual_pane_fit import find_top_windows
                    u.GetWindowTextW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
                    u.IsWindowVisible.argtypes = [w.HWND]
                    def settings_window():
                        for candidate in find_top_windows(process.pid):
                            title = c.create_unicode_buffer(256)
                            u.GetWindowTextW(candidate, title, 256)
                            if title.value == "设置" and u.IsWindowVisible(candidate): return candidate
                    dialog = wait_for(settings_window)
                    shell_exe = shutil.which("pwsh") or shutil.which("powershell")
                    assert shell_exe, "PowerShell not found"
                    result = subprocess.run([shell_exe, "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
                        str(ROOT / "harness/tools/probe_material_settings.ps1"), "-SettingsHwnd", str(dialog),
                        "-MainHwnd", str(hwnd), "-AppPid", str(process.pid),
                        "-SettingsPath", str(profile / "settings.json")], capture_output=True, timeout=45)
                    assert result.returncode == 0, result.stdout.decode(errors="replace") + result.stderr.decode(errors="replace")
                    print(result.stdout.decode(errors="replace"))
                    assert channel.send("Runtime.evaluate", {"expression":"document.querySelector('#entry').value"})["result"].get("value") == "CEF input works", "settings apply replaced page"
                captures = {}
                if args.nc_policy is not None:
                    policy = c.c_int(args.nc_policy)
                    assert dwm.DwmSetWindowAttribute(hwnd, 2, c.byref(policy), 4) == 0
                frame_result = {}
                soft_result = {}
                modes = ([(args.settings_mode, {"Mica":2,"MicaAlt":4,"Acrylic":3}[args.settings_mode])] if args.settings_mode else
                         [("Solid", 1)] if args.baseline else [("Solid", 1), ("Mica", 2), ("MicaAlt", 4), ("Acrylic", 3), ("SolidAgain", 1)])
                for name, mode in modes:
                    if args.settings_mode:
                        assert material(hwnd) == mode
                    elif not args.baseline:
                        assert u.SendMessageW(hwnd, 0x8000+0x3D0, mode, 0) == 1
                        assert material(hwnd) == mode
                    else:
                        assert "mode=1 active=0" in text()
                        assert not (u.GetWindowLongPtrW(hwnd, -20) & 0x80000)
                    time.sleep(.2)
                    if args.check_frame:
                        frame_result = check_custom_frame(hwnd)
                    captures[name] = capture(hwnd, run / (name + ".png"))
                    if args.soft_chrome:
                        before = capture_soft_chrome(hwnd, run / ("before-" + name + ".png"), background)
                        if name in ("Mica", "MicaAlt", "Acrylic"):
                            blue = w.DWORD(0xD77800)
                            assert dwm.DwmSetWindowAttribute(hwnd, 35, c.byref(blue), 4) == 0
                            u.SendMessageW(hwnd, 0x1A, 0, 0)
                            time.sleep(.4)
                            after = capture_soft_chrome(hwnd, run / ("soft-chrome-" + name + ".png"), background)
                            # Mica can transition from inactive gray to wallpaper
                            # while a dialog closes. Compare against its own edge
                            # surface, rather than rejecting a legitimate tint change.
                            residual = max(abs((a-e)-(b-f)) for a,e,b,f in zip(
                                before["caption_rgb"],before["edge_rgb"],
                                after["caption_rgb"],after["edge_rgb"]))
                            assert residual < 5, "caption accent diverges from material surface"
                            after["accent_recovery"] = "caption tracks surrounding material after injected blue"
                            assert sum(abs(a-b) for a,b in zip(after["caption_rgb"],after["edge_rgb"]))/3 < 30, "title bar differs from surrounding material"
                            soft_result[name] = after
                        else:
                            soft_result[name] = before
                background_changes = {}
                if not args.baseline and not args.no_screen and not args.settings_mode:
                    for name, mode in [("Mica", 2), ("Acrylic", 3)]:
                        u.SendMessageW(hwnd, 0x8000+0x3D0, mode, 0)
                        shots = []
                        for color, suffix in [(0x4040E0, "red"), (0xE04040, "blue")]:
                            background.show(color)
                            u.SetWindowPos(hwnd, w.HWND(-1), 0, 0, 0, 0, 0x13)
                            activated = bool(u.SetForegroundWindow(hwnd)) if args.activate else False
                            time.sleep(.8)
                            shots.append(capture_owned(hwnd, run / f"{name}-{suffix}.png"))
                        region = (100, 4, 400, 20)
                        background_changes[name] = {"foreground_request": activated,
                            "difference": ImageStat.Stat(ImageChops.difference(shots[0].crop(region), shots[1].crop(region))).mean[:3]}
                    u.ShowWindow(background.hwnd, 0)
                # Exercise resize and restoration while the native browser is alive.
                if not args.baseline and not args.settings_mode:
                    u.SendMessageW(hwnd, 0x8000+0x3D0, 2, 0)
                rect = w.RECT(); u.GetWindowRect(hwnd, c.byref(rect))
                u.SetWindowPos(hwnd, None, 0, 0, 790, 680, 0x16)
                time.sleep(.5)
                capture(hwnd, run / "Mica-resized.png")
                u.ShowWindow(hwnd, 6); time.sleep(.2); u.ShowWindow(hwnd, 9); time.sleep(.5)
                if not args.baseline:
                    assert material(hwnd) == (modes[0][1] if args.settings_mode else 2)
                if args.check_frame:
                    frame_result = check_custom_frame(hwnd)
                    # Maximized client must use the current monitor work area,
                    # then return to the borderless restored rectangle.
                    class MONITORINFO(c.Structure):
                        _fields_ = [("size", w.DWORD), ("monitor", w.RECT), ("work", w.RECT), ("flags", w.DWORD)]
                    u.MonitorFromWindow.argtypes = [w.HWND, w.DWORD]; u.MonitorFromWindow.restype = w.HANDLE
                    u.GetMonitorInfoW.argtypes = [w.HANDLE, c.POINTER(MONITORINFO)]
                    u.ShowWindow(hwnd, 3); time.sleep(.3)
                    info = MONITORINFO(); info.size = c.sizeof(info)
                    assert u.GetMonitorInfoW(u.MonitorFromWindow(hwnd, 2), c.byref(info))
                    area, origin = w.RECT(), w.POINT()
                    u.GetClientRect(hwnd, c.byref(area)); u.ClientToScreen(hwnd, c.byref(origin))
                    assert (origin.x, origin.y, area.right, area.bottom) == (info.work.left, info.work.top, info.work.right-info.work.left, info.work.bottom-info.work.top)
                    u.ShowWindow(hwnd, 9); time.sleep(.3)
                    frame_result = check_custom_frame(hwnd)
                    frame_result["maximize_restore"] = "work area and restored frame passed"
                capture(hwnd, run / "Mica-restored.png")
                channel.send("Page.navigate", {"url":"data:text/html,<body style='background:%2328536b'>navigation-after-material"})
                wait_for(lambda: channel.send("Runtime.evaluate", {"expression":"document.body && document.body.textContent"})["result"].get("value") == "navigation-after-material")
                channel.send("Runtime.evaluate", {"expression":"document.body.style.background='#28536b'"})
                capture(hwnd, run / "Mica-navigated.png")
            # Difference is evidence of changed rendered output, not proof of blur quality.
            differences = {}
            baseline = captures.get("Solid")
            for name in (() if args.baseline or args.no_screen or args.settings_mode else ("Mica", "MicaAlt", "Acrylic", "SolidAgain")):
                # Empty title-bar strip; avoid the live input/caret and page content.
                crop = (100, 4, min(400, baseline.width-150), 20)
                differences[name] = ImageStat.Stat(ImageChops.difference(
                    baseline.crop(crop), captures[name].crop(crop))).mean[:3]
            material_differences = {}
            if args.soft_chrome and not args.baseline and not args.settings_mode:
                for name in ("Mica", "MicaAlt", "Acrylic"):
                    material_differences[name] = {}
                    for region in ("caption_rgb", "edge_rgb"):
                        delta = sum(abs(a-b) for a,b in zip(soft_result["Solid"][region], soft_result[name][region]))/3
                        assert delta > .5, ("material indistinguishable from Solid",name,region,delta)
                        material_differences[name][region] = delta
            close_window(process.pid)
            assert process.wait(timeout=25) == 0
            result = {"checks": ("ordinary startup, visible CEF, input, resize, minimize/restore, navigation, clean exit" if args.baseline else "native styles/readback, visible CEF, input, material switches, resize, minimize/restore, navigation, clean exit"),
                      "screen_capture": not args.no_screen,
                      "window_capture": bool(args.soft_chrome),
                      "settings_ui_apply": bool(args.settings_ui),
                      "custom_frame": frame_result,
                      "soft_chrome": soft_result,
                      "material_surface_difference_from_solid": material_differences,
                      "titlebar_difference_from_solid": differences,
                      "controlled_background_change": background_changes,
                      "limitations":"fixture only; active Acrylic blur is inconclusive if foreground request fails; no real account, physical input, GPU guarantee or strength/focus parity"}
            if args.no_screen:
                result["checks"] = result["checks"].replace("visible CEF", "CEF CDP page (no pixel validation)")
            (run / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
            print(json.dumps(result, indent=2))
            print("Artifacts:", run)
        finally:
            background.close()
            server.shutdown()
            if process.poll() is None:
                close_window(process.pid)
                try: process.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"], capture_output=True)
            if previous_foreground:
                u.SetForegroundWindow(previous_foreground)
            print("Log:", log)


if __name__ == "__main__":
    main()
