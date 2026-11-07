"""CEF regression: idle/battle DOM churn must not poll game geometry.

Also checks zoom, explicit refit and replacement of a game container. Uses an
isolated profile and a local fixture; prints actual GPU status without assuming
that a configured hardware-acceleration preference has taken effect.
"""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from cdp import CDP, _http_get
import probe_dual_pane_fit as fixture


def main():
    binary = Path(sys.argv[1]).resolve()
    run = Path(tempfile.mkdtemp(prefix='grancypher_battle_layout_'))
    server, port = fixture.start_server(run)
    profile = run / 'Grancypher/Profiles/LayoutProbe'
    profile.mkdir(parents=True)
    adapter_id = ''
    expected_adapter = ''
    if '--adapter' in sys.argv:
        expected_adapter = sys.argv[sys.argv.index('--adapter') + 1]
        rows = subprocess.check_output([str(binary.parent / 'gpu_adapter_probe.exe')],
                                       encoding='utf-8').splitlines()
        adapter_id = next(row.split('|')[0] for row in rows if expected_adapter in row)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': f'https://game.granbluefantasy.jp:{port}/',
        'CheckForUpdatesOnStartup': False, 'RuntimeLogEnabled': True,
        'AutoCropGameContentOnPageLoad': False,
        'WindowWidth': 900, 'WindowHeight': 760,
        'PreferHighPerformanceGpu': '--high-performance' in sys.argv,
        'GraphicsAdapterId': adapter_id,
    }), encoding='utf-8')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env['LOCALAPPDATA'] = str(run)
    if '--gpu-off' in sys.argv:
        env['GRANCYPHER_DISABLE_GPU'] = '1'
    process = subprocess.Popen([str(binary), '--profile', 'LayoutProbe',
        f'--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}',
        '--ignore-certificate-errors', '--no-proxy-server'], cwd=run, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        log = run / 'grancypher_host.log'
        fixture.wait_for(lambda: log.exists() and '主窗格主框架加载完成' in log.read_text(encoding='utf-8'))
        debug = int(re.search(r'调试端口: (\d+)', log.read_text(encoding='utf-8'))[1])
        target = next(t for t in _http_get('/json/list', debug)
                      if 'game.granbluefantasy.jp' in t.get('url', ''))
        with CDP(target['webSocketDebuggerUrl']) as cdp:
            def evaluate(expression):
                result = cdp.send('Runtime.evaluate', {
                    'expression': expression, 'returnByValue': True})
                assert 'exceptionDetails' not in result, result
                return result['result'].get('value')

            time.sleep(1)
            evaluate('''window.geometryReads = 0;
                window.originalRect = Element.prototype.getBoundingClientRect;
                Element.prototype.getBoundingClientRect = function() {
                    ++window.geometryReads; return window.originalRect.call(this);
                };''')
            time.sleep(1.6)
            assert evaluate('geometryReads') == 0, 'Idle geometry polling remains'
            evaluate('''window.churn = setInterval(() => {
                const node = document.createElement('span');
                node.textContent = 'effect';
                document.getElementById('wrapper').append(node); node.remove();
            }, 16);''')
            time.sleep(1.6)
            assert evaluate('geometryReads') == 0, 'Battle DOM churn reads geometry'
            evaluate('clearInterval(churn); document.getElementById("wrapper").style.width = "540px"')
            fixture.wait_for(lambda: evaluate('geometryReads') > 0)
            assert evaluate('__grancypherFitGame()') == 541
            evaluate('document.getElementById("mobage-game-container").style.zoom = "0.8"')
            time.sleep(.5)
            assert abs(evaluate('__grancypherFitGame()') - 433) <= 1
            evaluate('''const old = document.getElementById('mobage-game-container');
                const fresh = old.cloneNode(true); fresh.style.zoom = '1';
                fresh.querySelector('#wrapper').style.width = '420px';
                old.replaceWith(fresh);''')
            time.sleep(.5)
            assert evaluate('__grancypherFitGame()') == 421
            evaluate('__grancypherRefit(true)')
            fixture.wait_for(lambda: '游戏区适配：窗口宽' in log.read_text(encoding='utf-8'))
            time.sleep(.5)
            evaluate('geometryReads = 0')
            time.sleep(1.6)
            assert evaluate('geometryReads') == 0, 'Observers never settle'
            print('PASS: zero idle/churn geometry reads; width, zoom, replacement, refit settle')
        with CDP.connect_browser(debug) as browser:
            gpu = browser.send('SystemInfo.getInfo')['gpu']
            if expected_adapter:
                assert expected_adapter in gpu.get('auxAttributes', {}).get('glRenderer', ''), gpu
            if '--high-performance' in sys.argv and '--gpu-off' not in sys.argv:
                assert 'NVIDIA' in gpu.get('auxAttributes', {}).get('glRenderer', ''), gpu
            print('Actual GPU:', json.dumps({
                'featureStatus': gpu.get('featureStatus'),
                'glRenderer': gpu.get('auxAttributes', {}).get('glRenderer')}, ensure_ascii=False))
        collector = binary.parent / 'graphics_report_probe.exe'
        if collector.exists():
            result = subprocess.run([str(collector), str(debug)],
                capture_output=True, text=True, encoding='utf-8', timeout=12, check=True)
            print('Production collector:', result.stdout.strip())
            assert 'gpu_compositing=' in result.stdout, result.stdout
            if '--gpu-off' in sys.argv:
                assert result.stdout.startswith('WARN|'), result.stdout
            assert int(re.search(r'ticks=(\d+)', result.stdout)[1]) > 0
        fixture.close_window(process.pid)
        assert process.wait(timeout=25) == 0
    finally:
        server.shutdown()
        if process.poll() is None:
            subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
        print('Artifacts:', run)


if __name__ == '__main__':
    main()
