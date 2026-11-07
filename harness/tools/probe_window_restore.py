"""Verify window placement survives restarts without DPI/frame drift."""
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from probe_dual_pane_fit import enable_dpi_awareness, wait_for
from probe_popup_window import top_level_windows, post_close


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_window_restore_'))
    folder = run / 'Grancypher/Profiles/WindowRestore'
    folder.mkdir(parents=True)
    settings = folder / 'settings.json'
    settings.write_text(json.dumps({'HomeUrl': 'data:text/html,<title>restore</title>restore',
        'CheckForUpdatesOnStartup': False, 'WindowWidth': 560, 'WindowHeight': 440,
        'WindowX': 70, 'WindowY': 80}), encoding='utf-8')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env['LOCALAPPDATA'] = str(run)
    user = c.WinDLL('user32')
    user.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
    user.SetWindowPos.argtypes = [w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT]
    user.ShowWindow.argtypes = [w.HWND, c.c_int]
    def rect(hwnd):
        r = w.RECT()
        user.GetWindowRect(hwnd, c.byref(r))
        return r.left, r.top, r.right-r.left, r.bottom-r.top
    expected = None
    for cycle in ('move', 'normal', 'maximized', 'minimized', 'final'):
        log = run / 'grancypher_host.log'
        log.unlink(missing_ok=True)
        process = subprocess.Popen([str(binary), '--profile', 'WindowRestore'], cwd=run, env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            hwnd = wait_for(lambda: next((win['hwnd'] for win in top_level_windows(process.pid)
                                          if win['title'] == 'Grancypher'), None))
            wait_for(lambda: log.exists() and '主框架加载完成' in log.read_text(encoding='utf-8', errors='replace'))
            time.sleep(.6)
            actual = rect(hwnd)
            print(cycle, actual, flush=True)
            if expected is not None:
                assert all(abs(a-b) <= 1 for a,b in zip(actual, expected)), (cycle, expected, actual)
            if cycle == 'move':
                user.SetWindowPos(hwnd, None, 180, 140, 900, 720, 0x14)
                time.sleep(.3)
                expected = rect(hwnd)
            elif cycle == 'maximized':
                user.ShowWindow(hwnd, 3)
                time.sleep(.3)
            elif cycle == 'minimized':
                user.ShowWindow(hwnd, 6)
                time.sleep(.3)
            post_close(hwnd)
            exit_code = process.wait(timeout=25)
            assert exit_code == 0, (cycle, exit_code, str(run))
            print('saved', {k:v for k,v in json.loads(settings.read_text(encoding='utf-8')).items()
                            if k in ('WindowX', 'WindowY', 'WindowWidth', 'WindowHeight')}, flush=True)
        finally:
            if process.poll() is None:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
    print('PASS: move/resize, repeated restart, maximized and minimized placement')
    print('Artifacts:', run)


if __name__ == '__main__': main()
