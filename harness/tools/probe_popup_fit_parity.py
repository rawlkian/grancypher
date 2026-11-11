"""Exercise GranBlue POPUP width modes against an isolated local game page."""
import ctypes
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import threading
import time

from cdp import CDP
from probe_dual_pane_fit import enable_dpi_awareness
from probe_popup_window import post_close, top_level_windows, user32, wait_for

ROOT = Path(__file__).resolve().parents[2]
HOST = 'game.granbluefantasy.jp'
PAGE = b"""<!doctype html><title>popup-fit-fixture</title>
<style>html,body{margin:0} #wrapper{width:320px;height:320px}</style>
<div id="mobage-game-container" style="zoom:1.5"><div id="wrapper"></div></div>
<div id="prt-submenu-contents">Game sidebar</div>
<section><div class="_gpf-navL">Platform sidebar</div></section>
"""


class Fixture(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Type', 'text/html')
        self.send_header('Content-Length', str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *_args):
        pass


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else (
        ROOT / 'harness/out/grancypher_qt.exe')
    scenario = sys.argv[2] if len(sys.argv) > 2 else None
    sidebar_left = scenario in ('left', 'left-rail')
    fixed_mode = {'compact': 'Compact', 'standard': 'Standard'}.get(scenario)
    split_side = None if fixed_mode or scenario == 'left-rail' else scenario
    restoring = split_side in ('restore', 'restore-compact')
    run = Path(tempfile.mkdtemp(prefix='grancypher_popup_fit_'))
    profile = run / 'Grancypher/Profiles/PopupFit'
    profile.mkdir(parents=True)
    with ThreadingHTTPServer(('127.0.0.1', 0), Fixture) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        port = server.server_address[1]
        (profile / 'settings.json').write_text(json.dumps({
            'HomeUrl': f'http://{HOST}:{port}/#mypage',
            'RuntimeLogEnabled': True,
            'CheckForUpdatesOnStartup': False,
            'WindowWidth': 1004 if split_side == 'restore' else 850,
            'StartInSplitView': restoring,
            'WindowHeight': 730,
            'SidebarOnLeft': sidebar_left,
            'GameFitMode': fixed_mode or 'Automatic',
            'SplitViewNewPaneOnLeft': sidebar_left,
        }), encoding='utf-8')
        env = dict(os.environ, LOCALAPPDATA=str(run))
        if split_side and not restoring:
            env['GRANCYPHER_SPLIT_TEST'] = 'close-right'
        process = subprocess.Popen([str(binary), '--profile', 'PopupFit',
            f'--host-resolver-rules=MAP {HOST} 127.0.0.1:{port}', '--no-proxy-server'],
            cwd=run, env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            log = run / 'grancypher_host.log'

            def debug_port():
                if not log.exists():
                    return None
                text = log.read_text(encoding='utf-8', errors='replace')
                match = re.search(r'调试端口: (\d+)', text)
                return int(match[1]) if match and '主框架加载完成' in text else None

            debug = wait_for(debug_port, what='game document loaded')
            page = wait_for(lambda: next((t for t in CDP.list_targets(debug)
                if t['type'] == 'page' and HOST in t['url']), None))
            window = wait_for(lambda: next((w for w in top_level_windows(process.pid)
                if w['title'] == 'Grancypher'), None))
            hwnd = window['hwnd']

            user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
            user32.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]

            def hit_test(side_inset):
                client = wintypes.RECT()
                assert user32.GetClientRect(hwnd, ctypes.byref(client))
                inset = round(side_inset * user32.GetDpiForWindow(hwnd) / 96)
                x = inset if sidebar_left else client.right - 1 - inset
                point = wintypes.POINT(x, client.bottom // 2)
                assert user32.ClientToScreen(hwnd, ctypes.byref(point))
                coordinates = (point.x & 0xffff) | ((point.y & 0xffff) << 16)
                return user32.SendMessageW(hwnd, 0x0084, 0, coordinates)

            resize_edge = 10 if sidebar_left else 11
            assert hit_test(12) == resize_edge, 'toolbar-side resize grip is too narrow'
            assert hit_test(18) != resize_edge, 'resize grip covers the toolbar interior'

            def rect():
                return next(w['rect'] for w in top_level_windows(process.pid)
                            if w['hwnd'] == hwnd)

            def game_pages():
                return [t for t in CDP.list_targets(debug)
                        if t['type'] == 'page' and t['title'] == 'popup-fit-fixture']

            def pane_widths(panes):
                widths = []
                for pane in panes:
                    with CDP(pane['webSocketDebuggerUrl']) as session:
                        result = session.send('Runtime.evaluate', {
                            'expression': 'innerWidth', 'returnByValue': True})
                        widths.append(result['result']['value'])
                return widths

            if restoring:
                panes = wait_for(lambda: game_pages() if len(game_pages()) == 2 else None,
                                 what='restored game panes')
                wait_for(lambda: all(abs(width - 480) <= 2 for width in pane_widths(panes)),
                         what='restored full-width panes')
                time.sleep(0.5)
                dpi = user32.GetDpiForWindow(hwnd) / 96
                assert abs(rect()[2] / dpi - 1004) <= 4, rect()
                print(f'PASS: {split_side} restores both panes without extra window growth')
                return

            with CDP(page['webSocketDebuggerUrl']) as cdp:
                def evaluate(expression):
                    result = cdp.send('Runtime.evaluate', {
                        'expression': expression, 'returnByValue': True})
                    assert 'exceptionDetails' not in result, result
                    return result['result'].get('value')

                def expect(mode, width, rails):
                    def matches():
                        actual = evaluate("""[innerWidth,
                            document.documentElement.dataset.grancypherPopupWidth,
                            ...['#prt-submenu-contents','._gpf-navL'].map(s =>
                                getComputedStyle(document.querySelector(s)).display !== 'none')]""")
                        return (abs(actual[0] - width) <= 2 and
                                actual[1:] == [str(mode), *rails])
                    wait_for(matches, what=f'mode {mode} and viewport {width}')

                def drag(delta):
                    rect = next(w['rect'] for w in top_level_windows(process.pid) if w['hwnd'] == hwnd)
                    dpi = user32.GetDpiForWindow(hwnd) / 96
                    user32.SendMessageW(hwnd, 0x0231, 0, 0)  # WM_ENTERSIZEMOVE
                    user32.SetWindowPos(hwnd, None, 0, 0,
                                        rect[2] + round(delta * dpi), rect[3], 0x0016)
                    user32.SendMessageW(hwnd, 0x0232, 0, 0)  # WM_EXITSIZEMOVE

                if fixed_mode:
                    standard = fixed_mode == 'Standard'
                    expect(int(standard), 1056 if standard else 480, (standard, False))
                    fitted_width = rect()[2]
                    for delta in (40, -40):
                        drag(delta)
                        wait_for(lambda: abs(rect()[2] - fitted_width) <= 2,
                                 what=f'{fixed_mode} remains fixed after dragging')
                        expect(int(standard), 1056 if standard else 480, (standard, False))
                    evaluate('window.popupFitBeforeReload = true')
                    cdp.send('Page.reload')
                    wait_for(lambda: evaluate("!window.popupFitBeforeReload && "
                                              "document.readyState === 'complete'"),
                             what='replacement document loaded in fixed layout')
                    expect(int(standard), 1056 if standard else 480, (standard, False))
                    print(f'PASS: fixed {fixed_mode} layout across dragging and reload; Mobage stays hidden')
                    return

                expect(0, 480, (False, False))
                # The window manager may clamp the requested height to the work area.
                wait_for(lambda: 730 < evaluate('innerHeight') <= 962,
                         what='initial game viewport height')
                if split_side:
                    before = rect()
                    dpi = user32.GetDpiForWindow(hwnd) / 96

                    panes = wait_for(lambda: game_pages() if len(game_pages()) == 2 else None,
                                     what='two game panes loaded')
                    time.sleep(0.5)  # Let the new page's layout and native bounds settle.
                    expanded = rect()
                    assert abs(expanded[2] - before[2] - round(488 * dpi)) <= 2, (before, expanded)
                    widths = pane_widths(panes)
                    assert all(abs(width - 480) <= 2 for width in widths), widths
                    surviving = wait_for(lambda: game_pages() if len(game_pages()) == 1 else None,
                                         what='one game pane after closing split')[0]
                    with CDP(surviving['webSocketDebuggerUrl']) as survivor:
                        def fitted():
                            result = survivor.send('Runtime.evaluate', {
                                'expression': 'innerWidth', 'returnByValue': True})
                            return abs(result['result']['value'] - 480) <= 2

                        wait_for(fitted, what='remaining game view fitted')
                    after = rect()
                    edge = (lambda r: r[0]) if sidebar_left else (lambda r: r[0] + r[2])
                    assert abs(edge(after) - edge(expanded)) <= 1, (expanded, after)
                    assert after[1] == expanded[1] and after[3] == before[3], (expanded, after)
                    print(f'PASS: split preserves both full-width views and closes toward the {split_side} sidebar')
                    return

                drag(40)
                expect(1, 1056, (True, False))
                drag(40)
                expect(1, 1056, (True, False))
                evaluate("""sessionStorage.setItem('__grancypherPopupWidthMode', '2');
                    window.popupFitBeforeReload = true""")
                cdp.send('Page.reload')
                wait_for(lambda: evaluate("!window.popupFitBeforeReload && "
                                          "document.readyState === 'complete'"),
                         what='replacement document loaded')
                expect(1, 1056, (True, False))
                drag(-40)
                expect(0, 480, (False, False))
                evaluate("""document.getElementById('wrapper').style.marginLeft = '6px';
                    document.getElementById('mobage-game-container').style.zoom = '1.25'""")
                expect(0, 409, (False, False))
                assert evaluate("""document.getElementById('wrapper').getBoundingClientRect().right
                    <= document.documentElement.clientWidth""")
                evaluate("document.getElementById('wrapper').style.marginLeft = ''")
                evaluate("document.getElementById('mobage-game-container').style.zoom = '1'")
                expect(0, 320, (False, False))
                evaluate("location.hash = 'authentication'")
                expect(0, 480, (False, False))
                print('PASS: two width modes, platform sidebar stays hidden, reload, zoom and login width')
        finally:
            for window in top_level_windows(process.pid):
                post_close(window['hwnd'])
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
            print('Artifacts:', run)
            server.shutdown()


if __name__ == '__main__':
    main()
