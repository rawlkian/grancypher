"""Real Qt floating-bookmark parity checks in an isolated profile.

Exercises hover, menu-held expansion, owner resizing, docking, scaled width,
drop events and topmost flags through the opt-in integration self-test.
"""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

from probe_popup_window import wait_for, top_level_windows, post_close

ROOT = Path(__file__).resolve().parents[2]


def main():
    binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else (
        ROOT / 'harness/out/grancypher_qt_floating.exe')
    run = Path(tempfile.mkdtemp(prefix='grancypher_float_parity_'))
    profile = run / 'Grancypher/Profiles/FloatParity'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': 'data:text/html,<title>floating parity fixture</title>',
        'BookmarkBarMode': 'Floating', 'BookmarkFloatDisplay': 'Icons',
        'BookmarkFloatSide': 'Left', 'BookmarkFloatDocked': True,
        'WindowWidth': 900, 'WindowHeight': 700, 'WindowX': 300, 'WindowY': 70,
        'CheckForUpdatesOnStartup': False, 'RuntimeLogEnabled': True,
    }), encoding='utf-8')
    (profile / 'bookmarks.json').write_text('[]', encoding='utf-8')
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_FLOAT_SELFTEST='1')
    env.pop('GRANCYPHER_FLOAT_EXPANDED', None)
    env.pop('GRANCYPHER_OPEN_BOOKMARK_MANAGER', None)
    with (run / 'stderr.log').open('w') as output:
        process = subprocess.Popen([str(binary), '--profile', 'FloatParity'],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            def result():
                if process.poll() is not None:
                    raise RuntimeError(f'Host exited: {process.returncode}')
                log = run / 'grancypher_host.log'
                text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
                return text if '[float-test] checks=' in text and '主框架加载完成' in text else None
            log = wait_for(result, timeout=40)
            for line in log.splitlines():
                if '[float-test]' in line:
                    print(line)
            summary = re.search(r'\[float-test\] checks=(\d+) failures=(\d+)', log)
            assert summary and int(summary[1]) >= 18 and int(summary[2]) == 0
            # Integration checks must leave the isolated user's settings intact.
            saved = json.loads((profile / 'settings.json').read_text(encoding='utf-8-sig'))
            assert saved.get('BookmarkFloatDisplay', 'Icons') == 'Icons'
        finally:
            for window in top_level_windows(process.pid):
                post_close(window['hwnd'])
            try:
                code = process.wait(timeout=20)
                assert code == 0, code
            except subprocess.TimeoutExpired:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
                raise
            print('Artifacts:', run)
    print('PASS: floating bookmarks match the tested legacy behaviors')


if __name__ == '__main__':
    main()
