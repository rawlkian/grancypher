"""Exercise icon controls and revised game labels using isolated profiles."""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from probe_profiles_ui import DRIVER
from probe_dual_pane_fit import enable_dpi_awareness, wait_for
from probe_popup_window import top_level_windows, post_close
from probe_sidebar_bookmarks import capture_composed


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_managers_layout_'))
    driver = run / 'driver.ps1'
    driver.write_text(DRIVER, encoding='utf-8-sig')
    pages = {'game': '游戏', 'general': '常规', 'tarou': '太郎'}
    for mode in (sys.argv[2:] or ('icons', 'game', 'general', 'tarou')):
        folder = run / mode / 'Grancypher/Profiles/Layout'
        folder.mkdir(parents=True)
        settings_file = folder / 'settings.json'
        settings_file.write_text(json.dumps({
            'HomeUrl': 'data:text/html,<title>layout</title>layout',
            'CheckForUpdatesOnStartup': False,
            'NavigationOrder': ['navigation:back', 'navigation:forward',
                                'navigation:reload', 'navigation:home', 'navigation:quick-access'],
        }), encoding='utf-8')
        env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
        env['LOCALAPPDATA'] = str(run / mode)
        env['GRANCYPHER_OPEN_ICON_MANAGER' if mode == 'icons' else 'GRANCYPHER_SETTINGS_PAGE'] = '1' if mode == 'icons' else pages[mode]
        process = subprocess.Popen([str(binary), '--profile', 'Layout'], cwd=run,
            env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW)
        def ui(action='list', name=''):
            result = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass',
                '-File', str(driver), '-AppPid', str(process.pid), '-Mode', action, '-Name', name],
                capture_output=True, encoding='utf-8', errors='replace', timeout=20)
            assert result.returncode == 0, result.stdout + result.stderr
            return result.stdout
        try:
            title = 'Grancypher · 图标管理' if mode == 'icons' else '设置'
            target = wait_for(lambda: next((w['hwnd'] for w in top_level_windows(process.pid)
                                            if w['title'] == title), None))
            time.sleep(.3)
            if mode == 'icons':
                assert ui('state', '后退').strip() == 'True|On'
                ui('toggle', '后退')
                ui('invoke', '下移 后退')
                capture_composed(target).save(run / 'icons.png')
                user = ctypes.WinDLL('user32')
                user.GetDpiForWindow.argtypes = [wintypes.HWND]
                user.SetWindowPos.argtypes = [wintypes.HWND, wintypes.HWND, ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int, wintypes.UINT]
                scale = user.GetDpiForWindow(target) / 96
                user.SetWindowPos(target, None, 0, 0, round(660 * scale), round(420 * scale), 0x16)
                time.sleep(.3)
                capture_composed(target).save(run / 'icons-small.png')
                ui('invoke', '保存')
                def saved():
                    try:
                        data = json.loads(settings_file.read_text(encoding='utf-8'))
                    except (OSError, ValueError):
                        return False
                    order = data.get('NavigationOrder', [])
                    return ('navigation:back' in data.get('HiddenTools', [])
                            and len(order) > 1
                            and order[1] == 'navigation:back')
                wait_for(saved, timeout=60)
            elif mode == 'general':
                listing = ui()
                assert '伪装进程名为 chrome.exe' in listing
                assert '启动与更新' in listing and '更新国内加速' in listing
                assert '适用于进程加速模式的加速器，重启后生效。' not in listing
                for label in ('禁用元素拖动', '禁用网页右键菜单'):
                    assert label in listing
                assert '自动裁切游戏画面' not in listing
                capture_composed(target).save(run / 'general.png')
                ui('invoke', '取消')
            elif mode == 'tarou':
                listing = ui()
                for label in ('默认打开方式', '太郎侧边栏位置', '太郎弹窗吸附',
                              '太郎面板背景图', '太郎内容面板不透明度'):
                    assert label in listing
                for label in ('自动裁切游戏画面', '伪装进程名为 chrome.exe'):
                    assert label not in listing
                capture_composed(target).save(run / 'tarou.png')
                ui('invoke', '取消')
            else:
                listing = ui()
                assert '自动裁切游戏画面' in listing
                for label in ('启用自动裁切', '裁切方式', '布局初始化或变化',
                              '切换游戏 Size 档位', '拖动调整窗口宽度后',
                              '关闭分屏的一侧后', '双视图', '游戏窗口静音'):
                    assert label in listing
                for label in ('伪装进程名为 chrome.exe', '禁用元素拖动', '隐藏页面滚动条',
                              '高分辨率优化', '太郎弹窗吸附'):
                    assert label not in listing
                assert '页面加载后自动裁切' not in listing
                capture_composed(target).save(run / 'game.png')
                ui('invoke', '取消')
            for window in top_level_windows(process.pid): post_close(window['hwnd'])
            assert process.wait(timeout=25) == 0
        finally:
            if process.poll() is None:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
    print('PASS: icon visibility/order persisted, compact layout and page grouping verified')
    print('Artifacts:', run)


if __name__ == '__main__': main()
