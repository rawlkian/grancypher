"""Tarou-specific opening, docking, geometry memory and unrelated-popup isolation.

Creates a minimal Tarou extension and an isolated profile. No user files change.
"""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from cdp import CDP
from probe_dual_pane_fit import enable_dpi_awareness
from probe_popup_window import user32, top_level_windows, wait_for, post_close
from probe_bookmark_motion import bounds

ROOT = Path(__file__).resolve().parents[2]


def run(binary, side, bookmark_side, mode='Popup', dock=True, extension_override=None,
        grouped=True):
    root = Path(tempfile.mkdtemp(prefix='grancypher_tarou_dock_'))
    profile = root / 'Grancypher/Profiles/TarouProbe'
    profile.mkdir(parents=True)
    extension = root / 'Tarou'
    panel = extension / 'src/views/sidePanel/main.html'
    panel.parent.mkdir(parents=True)
    panel.write_text('<title>Tarou docking fixture</title>Tarou panel', encoding='utf-8')
    (extension / 'peer.html').write_text('<title>unrelated popup</title>Peer', encoding='utf-8')
    (extension / 'worker.js').write_text('chrome.runtime.onInstalled.addListener(()=>{});', encoding='utf-8')
    (extension / 'manifest.json').write_text(json.dumps({
        'name': 'Tarou', 'version': '1.0', 'manifest_version': 3,
        'permissions': ['sidePanel', 'tabs'], 'background': {'service_worker': 'worker.js'},
        'action': {}, 'side_panel': {'default_path': 'src/views/sidePanel/main.html'},
    }), encoding='utf-8')
    if extension_override:
        extension = Path(extension_override)
    settings = profile / 'settings.json'
    settings.write_text(json.dumps({
        'HomeUrl': 'data:text/html,<title>tarou-probe-home</title>Fixture',
        'ExtensionFolders': [str(extension)], 'TarouOpenMode': mode,
        'TarouDockMode': side if dock else 'None',
        'TarouGroupWithMainWindow': grouped,
        'WindowAlwaysOnTop': not grouped,
        'BookmarkBarMode': 'Floating', 'BookmarkFloatDisplay': 'Icons',
        'BookmarkFloatDocked': True, 'BookmarkFloatSide': bookmark_side,
        'AutoFlipDockedPanels': False, 'BookmarkFloatFullWidth': 160,
        'WindowWidth': 500, 'WindowHeight': 650, 'WindowX': 650, 'WindowY': 100,
        'CheckForUpdatesOnStartup': False, 'AutoCropGameContentOnPageLoad': False,
        'RuntimeLogEnabled': True,
    }), encoding='utf-8')
    (profile / 'bookmarks.json').write_text('[]', encoding='utf-8')
    env = dict(os.environ, LOCALAPPDATA=str(root), GRANCYPHER_CEF_POPUP='window')
    for key in ['GRANCYPHER_FLOAT_SELFTEST', 'GRANCYPHER_FLOAT_MOTION_PROBE', 'GRANCYPHER_SETTINGS_PAGE']:
        env.pop(key, None)
    if mode == 'Sidebar':
        env['GRANCYPHER_TOGGLE_SIDE_PANEL'] = '1'
    process = None
    with (root / 'stderr.log').open('w') as output:
        process = subprocess.Popen([str(binary), '--profile', 'TarouProbe'], cwd=root,
            env=env, stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            def log():
                assert process.poll() is None, process.returncode
                path = root / 'grancypher_host.log'
                return path.read_text(encoding='utf-8', errors='replace') if path.exists() else ''
            wait_for(lambda: '扩展 id 已登记:' in log(), what='Tarou extension registration')
            port = int(re.search(r'调试端口: (\d+)', log())[1])
            with CDP.connect_browser(port) as cdp:
                worker = wait_for(lambda: next((t for t in cdp.send('Target.getTargets')['targetInfos']
                    if t['type'] == 'service_worker' and t['url'].startswith('chrome-extension://')), None))
                session = cdp.send('Target.attachToTarget', {'targetId': worker['targetId'], 'flatten': True})['sessionId']

                def evaluate(expression):
                    result = cdp.send('Runtime.evaluate', {'expression': expression,
                        'returnByValue': True, 'awaitPromise': True, 'userGesture': True}, session_id=session)
                    assert 'exceptionDetails' not in result, result
                    return result.get('result', {}).get('value')

                wait_for(lambda: evaluate('!!globalThis.__grancypherSidePanelRequests'), what='side panel forwarding')
                def open_panel():
                    # Feed the same successful-open queue consumed by the host.
                    # CDP cannot grant a Chrome user gesture to a service worker.
                    evaluate("globalThis.__grancypherSidePanelRequests.push(chrome.runtime.getURL('src/views/sidePanel/main.html'))")

                windows = top_level_windows(process.pid)
                main = max(windows, key=lambda w: w['rect'][2])['hwnd']
                floating = min(windows, key=lambda w: w['rect'][2])['hwnd']
                original_count = len(windows)
                original = bounds(main)
                open_panel()
                if mode == 'Sidebar':
                    wait_for(lambda: bounds(main)[2] - bounds(main)[0] > original[2] - original[0],
                             what='main window widened for embedded Tarou')
                    assert len(top_level_windows(process.pid)) == original_count
                    wait_for(lambda: '扩展侧边栏已关闭' in log() and bounds(main) == original,
                             what='main window restored after closing Tarou')
                    print('PASS: embedded Tarou opens and closes with main window geometry restored', flush=True)
                    return

                def popup():
                    return next((w for w in top_level_windows(process.pid) if 'Tarou' in w['title']), None)
                tarou = wait_for(popup, what='standalone Tarou popup')['hwnd']
                if dock:
                    owner_before = bounds(main)
                    panel_before = bounds(tarou)
                    dx, dy = 36, 24
                    proposed = wintypes.RECT(panel_before[0] + dx, panel_before[1] + dy,
                                             panel_before[2] + dx, panel_before[3] + dy)
                    user32.SendMessageW(tarou, 0x0231, 0, 0)  # WM_ENTERSIZEMOVE
                    handled = user32.SendMessageW(tarou, 0x0216, 0, ctypes.addressof(proposed))  # WM_MOVING
                    user32.SetWindowPos(tarou, None, proposed.left, proposed.top, 0, 0, 0x0015)
                    user32.SendMessageW(tarou, 0x0232, 0, 0)  # WM_EXITSIZEMOVE
                    assert handled, 'Tarou did not handle the docked title-bar drag'
                    assert bounds(main)[:2] == (owner_before[0] + dx, owner_before[1] + dy)
                    assert bounds(tarou)[0] == panel_before[0] + dx
                    print(f'PASS: dragging docked Tarou moves both windows (linked={grouped})', flush=True)
                if not grouped:
                    user32.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
                    user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]
                    user32.GetWindow.restype = wintypes.HWND
                    ex_style = user32.GetWindowLongW(tarou, -20)
                    assert not (ex_style & 0x0080), 'Tarou has tool-window style'
                    assert not user32.GetWindow(tarou, 4), 'Tarou has a native owner'
                    assert not (ex_style & 0x0008), 'Tarou inherited topmost'
                    assert user32.GetWindowLongW(main, -20) & 0x0008

                    def docked():
                        strip_width = round(44 * user32.GetDpiForWindow(main) / 96)
                        return abs(bounds(main)[0] - bounds(tarou)[2] - strip_width) <= 2

                    wait_for(docked, what='independent Tarou docked outside bookmarks')
                    panel_x = bounds(tarou)[0]
                    x, y, _, _ = bounds(main)
                    user32.SetWindowPos(main, None, x + 30, y + 15, 0, 0, 0x0015)
                    wait_for(lambda: bounds(tarou)[0] != panel_x,
                             what='independent Tarou follows owner move')
                    assert docked(), (bounds(main), bounds(tarou), bounds(floating))
                    user32.ShowWindow(main, 6)
                    wait_for(lambda: user32.IsIconic(main), what='main window minimized')
                    time.sleep(.2)
                    assert not user32.IsIconic(tarou), 'Tarou minimized with main window'
                    user32.ShowWindow(tarou, 6)
                    wait_for(lambda: user32.IsIconic(tarou), what='Tarou minimized independently')
                    user32.ShowWindow(main, 9)
                    wait_for(lambda: not user32.IsIconic(main), what='main window restored')
                    time.sleep(.2)
                    assert user32.IsIconic(tarou), 'Tarou restored with main window'
                    user32.SetWindowPos(main, None, x, y, 0, 0, 0x0015)
                    user32.ShowWindow(tarou, 9)
                    wait_for(docked, what='independent Tarou redocks after restore')
                    print('PASS: Tarou stays docked with its own preview, minimization and topmost state',
                          flush=True)
                    return
                open_panel()
                time.sleep(1.2)
                assert len([w for w in top_level_windows(process.pid) if 'Tarou' in w['title']]) == 1
                peer = None
                if not extension_override:
                    evaluate("chrome.windows.create({url:chrome.runtime.getURL('peer.html'),type:'popup',width:380,height:400})")
                    peer = wait_for(lambda: next((w for w in top_level_windows(process.pid) if w['title'] == 'unrelated popup'), None))['hwnd']
                    peer_rect = bounds(peer)
                else:
                    page = next(t for t in cdp.send('Target.getTargets')['targetInfos']
                        if t['url'].split('?')[0].endswith('/src/views/sidePanel/main.html'))
                    panel_session = cdp.send('Target.attachToTarget', {'targetId': page['targetId'], 'flatten': True})['sessionId']
                    rendered = cdp.send('Runtime.evaluate', {'expression': 'document.body.innerText.length',
                        'returnByValue': True}, session_id=panel_session)['result']['value']
                    assert rendered > 50, rendered
                    print('PASS: real Tarou panel rendered; extension files unchanged', flush=True)

                if not extension_override:
                    page = next(t for t in cdp.send('Target.getTargets')['targetInfos']
                        if t['title'] == 'Tarou docking fixture')
                    panel_session = cdp.send('Target.attachToTarget', {
                        'targetId': page['targetId'], 'flatten': True})['sessionId']

                    def content_zoom():
                        return cdp.send('Runtime.evaluate', {
                            'expression': 'Number(getComputedStyle(document.documentElement).zoom)', 'returnByValue': True},
                            session_id=panel_session)['result']['value']

                    @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
                    def find_renderer(hwnd, _):
                        name = ctypes.create_unicode_buffer(128)
                        user32.GetClassNameW(hwnd, name, len(name))
                        if name.value == 'Chrome_RenderWidgetHostHWND':
                            renderers.append(hwnd)
                        return True

                    renderers = []
                    user32.EnumChildWindows.argtypes = [
                        wintypes.HWND, type(find_renderer), wintypes.LPARAM]
                    user32.EnumChildWindows(tarou, find_renderer, 0)
                    assert renderers, 'Tarou renderer HWND missing'
                    original = bounds(tarou)
                    zoom = content_zoom()
                    for delta, expected in [(120, True), (-120, False)]:
                        user32.SendMessageW(renderers[0], 0x020A,
                                            ((delta & 0xffff) << 16) | 0x0008, 0)
                        wait_for(lambda: (content_zoom() > zoom) if expected else
                                 abs(content_zoom() - zoom) < 0.01, what='Tarou Ctrl+wheel zoom')
                        assert bounds(tarou) == original

                def check_edges():
                    owner, tool = bounds(main), bounds(tarou)
                    # The compact column is 44 DIP wide. Its HWND includes the
                    # expansion canvas; the docking edge must use visible width.
                    scale = user32.GetDpiForWindow(main) / 96
                    strip_width = round(44 * scale)
                    offset = strip_width if side == bookmark_side else 0
                    gap = owner[0] - tool[2] if side == 'Left' else tool[0] - owner[2]
                    assert abs(gap - offset) <= 2, (side, bookmark_side, gap, offset, owner, tool, bounds(floating))

                if dock:
                    check_edges()
                    x, y, _, _ = bounds(main)
                    for i in range(30):
                        user32.SetWindowPos(main, None, x + i, y + i % 5, 0, 0, 0x0015)
                        check_edges()
                        if peer: assert bounds(peer) == peer_rect, 'unrelated popup followed owner'
                        time.sleep(.01)
                    print(f'PASS: {side}/{bookmark_side}, 30 owner moves, correct same-side priority', flush=True)

                # Resize the panel, close, then reopen: the requested 360x800
                # must never replace the user-chosen normal size and position.
                x, y, _, _ = bounds(tarou)
                user32.SendMessageW(tarou, 0x0231, 0, 0)  # WM_ENTERSIZEMOVE
                user32.SetWindowPos(tarou, None, x + (0 if dock else 37), y + (0 if dock else 21),
                                    round(220 * user32.GetDpiForWindow(tarou) / 96), 540, 0x0014)
                user32.SendMessageW(tarou, 0x0232, 0, 0)  # WM_EXITSIZEMOVE
                time.sleep(.3)
                remembered = bounds(tarou)
                assert abs(remembered[2] - remembered[0] -
                           round(220 * user32.GetDpiForWindow(tarou) / 96)) <= 2, remembered
                # Late browser placement must not replace the user's geometry.
                user32.SetWindowPos(tarou, None, 50, 60, 980, 770, 0x0014)
                assert bounds(tarou) == remembered, 'browser replaced user geometry'
                user32.ShowWindow(tarou, 6)
                wait_for(lambda: user32.IsIconic(tarou), what='Tarou minimized')
                user32.ShowWindow(tarou, 9)
                wait_for(lambda: bounds(tarou) == remembered, what='Tarou restore bounds')
                post_close(tarou)
                wait_for(lambda: not user32.IsWindow(tarou), what='Tarou close')
                saved = json.loads(settings.read_text(encoding='utf-8-sig'))
                assert any('WindowPanel' in key for key in saved['TarouWindowSizes']), saved['TarouWindowSizes']
                open_panel()
                reopened = wait_for(popup, what='reopened Tarou')['hwnd']
                actual = bounds(reopened)
                assert all(abs(a-b) <= 1 for a, b in zip(actual, remembered)), (actual, remembered)
                print(f'PASS: {side}/{bookmark_side}, docking={dock}, popup geometry restored', flush=True)
        finally:
            for window in top_level_windows(process.pid): post_close(window['hwnd'])
            try:
                assert process.wait(timeout=20) == 0
            except subprocess.TimeoutExpired:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
                raise
            print('Artifacts:', root, flush=True)


if __name__ == '__main__':
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / 'harness/out/grancypher_qt_tarou.exe'
    if len(sys.argv) > 2:
        run(binary, 'Left', 'Left', extension_override=sys.argv[2])
        sys.exit(0)
    run(binary, 'Left', 'Left', mode='Sidebar')
    for side in ['Left', 'Right']:
        for bookmark_side in ['Left', 'Right']:
            run(binary, side, bookmark_side)
    run(binary, 'Left', 'Left', dock=False)
    run(binary, 'Left', 'Left', grouped=False)
