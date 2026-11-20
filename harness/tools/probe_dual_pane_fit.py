"""A12 regression: dual-pane fit sums both panes' corrections.

Serves a fake game page from a loopback HTTPS server mapped onto
game.granbluefantasy.jp, opens the app in split view, and checks that the
window/pane widths are corrected by *both* panes (legacy
ResizeToKnownGameWidths semantics), not just the primary one.

The game page keeps a fixed 480 CSS px canvas, so each pane reports
"content 481 / viewport <pane width>". After fitting, both pane widths must be
close to 481, and the window must have grown by roughly the sum of the two
per-pane deficits.

The host no longer fits when the page finishes loading, so the fit is kicked
off from the page side with the same forced re-measure the host injects for a
Size preset notification; it must go through the full dual-pane
round.

Uses isolated LOCALAPPDATA and working directory; never edits real profiles.
Usage: python harness/tools/probe_dual_pane_fit.py
"""
import ctypes
from ctypes import wintypes
import json
import os
import re
import ssl
import subprocess
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

from cdp import CDP, _http_get

ROOT = Path(__file__).resolve().parents[2]

GAME_PAGE = """<!doctype html>
<html><head><meta charset="utf-8"><title>fake-gbf</title>
<style>
  html, body { margin: 0; padding: 0; background: #101418; }
  #mobage-game-container { position: absolute; left: 0; top: 0;
                           width: 480px; height: 640px; }
  #wrapper { width: 480px; height: 640px; background: #28536b; }
</style></head>
<body><div id="mobage-game-container"><div id="wrapper"></div></div></body>
</html>
"""


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        body = GAME_PAGE.encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


def start_server(work: Path):
    """HTTPS server on loopback with a throwaway self-signed certificate."""
    cert = work / "cert.pem"
    key = work / "key.pem"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(key), "-out", str(cert), "-days", "1",
         "-subj", "/CN=game.granbluefantasy.jp",
         "-addext", "subjectAltName=DNS:game.granbluefantasy.jp"],
        check=True, capture_output=True)
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    server.socket = context.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server, server.server_address[1]


def wait_for(predicate, timeout=60):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError("Timed out waiting for dual-pane fit")


def find_top_windows(pid, class_prefix="Qt"):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                              ctypes.POINTER(wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    windows = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            name = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, name, 256)
            if name.value.startswith(class_prefix):
                rect = wintypes.RECT()
                user32.GetWindowRect(hwnd, ctypes.byref(rect))
                area = (rect.right - rect.left) * (rect.bottom - rect.top)
                windows.append((area, hwnd))
        return True

    user32.EnumWindows(visit, 0)
    # Sorted by area, but Qt's hidden screen-observer window can outrank the
    # shell and has no CEF children, so callers should use main_window().
    return [hwnd for _area, hwnd in sorted(windows, reverse=True)]


def enable_dpi_awareness():
    """Match the host's per-monitor DPI mode so GetWindowRect is physical."""
    user32 = ctypes.WinDLL("user32")
    try:
        user32.SetProcessDpiAwarenessContext.argtypes = [ctypes.c_void_p]
        user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    except (AttributeError, OSError):
        pass


def close_window(pid, class_prefix="Qt"):
    windows = find_top_windows(pid, class_prefix)
    assert windows, "No host window to close"
    user32 = ctypes.WinDLL("user32")
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                  wintypes.WPARAM, wintypes.LPARAM]
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)
    return windows


def main_window(pid):
    """The shell window: the one whose subtree holds the CEF browsers."""
    tops = find_top_windows(pid)
    for top in tops:
        if game_pane_widths(top):
            return top
    return tops[0] if tops else None


def window_scale(top):
    user32 = ctypes.WinDLL("user32")
    user32.GetDpiForWindow.argtypes = [wintypes.HWND]
    user32.GetDpiForWindow.restype = wintypes.UINT
    return user32.GetDpiForWindow(top) / 96.0


def _descendants(hwnd):
    """All child windows, depth first (EnumChildWindows misbehaves here)."""
    user32 = ctypes.WinDLL("user32")
    user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
    user32.GetWindow.restype = wintypes.HWND
    GW_CHILD, GW_HWNDNEXT = 5, 2
    out = []
    stack = [hwnd]
    while stack:
        parent = stack.pop()
        child = user32.GetWindow(parent, GW_CHILD)
        while child:
            out.append(child)
            stack.append(child)
            child = user32.GetWindow(child, GW_HWNDNEXT)
    return out


def game_pane_widths(top):
    """Physical widths of the CEF browser child windows."""
    user32 = ctypes.WinDLL("user32")
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    widths = []
    for hwnd in _descendants(top):
        name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, name, 256)
        if name.value.startswith("Chrome_WidgetWin"):
            rect = wintypes.RECT()
            user32.GetWindowRect(hwnd, ctypes.byref(rect))
            width = rect.right - rect.left
            height = rect.bottom - rect.top
            if width > 100 and height > 100:
                widths.append(width)
    return sorted(widths, reverse=True)


def window_tree(pid):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                              ctypes.POINTER(wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user32.IsWindowVisible.argtypes = [wintypes.HWND]
    lines = []

    def describe(hwnd, depth):
        name = ctypes.create_unicode_buffer(256)
        user32.GetClassNameW(hwnd, name, 256)
        rect = wintypes.RECT()
        user32.GetWindowRect(hwnd, ctypes.byref(rect))
        lines.append("  " * depth + f"{name.value} "
                     f"{rect.right - rect.left}x{rect.bottom - rect.top}"
                     f" vis={int(bool(user32.IsWindowVisible(hwnd)))}")

    def walk(hwnd, depth):
        describe(hwnd, depth)
        children = []

        @callback_type
        def collect(child, _):
            children.append(child)
            return True

        user32.EnumChildWindows(hwnd, collect, 0)
        for child in children:
            walk(child, depth + 1)

    user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
    user32.GetWindow.restype = wintypes.HWND
    GW_CHILD, GW_HWNDNEXT = 5, 2

    def children_of(hwnd):
        out = []
        child = user32.GetWindow(hwnd, GW_CHILD)
        while child:
            out.append(child)
            child = user32.GetWindow(child, GW_HWNDNEXT)
        return out

    def walk(hwnd, depth):
        describe(hwnd, depth)
        for child in children_of(hwnd):
            walk(child, depth + 1)

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            walk(hwnd, 0)
        return True

    user32.EnumWindows(visit, 0)
    return "\n".join(lines)



def main():
    enable_dpi_awareness()
    binary = Path(os.environ.get("GRANCYPHER_TEST_BINARY", str(ROOT / "harness/out/grancypher_qt.exe")))
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_dual_fit_"))
    server, port = start_server(run)
    profile = run / "Grancypher/Profiles/ParitySmoke"
    profile.mkdir(parents=True)
    disabled_setting = os.environ.get("GRANCYPHER_TEST_DISABLED_FIT_SETTING")
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"https://game.granbluefantasy.jp:{port}/",
        "CheckForUpdatesOnStartup": False,
        **({disabled_setting: False} if disabled_setting else {}),
        "StartInSplitView": True,
        "HidePageScrollbars": True,
        "RuntimeLogEnabled": True,
        "WindowWidth": 900,
        "WindowHeight": 760,
        "WindowX": 100,
        "WindowY": 80,
    }), encoding="utf-8")

    # These must be on the *process* command line, before CEF parses argv.
    # Appending them later through CefCommandLine::AppendSwitch only extends
    # argv and leaves CEF's switch map stale, so the kernel never sees them.
    switches = [
        f"--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    env = dict(os.environ, LOCALAPPDATA=str(run))
    log = run / "grancypher_host.log"

    def text(check_running=True):
        if check_running and process.poll() is not None:
            raise RuntimeError(
                f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    fit_pattern = re.compile(
        r"游戏区适配：窗口宽 (\d+) → (\d+)（内容 (\d+) / 视口 (\d+)，"
        r"副 (\d+) / (\d+)[^）]*） 分屏 (\d+)/(\d+)")

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen([str(binary), "--profile", "ParitySmoke",
                                    *switches],
                                   cwd=run, env=env, stdout=output, stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            # 两栏都加载完再量：BeginMeasureRound 遇到加载中的窗格会放弃，
            # 副窗格脚本没装好时这一轮只会等来 800ms 超时。
            wait_for(lambda: "主窗格主框架加载完成" in text() and
                     "副窗格主框架加载完成" in text())
            top0 = main_window(process.pid)
            pre_widths = game_pane_widths(top0) if top0 else []
            debug = int(re.search(r"调试端口: (\d+)", text())[1])
            target = next(t for t in _http_get("/json/list", debug)
                          if "game.granbluefantasy.jp" in t.get("url", ""))
            with CDP(target["webSocketDebuggerUrl"]) as cdp:
                result = cdp.send("Runtime.evaluate", {
                    "expression": "window.cefQuery({request:'grancypher:game-size-changed'})"})
                assert "exceptionDetails" not in result, result
            if disabled_setting:
                wait_for(lambda: "页面报告 Size 档位变化" in text())
                time.sleep(1)
                assert not fit_pattern.search(text()), text()
                assert game_pane_widths(main_window(process.pid)) == pre_widths
                close_window(process.pid)
                assert process.wait(timeout=20) == 0
                print(f"PASS: {disabled_setting} blocks Size preset fitting")
                return
            match = wait_for(lambda: fit_pattern.search(text()) or None, timeout=60)
            start, end, content1, viewport1, content2, viewport2, left, right = (
                int(group) for group in match.groups())

            # Both panes must have been measured at the same host size, and the
            # fit must be driven by their combined deficit.
            top_now = main_window(process.pid)
            now_widths = game_pane_widths(top_now) if top_now else []
            detail = (f"{match.group(0)} | CEF widths before fit: {pre_widths}"
                      f" | after fit: {now_widths}\n"
                      f"{window_tree(process.pid)}")
            assert content1 == content2 == 481, detail
            assert viewport1 < content1 and viewport2 < content2, detail
            expected_growth = ((content1 - viewport1) +
                               (content2 - viewport2))
            actual_growth = (sum(now_widths) - sum(pre_widths)) / window_scale(top_now)
            assert abs(actual_growth - expected_growth) <= 10, detail

            # Per-pane split widths end up at the game width, not half of the
            # window delta.
            assert abs(left - content1) <= 4, match.group(0)
            assert abs(right - content2) <= 4, match.group(0)

            # The splitter really applied the targets: both CEF children are
            # close to the pane widths (times the DPI scale).
            widths = []
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                top = main_window(process.pid)
                widths = game_pane_widths(top) if top else []
                if len(widths) >= 2:
                    break
                time.sleep(0.3)
            assert len(widths) >= 2, (widths, window_tree(process.pid))
            scale = window_scale(main_window(process.pid))
            assert abs(widths[0] - left * scale) <= 12, (widths, scale,
                                                         match.group(0))
            assert abs(widths[1] - right * scale) <= 12, (widths, scale,
                                                          match.group(0))

            close_window(process.pid)
            assert process.wait(timeout=20) == 0
            print("PASS: dual-pane fit sums both panes and resizes the split")
            print("  ", match.group(0))
            print("   pane widths:", widths)
            print("Artifacts:", run)
        finally:
            server.shutdown()
            if process.poll() is None:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)
            print("Log:", log)


if __name__ == "__main__":
    main()
