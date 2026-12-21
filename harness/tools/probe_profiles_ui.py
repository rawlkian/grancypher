"""Exercise the restored accounts menu and profile manager in an isolated run."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import ctypes
from ctypes import wintypes

import psutil
from probe_dual_pane_fit import wait_for, enable_dpi_awareness
from probe_sidebar_bookmarks import post_click, capture_composed
from probe_popup_window import top_level_windows, post_close

DRIVER = r'''
param([int]$AppPid,[string]$Mode,[string]$Name,[string]$Value)
$ErrorActionPreference='Stop'
[Console]::OutputEncoding=[System.Text.Encoding]::UTF8
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$condition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ProcessIdProperty,$AppPid)
$tops=[System.Windows.Automation.AutomationElement]::RootElement.FindAll([System.Windows.Automation.TreeScope]::Children,$condition)
$all=@()
foreach($top in $tops) {
 $all+=,$top
 foreach($element in $top.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)) {$all+=,$element}
}
if($Mode -eq 'list') {
 foreach($element in $all) { Write-Output ($element.Current.ControlType.ProgrammaticName+'|'+$element.Current.Name) }
 exit
}
$found=$all | Where-Object {$_.Current.Name -eq $Name -or ($Mode -in @('select','bounds') -and $_.Current.Name.StartsWith($Name))} | Select-Object -First 1
if(-not $found -and $Mode -eq 'invoke' -and $Name -eq 'OK') {
 $found=$all | Where-Object {$_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Button -and $_.Current.Name -match '^(确定|确认|&?OK)(\(&?[A-Z]\))?$'} | Select-Object -First 1
}
if(-not $found -and $Mode -eq 'invoke' -and $Name -eq '&Yes') {
 $found=$all | Where-Object {$_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Button -and $_.Current.Name -match '^(是|&?Yes)(\(&?[A-Z]\))?$'} | Select-Object -First 1
}
if(-not $found) {throw ('Missing control: '+$Name)}
if($Mode -eq 'bounds') {
 try {$found.GetCurrentPattern([System.Windows.Automation.ScrollItemPattern]::Pattern).ScrollIntoView()} catch {}
 Start-Sleep -Milliseconds 150
 $r=$found.Current.BoundingRectangle
 @{x=$r.X;y=$r.Y;width=$r.Width;height=$r.Height} | ConvertTo-Json -Compress
}
if($Mode -eq 'invoke') {$found.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()}
if($Mode -eq 'toggle') {$found.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle()}
if($Mode -eq 'state') {Write-Output ($found.Current.IsEnabled.ToString()+'|'+$found.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Current.ToggleState.ToString())}
if($Mode -eq 'select') {$found.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select()}
if($Mode -eq 'input') {
 $editCondition=New-Object System.Windows.Automation.PropertyCondition([System.Windows.Automation.AutomationElement]::ControlTypeProperty,[System.Windows.Automation.ControlType]::Edit)
 $edit=$found.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$editCondition)
 if(-not $edit) {throw 'Missing edit field'}
 $pattern=$edit.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern)
 $pattern.SetValue($Value)
 Start-Sleep -Milliseconds 200
 if($pattern.Current.Value -ne $Value) {throw ('Input value mismatch: '+$pattern.Current.Value)}
}
'''


def main():
    enable_dpi_awareness()
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_profiles_ui_'))
    data = run / 'Grancypher'
    for identity in ('Default', 'ProfileUi', 'DisposableA', 'DisposableB'):
        folder = data / 'Profiles' / identity
        folder.mkdir(parents=True)
        (folder / 'settings.json').write_text(json.dumps({
            'HomeUrl': 'data:text/html,<title>profiles-ui</title>profile test',
            'CheckForUpdatesOnStartup': False, 'RuntimeLogEnabled': True,
            'WindowHeight': 900,
        }), encoding='utf-8')
    (data / 'startup-profile.json').write_text('{"Profile":"Default"}')
    driver = run / 'driver.ps1'
    driver.write_text(DRIVER, encoding='utf-8-sig')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env.update(LOCALAPPDATA=str(run), GRANCYPHER_OPEN_ACCOUNTS_MENU='1')
    process = subprocess.Popen([str(binary), '--profile', 'ProfileUi'], cwd=run, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW)
    children = []
    def ui(mode='list', name='', value=''):
        result = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass',
            '-File', str(driver), '-AppPid', str(process.pid), '-Mode', mode,
            '-Name', name, '-Value', value], capture_output=True, encoding='utf-8', errors='replace', timeout=20)
        assert result.returncode == 0, result.stdout + result.stderr
        return result.stdout
    def click_check(name):
        rect = json.loads(ui('bounds', name))
        manager = next(w['hwnd'] for w in top_level_windows(process.pid) if w['title'] == '用户配置管理')
        user = ctypes.WinDLL('user32')
        user.GetDpiForWindow.argtypes = [wintypes.HWND]
        user.ScreenToClient.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
        scale = user.GetDpiForWindow(manager) / 96
        point = wintypes.POINT(round(rect['x'] + 20 * scale), round(rect['y'] + rect['height'] / 2))
        user.ScreenToClient(manager, ctypes.byref(point))
        post_click(manager, point.x, point.y)
        time.sleep(.2)
    try:
        log = run / 'grancypher_host.log'
        wait_for(lambda: log.exists() and '主框架加载完成' in log.read_text(encoding='utf-8', errors='replace'))
        time.sleep(2)
        controls = ui()
        assert '用户配置管理…' in controls and '新建账户配置…' in controls, controls
        ui('invoke', '用户配置管理…')
        time.sleep(.5)
        controls = ui()
        assert re.search(r'ControlType\.(Window|Pane)\|用户配置管理', controls), controls
        manager = next(w['hwnd'] for w in top_level_windows(process.pid) if w['title'] == '用户配置管理')
        capture_composed(manager).save(run / 'profile-manager-initial.png')
        for text in ('启动此配置', '新建', '重命名', '删除所选', '设为默认启动', '全选可删除项', '运行中'):
            assert text in controls, controls
        assert 'ControlType.Button|应用' not in controls, controls
        assert 'ControlType.CheckBox|全选可删除项' in controls, controls
        assert str(data) not in controls, controls
        assert '数据目录：Profiles' in controls, controls
        ui('select', 'DisposableA')
        ui('invoke', '上移')
        order_file = data / 'Profiles' / 'profile-order.json'
        wait_for(lambda: order_file.exists())
        assert json.loads(order_file.read_text())['Order'] == [
            'DisposableA', 'Default', 'DisposableB', 'ProfileUi']
        controls = ui()
        assert controls.index('ControlType.ListItem|DisposableA') < controls.index(
            'ControlType.ListItem|Default'), controls
        ui('invoke', '下移')
        wait_for(lambda: json.loads(order_file.read_text())['Order'][0] == 'Default')
        print('PASS: moving a profile refreshes the list and preserves selection')
        click_check('Default')
        assert '已勾选' not in ui()
        assert '每个配置独立保存登录资料与书签。' not in ui()
        click_check('DisposableA')
        assert ui('state', '全选可删除项').strip() == 'True|Indeterminate'
        manager = next(w['hwnd'] for w in top_level_windows(process.pid) if w['title'] == '用户配置管理')
        capture_composed(manager).save(run / 'profile-manager.png')
        click_check('DisposableA')
        print('PASS: original accounts menu, independent manager, launch and bulk controls')
        ui('select', 'DisposableA')
        ui('invoke', '重命名')
        time.sleep(.3)
        ui('input', '重命名配置', 'Renamed profile')
        ui('invoke', 'OK')
        wait_for(lambda: 'Renamed profile' in ui())
        assert (data / 'Profiles/DisposableA/settings.json').is_file()
        assert not (data / 'Profiles/Renamed profile').exists()
        print('PASS: rename preserves profile identity and directory')
        ui('select', 'Renamed profile')
        ui('invoke', '设为默认启动')
        wait_for(lambda: json.loads((data / 'startup-profile.json').read_text())['Profile'] == 'DisposableA')
        ui('select', 'Default')
        ui('invoke', '设为默认启动')
        wait_for(lambda: json.loads((data / 'startup-profile.json').read_text())['Profile'] == 'Default')
        ui('toggle', '全选可删除项')
        assert ui('state', '全选可删除项').strip() == 'True|On'
        ui('invoke', '删除所选')
        time.sleep(.3)
        ui('invoke', '&Yes')
        wait_for(lambda: not (data / 'Profiles/DisposableA').exists() and not (data / 'Profiles/DisposableB').exists())
        assert (data / 'Profiles/Default/settings.json').is_file()
        assert (data / 'Profiles/ProfileUi/settings.json').is_file()
        print('PASS: default choice, multi-delete and protected profiles')
        ui('select', 'ProfileUi')
        ui('invoke', '启动此配置')
        wait_for(lambda: len([w for w in top_level_windows(process.pid)
                             if w['title'] == 'Grancypher']) == 2)
        print('PASS: launching the current profile opens another window sharing the running context')
        ui('invoke', '新建')
        time.sleep(.3)
        ui('input', '新建配置', 'Created profile')
        ui('invoke', 'OK')
        def created():
            for path in (data / 'Profiles').glob('*.location.json'):
                if json.loads(path.read_text(encoding='utf-8-sig')).get('DisplayName') == 'Created profile':
                    return path.name.removesuffix('.location.json')
        identity = wait_for(created)
        def spawned():
            for child in psutil.Process(process.pid).children(recursive=True):
                try:
                    args = child.cmdline()
                    if '--profile' in args and identity in args:
                        children.append(child)
                        return child
                except psutil.Error:
                    pass
        child = wait_for(spawned)
        assert json.loads((data / 'startup-profile.json').read_text())['Profile'] == 'Default'
        print('PASS: create launches a separate profile without changing startup default')
        for window in top_level_windows(child.pid): post_close(window['hwnd'])
        for window in top_level_windows(process.pid): post_close(window['hwnd'])
        assert process.wait(timeout=25) == 0
    finally:
        for pid in [p.pid for p in children] + [process.pid]:
            if psutil.pid_exists(pid):
                subprocess.run(['taskkill', '/PID', str(pid), '/T', '/F'], capture_output=True)
        print('Artifacts:', run)


if __name__ == '__main__': main()
