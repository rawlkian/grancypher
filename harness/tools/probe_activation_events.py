"""Exercise event-driven instance activation and new windows in an isolated profile."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
from cdp import _http_get
from probe_popup_window import wait_for, top_level_windows, post_close

binary = Path(sys.argv[1]).resolve()
run = Path(tempfile.mkdtemp(prefix='grancypher_activation_events_'))
profile = run / 'Grancypher/Profiles/Activation'
profile.mkdir(parents=True)
(profile / 'settings.json').write_text(json.dumps({
    'HomeUrl': 'data:text/html,<title>activation-fixture</title>activation',
    'CheckForUpdatesOnStartup': False, 'RuntimeLogEnabled': True,
}), encoding='utf-8')
env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
env['LOCALAPPDATA'] = str(run)
args = [str(binary), '--profile', 'Activation']
process = subprocess.Popen(args, cwd=run, env=env, stdout=subprocess.DEVNULL,
                           stderr=subprocess.DEVNULL, creationflags=subprocess.CREATE_NO_WINDOW)
try:
    log = run / 'grancypher_host.log'
    wait_for(lambda: log.exists() and '主框架加载完成' in log.read_text(encoding='utf-8'))
    port = int(re.search(r'调试端口: (\d+)', log.read_text(encoding='utf-8'))[1])
    for count in (2, 3):
        launch_args = args if count == 2 else args + ['--new-window']
        result = subprocess.run(launch_args, cwd=run, env=env,
                                capture_output=True, timeout=15)
        assert result.returncode == 0, result.returncode
        wait_for(lambda: len([t for t in _http_get('/json/list', port)
                             if 'activation-fixture' in t.get('url', '')]) == count)
    assert subprocess.run(args + ['--activate'], cwd=run, env=env,
                          capture_output=True, timeout=15).returncode == 0
    wait_for(lambda: '收到激活请求' in log.read_text(encoding='utf-8'))
    for window in top_level_windows(process.pid): post_close(window['hwnd'])
    assert process.wait(timeout=25) == 0
    print('PASS: event-driven activation and repeated new-window requests; clean shutdown')
finally:
    if process.poll() is None:
        subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
    print('Artifacts:', run)
