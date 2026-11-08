"""Capture compositor frames during expansion and verify native owner following.

Uses only an isolated profile and windows created by this probe.
"""
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

import numpy as np
from PIL import Image
from windows_capture import WindowsCapture
from probe_dual_pane_fit import enable_dpi_awareness
from probe_popup_window import top_level_windows, wait_for, post_close, user32

ROOT = Path(__file__).resolve().parents[2]

def bounds(hwnd):
    rect = w.RECT()
    assert user32.GetWindowRect(hwnd, c.byref(rect))
    return rect.left, rect.top, rect.right, rect.bottom

def run(binary, side):
    root = Path(tempfile.mkdtemp(prefix='grancypher_motion_'))
    profile = root / 'Grancypher/Profiles/Motion'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': 'data:text/html,<body style="background:lightblue">Motion fixture',
        'BookmarkBarMode': 'Floating', 'BookmarkFloatDisplay': 'Icons',
        'BookmarkFloatSide': side, 'BookmarkFloatDocked': True,
        'BookmarkFloatFullWidth': 160, 'AutoFlipDockedPanels': False,
        'WindowX': 500, 'WindowY': 200, 'WindowWidth': 600, 'WindowHeight': 500,
        'AutoCropGameContentOnPageLoad': False, 'CheckForUpdatesOnStartup': False,
    }), encoding='utf-8')
    (profile / 'bookmarks.json').write_text('[]', encoding='utf-8')
    env = dict(os.environ, LOCALAPPDATA=str(root), GRANCYPHER_FLOAT_MOTION_PROBE='1')
    for key in ['GRANCYPHER_FLOAT_SELFTEST', 'GRANCYPHER_FLOAT_EXPANDED', 'GRANCYPHER_SETTINGS_PAGE']:
        env.pop(key, None)
    with (root / 'stderr.log').open('w') as log:
        process = subprocess.Popen([str(binary), '--profile', 'Motion'], cwd=root, env=env,
                                   stdout=log, stderr=log, creationflags=subprocess.CREATE_NO_WINDOW)
        control = None
        try:
            windows = wait_for(lambda: (found if len(found := [item for item in top_level_windows(process.pid)
                                                               if 'Grancypher' in item['title']]) == 2 else None))
            main, panel = sorted(windows, key=lambda item: item['rect'][2], reverse=True)
            main, panel = main['hwnd'], panel['hwnd']
            time.sleep(.4)
            original_panel = bounds(panel)
            user32.WindowFromPoint.argtypes = [w.POINT]
            user32.WindowFromPoint.restype = w.HWND
            empty_x = original_panel[0] + 10 if side == 'Left' else original_panel[2] - 10
            assert user32.WindowFromPoint(w.POINT(empty_x, original_panel[1] + 20)) != panel, 'hidden canvas intercepts input'
            frames = []
            native_changes = []
            capture = WindowsCapture(window_hwnd=panel, cursor_capture=False, draw_border=False, secondary_window=False)
            @capture.event
            def on_frame_arrived(frame, _control):
                frames.append(frame.frame_buffer.copy())
                native_changes.append(bounds(panel) != original_panel)
            @capture.event
            def on_closed():
                pass
            control = capture.start_free_threaded()
            time.sleep(5.2)
            control.stop(); control = None
            assert len(frames) >= 10, len(frames)
            assert not any(native_changes), 'native window moved during expansion'
            sizes = {frame.shape for frame in frames}
            assert len(sizes) == 1, sizes
            # The inner border and icon column must have identical presented pixels.
            first = frames[0]
            column = slice(-45, None) if side == 'Left' else slice(0, 45)
            reference = first[12:38, column, :3].astype(int)
            max_change = max(np.abs(frame[12:38, column, :3].astype(int) - reference).max() for frame in frames)
            assert max_change <= 2, (side, 'icon column compositor change', max_change)
            alpha_widths = [int(np.count_nonzero(frame[min(24, frame.shape[0]-1), :, 3])) for frame in frames]
            assert max(alpha_widths) - min(alpha_widths) > 50, 'capture missed the expansion'
            images = [Image.fromarray(frame[:, :, [2, 1, 0, 3]]) for frame in frames]
            output = ROOT / f'harness/out/bookmark-motion-{side.lower()}.gif'
            images[0].save(output, save_all=True, append_images=images[1:], duration=40, loop=0, disposal=2)
            print('PASS', side, 'compositor frames=', len(frames), 'fixed icon column max pixel change=', max_change, flush=True)

            mx,my,mr,mb = bounds(main)
            gaps = []
            # A return from SetWindowPos includes the synchronous native callback.
            for index in range(60):
                px = mx + (index if index < 30 else 60-index)
                user32.SetWindowPos(main, None, px, my + index % 10, 0, 0, 0x0015)
                owner, tool = bounds(main), bounds(panel)
                gaps.append(owner[0] - tool[2] if side == 'Left' else tool[0] - owner[2])
                time.sleep(.008)
            assert max(abs(gap) for gap in gaps) <= 1, gaps
            print('PASS', side, '60 owner moves, maximum following gap=', max(abs(gap) for gap in gaps), flush=True)
        finally:
            if control: control.stop()
            for window in top_level_windows(process.pid): post_close(window['hwnd'])
            try: process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
            print('Artifacts:', root, flush=True)

if __name__ == '__main__':
    enable_dpi_awareness()
    binary = (Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'harness/out/grancypher_qt.exe').resolve()
    for side in ['Left', 'Right']: run(binary, side)
