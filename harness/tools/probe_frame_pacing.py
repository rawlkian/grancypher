"""Compare renderer animation callback intervals with a fixed canvas workload."""

import argparse
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile
from urllib.parse import quote

import psutil

from cdp import CDP, _http_get
from probe_dual_pane_fit import close_window, wait_for


PAGE = """<!doctype html><title>Frame pacing probe</title>
<canvas width="640" height="360" style="width:640px;height:360px"></canvas>
<script>
const context = document.querySelector('canvas').getContext('2d');
const intervals = [];
let start, previous;
function frame(now) {
  start ??= now;
  if (previous !== undefined && now - start > 1500) {
    intervals.push(now - previous);
  }
  previous = now;
  context.fillStyle = '#161923';
  context.fillRect(0, 0, 640, 360);
  for (let i = 0; i < 240; ++i) {
    context.fillStyle = i % 2 ? '#445eaa' : '#dd7341';
    context.fillRect((i * 19 + now * .08) % 620, i * 13 % 340, 20, 20);
  }
  if (now - start < 9500) requestAnimationFrame(frame);
  else window.frameIntervals = intervals;
}
window.startFrameProbe = () => requestAnimationFrame(frame);
</script>"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('binary', type=Path)
    parser.add_argument('--adapter', help='substring of a DXGI adapter name')
    parser.add_argument('--split', action='store_true')
    parser.add_argument('--timing', action='store_true')
    parser.add_argument('--win32', action='store_true', help='use the Win32 host')
    args = parser.parse_args()
    if args.win32 and (args.adapter or args.split or args.timing):
        parser.error('the Win32 control run supports the default single-pane configuration')
    binary = args.binary.resolve()
    adapter_id = ''
    if args.adapter:
        adapters = subprocess.check_output(
            [str(binary.parent / 'gpu_adapter_probe.exe')], encoding='utf-8')
        adapter_id = next(row.split('|', 1)[0] for row in adapters.splitlines()
                          if args.adapter in row)

    run = Path(tempfile.mkdtemp(prefix='grancypher_frame_pacing_'))
    profile = run / 'Grancypher/Profiles/Default'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': 'data:text/html,' + quote(PAGE),
        'CheckForUpdatesOnStartup': False,
        'RuntimeLogEnabled': args.timing,
        'WindowWidth': 1500 if args.split else 900,
        'WindowHeight': 650,
        'StartInSplitView': args.split,
        'AutoCropGameContentOnPageLoad': False,
        'DeveloperMode': bool(adapter_id),
        'GraphicsAdapterId': adapter_id,
    }), encoding='utf-8')
    env = {k: v for k, v in os.environ.items() if not k.startswith('GRANCYPHER_')}
    env['LOCALAPPDATA'] = str(run)
    process = subprocess.Popen([str(binary)], cwd=run, env=env)
    try:
        def targets():
            assert process.poll() is None, f'Browser exited with {process.returncode}'
            for listener in psutil.Process(process.pid).net_connections(kind='tcp'):
                if listener.status != psutil.CONN_LISTEN:
                    continue
                port = listener.laddr.port
                try:
                    pages = [target for target in _http_get('/json/list', port)
                             if target.get('title') == 'Frame pacing probe']
                except (OSError, ValueError):
                    continue
                if len(pages) == (2 if args.split else 1):
                    return port, pages
            return None

        port, pages = wait_for(targets)
        with CDP.connect_browser(port) as browser:
            gpu = browser.send('SystemInfo.getInfo')['gpu']
            renderer = gpu['auxAttributes']['glRenderer']
            if args.adapter:
                assert args.adapter in renderer, renderer
        for page in pages:
            with CDP(page['webSocketDebuggerUrl']) as cdp:
                cdp.send('Runtime.evaluate', {'expression': 'startFrameProbe()'})
        for page in pages:
            with CDP(page['webSocketDebuggerUrl']) as cdp:
                def intervals():
                    result = cdp.send('Runtime.evaluate', {
                        'expression': 'window.frameIntervals', 'returnByValue': True})
                    return result['result'].get('value')

                values = sorted(wait_for(intervals, timeout=20))
                median = values[len(values) // 2]
                print(json.dumps({
                    'renderer': renderer,
                    'panes': len(pages),
                    'samples': len(values),
                    'median_ms': round(median, 2),
                    'p95_ms': round(values[math.ceil(len(values) * .95) - 1], 2),
                    'p99_ms': round(values[math.ceil(len(values) * .99) - 1], 2),
                    'max_ms': round(values[-1], 2),
                    'over_1_5x_median': sum(value > median * 1.5 for value in values),
                }, ensure_ascii=False))
        close_window(process.pid, 'GrancypherShellWindow' if args.win32 else 'Qt')
        assert process.wait(timeout=25) == 0
    finally:
        if process.poll() is None:
            subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'],
                           capture_output=True)
        print('Artifacts:', run)


if __name__ == '__main__':
    main()
