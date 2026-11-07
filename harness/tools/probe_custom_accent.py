"""Shell-styled color picker, apply/cancel and saved custom accent."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

from probe_profiles_ui import DRIVER
from probe_dual_pane_fit import wait_for
from probe_popup_window import top_level_windows, post_close
from probe_sidebar_bookmarks import capture_composed


def main():
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_custom_accent_'))
    profile = run / 'Grancypher/Profiles/Accent'
    profile.mkdir(parents=True)
    settings = profile / 'settings.json'
    settings.write_text(json.dumps({'HomeUrl': 'data:text/html,custom-accent',
        'CheckForUpdatesOnStartup': False, 'AccentColor': '#88AEE0',
        'SurfaceMode': 'Acrylic', 'ColorMode': 'Dark',
        'WindowWidth': 900, 'WindowHeight': 700}), encoding='utf-8')
    driver = DRIVER.replace('[string]$Value)', '[string]$Value,[string]$Scope)')
    driver = driver.replace("if($Mode -eq 'list') {", '''
if($Scope) {
 $container=$all | Where-Object {$_.Current.Name -eq $Scope -and ($_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Window -or $_.Current.ControlType -eq [System.Windows.Automation.ControlType]::Pane)} | Select-Object -First 1
 if(-not $container) {throw ('Missing window: '+$Scope)}
 $all=@($container)
 foreach($element in $container.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)) {$all+=,$element}
}
if($Mode -eq 'hex') {
 foreach($element in $all) {
  if($element.Current.ControlType -ne [System.Windows.Automation.ControlType]::Edit) {continue}
  try {$pattern=$element.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern)} catch {continue}
  if($pattern.Current.Value -match '^#[0-9a-fA-F]{6}$') {
   $pattern.SetValue($Value)
   exit
  }
 }
 throw 'HTML color input not found'
}
if($Mode -eq 'list') {''')
    script = run / 'accent-ui.ps1'
    script.write_text(driver, encoding='utf-8-sig')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env.update(LOCALAPPDATA=str(run), GRANCYPHER_SETTINGS_PAGE='外观')
    process = subprocess.Popen([str(binary), '--profile', 'Accent'], cwd=run, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW)
    def ui(mode, name='', value='', scope='设置'):
        result = subprocess.run(['powershell', '-NoProfile', '-ExecutionPolicy', 'Bypass',
            '-File', str(script), '-AppPid', str(process.pid), '-Mode', mode,
            '-Name', name, '-Value', value, '-Scope', scope], capture_output=True,
            encoding='utf-8', errors='replace', timeout=20)
        assert result.returncode == 0, result.stdout + result.stderr
        time.sleep(.15)
        return result.stdout
    def choose(value, accept=True):
        ui('invoke', '自定义强调色')
        wait_for(lambda: any(w['title'] == '自定义强调色' for w in top_level_windows(process.pid)))
        ui('hex', value=value, scope='自定义强调色')
        picker = next(w['hwnd'] for w in top_level_windows(process.pid) if w['title'] == '自定义强调色')
        capture_composed(picker).save(run / ('picker-' + value.removeprefix('#') + '.png'))
        ui('invoke', 'OK' if accept else '取消', scope='自定义强调色')
        wait_for(lambda: not any(w['title'] == '自定义强调色' for w in top_level_windows(process.pid)))
    def saved(): return json.loads(settings.read_text(encoding='utf-8'))['AccentColor'].lower()
    try:
        wait_for(lambda: any(w['title'] == '设置' for w in top_level_windows(process.pid)))
        controls = ui('list')
        assert '自定义强调色' in controls, controls
        choose('#de4a81', False)
        ui('invoke', '应用')
        assert saved() == '#88aee0'
        settings_hwnd = next(w['hwnd'] for w in top_level_windows(process.pid) if w['title'] == '设置')
        before_preview = capture_composed(settings_hwnd).convert('RGB')
        choose('#18c7b2')
        preview_image = capture_composed(settings_hwnd).convert('RGB')
        preview_image.save(run / 'before-apply-preview.png')
        from PIL import ImageChops
        footer = (0, max(0, preview_image.height - 90), preview_image.width, preview_image.height)
        assert ImageChops.difference(before_preview.crop(footer), preview_image.crop(footer)).getbbox(), 'Accent preview did not update the settings footer before Apply'
        assert saved() == '#88aee0', 'Color selection must wait for Apply'
        ui('invoke', '应用')
        wait_for(lambda: saved() == '#18c7b2')
        dialog = next(w['hwnd'] for w in top_level_windows(process.pid) if w['title'] == '设置')
        capture_composed(dialog).save(run / 'custom-accent.png')
        choose('#d24188')
        ui('invoke', '取消')
        wait_for(lambda: not any(w['title'] == '设置' for w in top_level_windows(process.pid)))
        assert saved() == '#18c7b2'
        print('PASS: rainbow swatch, HTML selection, picker cancel, Apply and settings cancel preserve saved custom color')
        for window in top_level_windows(process.pid): post_close(window['hwnd'])
        assert process.wait(timeout=25) == 0
    finally:
        if process.poll() is None:
            subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
        print('Artifacts:', run)


if __name__ == '__main__': main()
