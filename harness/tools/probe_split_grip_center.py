"""Measure the painted split grip against its exposed background at real DPI."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
from urllib.parse import quote
from probe_dual_pane_fit import enable_dpi_awareness, wait_for, main_window, close_window
from probe_sidebar_bookmarks import capture_composed

enable_dpi_awareness()
binary = Path(sys.argv[1]).resolve()
run = Path(tempfile.mkdtemp(prefix='grancypher_grip_center_'))
for scale in ('1', '1.25', '1.5', '1.75', '2'):
    work = run / scale
    profile = work / 'Grancypher/Profiles/Grip'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': 'data:text/html,' + quote('<body style="margin:0;background:#28536b"></body>'),
        'StartInSplitView': True, 'WindowWidth': 900, 'WindowHeight': 650,
        'AutoCropGameContentOnPageLoad': False, 'CheckForUpdatesOnStartup': False,
        'RuntimeLogEnabled': True, 'SurfaceMode': 'Solid', 'ColorMode': 'Light',
    }), encoding='utf-8')
    env = {k:v for k,v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env.update(LOCALAPPDATA=str(work), QT_SCALE_FACTOR=scale)
    process = subprocess.Popen([str(binary), '--profile', 'Grip'], cwd=work, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        log = work / 'grancypher_host.log'
        wait_for(lambda: log.exists() and '副窗格主框架加载完成' in log.read_text(encoding='utf-8'))
        time.sleep(.5)
        shot = capture_composed(main_window(process.pid)).convert('RGB')
        shot.save(work / 'split.png')
        y = shot.height // 3
        runs = []
        start = shot.width // 2 - 80
        for x in range(start + 1, shot.width // 2 + 81):
            if shot.getpixel((x, y)) != shot.getpixel((start, y)):
                if 5 <= x-start <= 30 and shot.getpixel((start,y)) != (40,83,107):
                    runs.append((start, x))
                start = x
        left, right = max(runs, key=lambda r:r[1]-r[0])
        bg = shot.getpixel((left,y))
        weights = []
        for x in range(left, right):
            weight = sum(sum(abs(a-b) for a,b in zip(shot.getpixel((x,py)),bg))
                         for py in range(shot.height//3, shot.height*2//3))
            weights.append(weight)
        assert sum(weights), (scale, left, right, bg)
        center = sum((left+i+.5)*v for i,v in enumerate(weights))/sum(weights)
        expected = (left+right)/2
        if abs(center-expected) > .26:
            import ctypes as c
            from ctypes import wintypes as w
            from probe_dual_pane_fit import _descendants
            user=c.WinDLL('user32')
            user.GetWindowRect.argtypes=[w.HWND,c.POINTER(w.RECT)]
            user.GetClassNameW.argtypes=[w.HWND,w.LPWSTR,c.c_int]
            top=main_window(process.pid)
            outer=w.RECT(); user.GetWindowRect(top,c.byref(outer))
            for child in _descendants(top):
                box=w.RECT(); user.GetWindowRect(child,c.byref(box))
                name=c.create_unicode_buffer(256); user.GetClassNameW(child,name,256)
                if name.value.startswith('Chrome_Widget'):
                    print('CEF',box.left-outer.left,box.right-outer.left,flush=True)
                elif abs(box.left-outer.left-expected)<20 or abs(box.right-outer.left-expected)<20:
                    print(name.value,box.left-outer.left,box.right-outer.left,flush=True)
        assert abs(center-expected) <= .26, (scale, center, expected, weights)
        print('PASS: scale', scale, 'gap center', expected, 'painted center', round(center,3), flush=True)
        if scale == '1':
            import ctypes as c
            from ctypes import wintypes as w
            from probe_dual_pane_fit import _descendants
            user=c.WinDLL('user32')
            user.GetWindowRect.argtypes=[w.HWND,c.POINTER(w.RECT)]
            user.SendMessageW.argtypes=[w.HWND,w.UINT,w.WPARAM,w.LPARAM]
            top=main_window(process.pid)
            outer=w.RECT(); user.GetWindowRect(top,c.byref(outer))
            candidates=[]
            for child in _descendants(top):
                box=w.RECT(); user.GetWindowRect(child,c.byref(box))
                if box.left-outer.left == left and box.right-box.left == right-left and box.bottom-box.top>100:
                    candidates.append((child,box))
            assert len(candidates)==1, candidates
            handle, before=candidates[0]
            x=(right-left)//2; y=(before.bottom-before.top)//2
            user.SendMessageW(handle,0x201,1,x|(y<<16))
            user.SendMessageW(handle,0x200,1,(x+40)|(y<<16))
            user.SendMessageW(handle,0x202,0,x|(y<<16))
            time.sleep(.2)
            after=w.RECT(); user.GetWindowRect(handle,c.byref(after))
            assert after.left-before.left >= 20, (before.left,after.left)
            print('PASS: native splitter handle still drags',flush=True)
        close_window(process.pid)
        assert process.wait(timeout=25) == 0
    finally:
        if process.poll() is None:
            subprocess.run(['taskkill','/PID',str(process.pid),'/T','/F'],capture_output=True)
print('Artifacts:', run)
