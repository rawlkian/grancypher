"""Actual CEF regression for GBF's width-change reload and smooth native corner.

Uses a loopback game fixture, isolated profile and only its own process windows.
The fixture installs the exact onresize function observed in the live game.
"""
import ctypes
import argparse
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from cdp import CDP, _http_get
import probe_dual_pane_fit as fixture


def main():
    fixture.enable_dpi_awareness()
    parser = argparse.ArgumentParser()
    parser.add_argument('binary', type=Path)
    parser.add_argument('--scale', default='1')
    parser.add_argument('--left', action='store_true')
    parser.add_argument('--dark', action='store_true')
    args = parser.parse_args()
    binary = args.binary.resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_resize_reload_'))
    fixture.GAME_PAGE = fixture.GAME_PAGE.replace('</body>', '''<script>
      sessionStorage.loads = Number(sessionStorage.loads || 0) + 1;
      window.resizeEvents = 0;
      window.addEventListener('resize', () => ++window.resizeEvents);
      const e = window.innerWidth;
      window.onresize = function(){window.document.webkitIsFullScreen||e===window.innerWidth||window.location.reload()};
    </script></body>''')
    server, port = fixture.start_server(run)
    profile = run / 'Grancypher/Profiles/ResizeProbe'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': f'https://game.granbluefantasy.jp:{port}/',
        'CheckForUpdatesOnStartup': False,
        'AutoCropGameContentOnPageLoad': False,
        'WindowWidth': 900, 'WindowHeight': 760,
        'RuntimeLogEnabled': True,
        'SidebarOnLeft': args.left,
        'ColorMode': 'Dark' if args.dark else 'Light',
    }), encoding='utf-8')
    (run / 'Grancypher/startup-profile.json').write_text('{"Profile":"Default"}')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env['LOCALAPPDATA'] = str(run)
    env['QT_SCALE_FACTOR'] = args.scale
    process = subprocess.Popen([str(binary), '--profile', 'ResizeProbe',
        f'--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}',
        '--ignore-certificate-errors', '--no-proxy-server'], cwd=run, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW)
    user = ctypes.WinDLL('user32')
    user.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int,
        ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT]
    user.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    user.GetWindowTextW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
    try:
        log = run / 'grancypher_host.log'
        fixture.wait_for(lambda: log.exists() and '主窗格主框架加载完成' in log.read_text(encoding='utf-8', errors='replace'))
        debug = int(re.search(r'调试端口: (\d+)', log.read_text(encoding='utf-8'))[1])
        target = next(t for t in _http_get('/json/list', debug) if 'game.granbluefantasy.jp' in t.get('url', ''))
        with CDP(target['webSocketDebuggerUrl']) as cdp:
            def evaluate(expression):
                result = cdp.send('Runtime.evaluate', {'expression': expression, 'returnByValue': True})
                assert 'exceptionDetails' not in result, result
                return result['result'].get('value')
            top = fixture.main_window(process.pid)
            rect = wintypes.RECT()
            user.GetWindowRect(top, ctypes.byref(rect))
            first = evaluate('performance.timeOrigin')
            for delta in (90, 160, -50, 115):
                user.SetWindowPos(top, None, 0, 0, rect.right - rect.left + delta,
                    rect.bottom - rect.top, 0x16)
                time.sleep(.4)
            assert evaluate('performance.timeOrigin') == first, 'Resizing reloaded the document'
            assert evaluate('Number(sessionStorage.loads)') == 1
            assert evaluate('window.resizeEvents') >= 4, 'Other resize listeners were suppressed'
            assert evaluate('window.onresize === null')
            evaluate('window.__grancypherRefit(true)')
            fixture.wait_for(lambda: '游戏区适配：窗口宽' in log.read_text(encoding='utf-8', errors='replace'))
            time.sleep(.6)
            assert evaluate('performance.timeOrigin') == first, 'Explicit fit reloaded the document'
            assert evaluate('Number(sessionStorage.loads)') == 1
            evaluate('window.onresize = () => { window.legitimateResize = (window.legitimateResize || 0) + 1; };')
            user.GetWindowRect(top, ctypes.byref(rect))
            user.SetWindowPos(top, None, 0, 0, rect.right - rect.left + 70,
                rect.bottom - rect.top, 0x16)
            time.sleep(.4)
            assert evaluate('window.legitimateResize') >= 1
            assert evaluate('typeof window.onresize') == 'function'
            # An explicit refresh remains available; no navigation cancellation.
            cdp.send('Page.reload')
            fixture.wait_for(lambda: evaluate('Number(sessionStorage.loads)') == 2)
            print('PASS: width changes and fit preserve document; ordinary resize and explicit reload work')
        assert json.loads((run / 'Grancypher/startup-profile.json').read_text())['Profile'] == 'Default'
        print('PASS: explicit profile launch preserves default startup choice')
        from probe_sidebar_bookmarks import capture_composed
        shot = capture_composed(top)
        shot.save(run / 'smooth_corner.png')
        corners = []
        for child in fixture._descendants(top):
            title = ctypes.create_unicode_buffer(100)
            user.GetWindowTextW(child, title, 100)
            if title.value == 'Grancypher smooth page corner':
                corners.append(child)
        assert len(corners) == 1, corners
        bounds = wintypes.RECT()
        user.GetWindowRect(corners[0], ctypes.byref(bounds))
        user.GetWindowRect(top, ctypes.byref(rect))
        crop = shot.crop((bounds.left - rect.left, bounds.top - rect.top,
                         bounds.right - rect.left, bounds.bottom - rect.top))
        crop.resize((240, 240)).save(run / 'smooth_corner_detail.png')
        colors = crop.getcolors(crop.width * crop.height)
        assert len(colors) >= 6, f'Corner has no antialiasing coverage: {colors}'
        print('PASS: native corner has antialiased intermediate colors:', len(colors))
        user.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        user.IsWindowVisible.argtypes = [wintypes.HWND]
        user.ShowWindow(top, 3)  # SW_MAXIMIZE
        fixture.wait_for(lambda: not user.IsWindowVisible(corners[0]))
        user.ShowWindow(top, 9)  # SW_RESTORE
        fixture.wait_for(lambda: user.IsWindowVisible(corners[0]))
        print('PASS: maximized windows have square content; restored windows regain the corner')
        fixture.close_window(process.pid)
        assert process.wait(timeout=25) == 0
    finally:
        server.shutdown()
        if process.poll() is None:
            subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
        print('Artifacts:', run)


if __name__ == '__main__':
    main()
