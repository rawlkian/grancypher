"""Capture and measure the complete sidebar, including its outer frame."""
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
from urllib.parse import quote

from probe_dual_pane_fit import enable_dpi_awareness, wait_for
from probe_popup_window import top_level_windows, post_close
from probe_sidebar_bookmarks import capture_composed


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_sidebar_center_'))
    user = c.WinDLL('user32')
    user.GetDpiForWindow.argtypes = [w.HWND]
    user.ShowWindow.argtypes = [w.HWND, c.c_int]
    user.SetWindowPos.argtypes = [w.HWND, w.HWND, c.c_int, c.c_int, c.c_int, c.c_int, w.UINT]
    for left in (True, False):
        identity = 'Left' if left else 'Right'
        folder = run / identity / 'Grancypher/Profiles/Center'
        folder.mkdir(parents=True)
        (folder / 'settings.json').write_text(json.dumps({
            'HomeUrl': 'data:text/html,' + quote('<body style="background:#28536b">center fixture</body>'),
            'CheckForUpdatesOnStartup': False, 'SidebarOnLeft': left,
            'SidebarWidth': int(os.environ.get('CENTER_WIDTH', '34')),
            'WindowWidth': 700, 'WindowHeight': 600, 'SurfaceMode': 'Solid',
            'AccentColor': '#ba80ab', 'ColorMode': 'Light',
        }), encoding='utf-8')
        (folder / 'bookmarks.json').write_text(json.dumps([{
            'Id': 'center-folder', 'ParentId': None, 'IsFolder': True,
            'ShowInSidebar': True, 'Title': 'center folder', 'Url': '',
            'IconSource': '', 'IconText': '', 'IconColor': '#ba80ab',
        }]), encoding='utf-8')
        env = {k:v for k,v in os.environ.items() if not k.startswith('GRANCYPHER_')}
        env.update(LOCALAPPDATA=str(run / identity), GRANCYPHER_DUMP_WIDGETS='1')
        process = subprocess.Popen([str(binary), '--profile', 'Center'], cwd=run / identity, env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            log = run / identity / 'grancypher_host.log'
            wait_for(lambda: log.exists() and '主框架加载完成' in log.read_text(encoding='utf-8', errors='replace'))
            hwnd = wait_for(lambda: next((win['hwnd'] for win in top_level_windows(process.pid)
                                          if win['title'] == 'Grancypher'), None))
            if os.environ.get('CENTER_RESIZE'):
                user.SetWindowPos(hwnd, None, 0, 0, int(os.environ['CENTER_RESIZE']), 900, 0x16)
            time.sleep(1.3)
            if os.environ.get('CENTER_MAXIMIZED') == '1':
                user.ShowWindow(hwnd, 3)
                time.sleep(.5)
            image = capture_composed(hwnd)
            image.save(run / (identity + '.png'))
            image.crop((0 if left else image.width-75, 55, 75 if left else image.width, image.height-15)).resize((300, (image.height-70)*4)).save(run / (identity + '-detail.png'))
            scale = user.GetDpiForWindow(hwnd) / 96
            text = log.read_text(encoding='utf-8', errors='replace').rsplit('---- 控件树 1200ms ----',1)[-1]
            buttons = re.findall(r'ElaIconButton \[\] parent=QWidget \d+,\d+ (\d+)x(\d+) global=(\d+),(\d+)', text)
            edge = next(x for x in (range(image.width) if left else range(image.width-1,-1,-1))
                        if image.getpixel((x,180)) == (40,83,107))
            # Pixel coordinates are sampled at their centers.
            target = edge / 2 if left else (edge + 1 + image.width) / 2
            print(identity, 'page edge', edge, 'target', target, 'scale', scale, flush=True)
            for bw,bh,bx,by in buttons:
                x,y,width,height = [round(int(n)*scale) for n in (bx,by,bw,bh)]
                if x < 0 or y < 0 or x+width > image.width or y+height > image.height:
                    continue
                # Isolate purple accent ink; disabled icons are excluded.
                ink = [(px,py) for py in range(y,y+height) for px in range(x,x+width)
                       if (lambda rgb: rgb[0]-rgb[1] > 15 and rgb[2]-rgb[1] > 12)(image.getpixel((px,py)))]
                if not ink: continue
                center = (min(p[0] for p in ink)+max(p[0] for p in ink)+1)/2
                assert abs(center-target) <= .5, (identity, center, target, y)
            # Include custom-painted bookmark/menu/folder icons, which are not
            # individual QPushButtons in the widget tree.
            x0, x1 = (1, edge) if left else (edge+1, image.width-1)
            groups = []
            for py in range(55, image.height-15):
                xs = [px for px in range(x0,x1) if
                      (lambda rgb: rgb[0]-rgb[1] > 15 and rgb[2]-rgb[1] > 12)(image.getpixel((px,py)))]
                if not xs: continue
                if not groups or py-groups[-1][1] > 8:
                    groups.append([py,py,min(xs),max(xs)])
                else:
                    group = groups[-1]
                    group[1],group[2],group[3] = py,min(group[2],min(xs)),max(group[3],max(xs))
            for y0,y1,lo,hi in groups:
                center = (lo+hi+1)/2
                assert abs(center-target) <= .5, ('custom/painted', identity, y0, center, target)
            print('PASS:', identity, len(groups), 'painted icon rows centered within half a physical pixel')
            for win in top_level_windows(process.pid): post_close(win['hwnd'])
            assert process.wait(timeout=25) == 0
        finally:
            if process.poll() is None:
                subprocess.run(['taskkill','/PID',str(process.pid),'/T','/F'],capture_output=True)
    print('Artifacts:',run)


if __name__ == '__main__': main()
