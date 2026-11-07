"""Check startup geometry, saved pin state and the pre-page background."""
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

from probe_dual_pane_fit import enable_dpi_awareness, wait_for
from probe_popup_window import top_level_windows, post_close
from probe_sidebar_bookmarks import capture_composed


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_startup_surface_'))
    requested, release = threading.Event(), threading.Event()
    class Page(BaseHTTPRequestHandler):
        def do_GET(self):
            requested.set()
            release.wait(15)
            body = b'<body style="background:#28536b">startup fixture</body>'
            self.send_response(200)
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        def log_message(self, *_): pass
    server = ThreadingHTTPServer(('127.0.0.1', 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    profile = run / 'Grancypher/Profiles/StartupSurface'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': f'http://game.granbluefantasy.jp:{server.server_port}/',
        'CheckForUpdatesOnStartup': False, 'WindowAlwaysOnTop': True,
        'SurfaceMode': 'Mica', 'SidebarOnLeft': False,
        'WindowWidth': 700, 'WindowHeight': 600,
    }), encoding='utf-8')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env['LOCALAPPDATA'] = str(run)
    process = subprocess.Popen([str(binary), '--profile', 'StartupSurface',
        f'--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{server.server_port}',
        '--no-proxy-server'], cwd=run, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW)
    user = c.WinDLL('user32')
    user.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
    user.GetWindowLongW.argtypes = [w.HWND, c.c_int]
    try:
        top = wait_for(lambda: next((win['hwnd'] for win in top_level_windows(process.pid)
                                    if win['title'] == 'Grancypher'), None))
        rectangles = []
        deadline = time.monotonic() + 15
        while not requested.is_set() and time.monotonic() < deadline:
            rect = w.RECT()
            user.GetWindowRect(top, c.byref(rect))
            rectangles.append((rect.left, rect.top, rect.right, rect.bottom))
            time.sleep(.02)
        assert requested.is_set(), 'CEF did not request the startup page'
        assert len(set(rectangles)) <= 1, rectangles
        assert user.GetWindowLongW(top, -20) & 8, 'Saved always-on-top state was lost'
        first = capture_composed(top)
        first.save(run / 'before-page.png')
        assert first.getpixel((80, 180)) == (14, 15, 17), first.getpixel((80, 180))
        release.set()
        log = run / 'grancypher_host.log'
        wait_for(lambda: log.exists() and '主框架加载完成' in log.read_text(encoding='utf-8', errors='replace'))
        time.sleep(.3)
        after = capture_composed(top)
        after.save(run / 'page-ready.png')
        assert after.getpixel((80, 180)) == (40, 83, 107)
        print('PASS: stable first-show geometry, saved pin state and matching Qt/CEF startup background')
        for win in top_level_windows(process.pid): post_close(win['hwnd'])
        assert process.wait(timeout=25) == 0
    finally:
        release.set()
        server.shutdown()
        if process.poll() is None:
            subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
        print('Artifacts:', run)


if __name__ == '__main__': main()
