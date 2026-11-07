"""Extract and verify a portable ZIP, then launch it outside its own directory.

The machine's developer Qt/compiler paths are absent from the child PATH.
All configuration must land under the extracted package's Data directory.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import zipfile

import psutil

from cdp import _http_get
from probe_popup_window import wait_for, top_level_windows, post_close


def digest(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()


def main():
    archive = Path(sys.argv[1]).resolve()
    sidecar = Path(str(archive) + '.sha256')
    assert digest(archive) == sidecar.read_text(encoding='ascii').split()[0]
    run = Path(tempfile.mkdtemp(prefix='grancypher_portable_'))
    extracted = run / '解压验证'
    with zipfile.ZipFile(archive) as zip:
        names = zip.namelist()
        assert not any('/Data/' in name or name.lower().endswith(('.log', '.dmp', '.pdb', '.obj')) for name in names)
        assert not any(Path(name).name in ('settings.json', 'bookmarks.json') for name in names)
        zip.extractall(extracted)
    packages = [p for p in extracted.iterdir() if p.is_dir()]
    assert len(packages) == 1
    package = packages[0]
    count = 0
    for line in (package / 'SHA256SUMS.txt').read_text(encoding='utf-8-sig').splitlines():
        expected, relative = line.split('  ', 1)
        assert digest(package / relative.replace('\\', '/')) == expected, relative
        count += 1
    assert (package / 'portable.flag').is_file()
    assert (package / 'qt.conf').is_file()
    print(f'PASS: archive and {count} packaged files verified; no user profiles included')
    data = package / 'Data/Grancypher'
    profile = data / 'Profiles/PortableSmoke'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': 'data:text/html,<title>portable-smoke</title>Portable OK',
        'CheckForUpdatesOnStartup': False, 'RuntimeLogEnabled': True,
    }), encoding='utf-8')
    (profile / 'bookmarks.json').write_text('[]', encoding='utf-8')
    sentinel = run / 'original-appdata'
    sentinel.mkdir()
    working = run / 'unrelated-working-directory'
    working.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith(('GRANCYPHER_', 'QT_'))}
    env['LOCALAPPDATA'] = str(sentinel)
    system_root = env.get('SystemRoot') or env['SYSTEMROOT']
    env['PATH'] = str(Path(system_root) / 'System32') + os.pathsep + system_root
    with (run / 'stderr.log').open('w') as output:
        process = subprocess.Popen([str(package / 'Grancypher.exe'), '--profile', 'PortableSmoke'],
            cwd=working, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            def loaded():
                if process.poll() is not None:
                    raise RuntimeError(f'Portable host exited early: {process.returncode}')
                log = package / 'grancypher_host.log'
                text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
                return text if '主框架加载完成' in text else None
            log = wait_for(loaded, timeout=60)
            assert str(profile) in log, 'CEF profile is not inside the portable package'
            port = int(re.search(r'调试端口: (\d+)', log)[1])
            pages = _http_get('/json/list', port)
            assert any(p.get('url', '').startswith('data:text/html,') for p in pages)
            assert not (sentinel / 'Grancypher').exists(), 'Original AppData was used'
            assert (data / 'CrashReports').is_dir()
            assert not (working / 'grancypher_host.log').exists(), 'Working-directory isolation failed'
            required = {'qt6core.dll', 'qt6gui.dll', 'qt6widgets.dll', 'qt6network.dll',
                        'libcef.dll', 'chrome_elf.dll', 'qwindows.dll', 'libstdc++-6.dll'}
            modules = {Path(m.path).name.lower(): Path(m.path) for m in psutil.Process(process.pid).memory_maps()}
            for name in required:
                assert name in modules, name
                assert modules[name].is_relative_to(package), (name, modules[name])
            print('PASS: direct EXE launch, packaged runtime DLLs, isolated Data and CEF page rendering')
        finally:
            for window in top_level_windows(process.pid):
                post_close(window['hwnd'])
            try:
                code = process.wait(timeout=25)
                assert code == 0, code
            except subprocess.TimeoutExpired:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'], capture_output=True)
                raise
            print('Smoke-test artifacts:', run)
    print('PASS: extracted portable package exits cleanly')


if __name__ == '__main__':
    main()
