"""Check active material captions and legacy-thin browser margins with real CEF."""
import ctypes as c
from ctypes import wintypes as w
from collections import Counter
import json
import math
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from urllib.parse import quote

from probe_dual_pane_fit import enable_dpi_awareness, main_window, wait_for, _descendants
from probe_popup_window import top_level_windows, post_close
from probe_sidebar_bookmarks import capture_composed


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_active_caption_'))
    user = c.WinDLL('user32')
    dwm = c.WinDLL('dwmapi')
    user.SetForegroundWindow.argtypes = [w.HWND]
    user.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
    user.GetWindowRect.argtypes = [w.HWND, c.POINTER(w.RECT)]
    user.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
    user.GetDpiForWindow.argtypes = [w.HWND]
    dwm.DwmGetWindowAttribute.argtypes = [w.HWND, w.DWORD, c.c_void_p, w.DWORD]
    for theme in ('Light', 'Dark'):
        for mode, number in (('Mica', 2), ('Acrylic', 3), ('MicaAlt', 4)):
            identity = theme + mode
            profile = run / 'Grancypher/Profiles' / identity
            profile.mkdir(parents=True)
            (profile / 'settings.json').write_text(json.dumps({
                'HomeUrl': 'data:text/html,' + quote('<body style="background:#28536b">caption fixture</body>'),
                'CheckForUpdatesOnStartup': False, 'SurfaceMode': mode,
                'ColorMode': theme, 'WindowWidth': 700, 'WindowHeight': 600,
                'SidebarOnLeft': False, 'WindowOpacity': 1.0,
            }), encoding='utf-8')
            env = {k: v for k, v in os.environ.items() if not k.startswith(('GRANCYPHER_', 'QT_'))}
            env['LOCALAPPDATA'] = str(run)
            log = run / 'grancypher_host.log'
            if log.exists(): log.unlink()
            process = subprocess.Popen([str(binary), '--profile', identity], cwd=run, env=env,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                creationflags=subprocess.CREATE_NO_WINDOW)
            try:
                wait_for(lambda: log.exists() and '主框架加载完成' in log.read_text(encoding='utf-8', errors='replace'))
                top = wait_for(lambda: next((win['hwnd'] for win in top_level_windows(process.pid)
                                             if win['title'] == 'Grancypher'), None))
                time.sleep(.4)
                caption = c.c_uint()
                # Some DWM builds accept setting caption color but reject
                # querying it. The composed pixels below are the regression.
                if dwm.DwmGetWindowAttribute(top, 35, c.byref(caption), 4) == 0:
                    assert caption.value == 0xfffffffe, hex(caption.value)
                material = c.c_int()
                assert dwm.DwmGetWindowAttribute(top, 38, c.byref(material), 4) == 0
                assert material.value == number
                user.SetForegroundWindow(top)
                for active in (0, 1, 0, 1):
                    user.SendMessageW(top, 0x86, active, -1)
                    time.sleep(.2)
                    image = capture_composed(top)
                    sample = Counter(image.crop((70, 7, 190, 32)).getdata()).most_common(1)[0][0]
                    assert sample != (0, 120, 212), (identity, active, sample)
                    assert image.getpixel((100, 180)) == (40, 83, 107), 'CEF surface disappeared'
                image.save(run / (identity + '-active.png'))
                outer = w.RECT()
                user.GetWindowRect(top, c.byref(outer))
                browsers = []
                for hwnd in _descendants(top):
                    name = c.create_unicode_buffer(100)
                    user.GetClassNameW(hwnd, name, 100)
                    if not name.value.startswith('Chrome_WidgetWin'): continue
                    bounds = w.RECT()
                    user.GetWindowRect(hwnd, c.byref(bounds))
                    if bounds.right - bounds.left > 100 and bounds.bottom - bounds.top > 100:
                        browsers.append(bounds)
                assert browsers
                bounds = max(browsers, key=lambda b: (b.right-b.left)*(b.bottom-b.top))
                gaps = bounds.left - outer.left, outer.bottom - bounds.bottom
                limit = math.ceil(user.GetDpiForWindow(top) / 96)
                assert all(0 < gap <= limit for gap in gaps), (identity, gaps, limit)
                print('PASS:', identity, 'active/inactive captions, CEF rendering, margins', gaps)
                for window in top_level_windows(process.pid): post_close(window['hwnd'])
                assert process.wait(timeout=25) == 0
            finally:
                if process.poll() is None:
                    subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
    print('Artifacts:', run)


if __name__ == '__main__': main()
