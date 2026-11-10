"""Verify native extension grants, live enable/disable, and embedded store links."""
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time
from probe_extension_window_model import CDP, close_window, evaluate, evaluate_json, wait_for

ROOT = Path(__file__).resolve().parents[2]

def main():
    binary = Path(os.environ.get("GRANCYPHER_TEST_BINARY", str(ROOT / "harness/out/grancypher_qt.exe")))
    work = Path(tempfile.mkdtemp(prefix="grancypher_native_permissions_"))
    profile = work / "Grancypher/Profiles/Permissions"
    profile.mkdir(parents=True)
    extension = work / "PermissionProbe"
    extension.mkdir()
    (extension / "manifest.json").write_text(json.dumps({
        "manifest_version": 3, "name": "Permission Probe", "version": "1.0",
        "permissions": ["userScripts", "scripting"], "host_permissions": ["<all_urls>"]
    }), encoding="utf-8")
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "about:blank", "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True, "ExtensionFolders": [str(extension)]
    }), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(work), GRANCYPHER_OPEN_EXTENSION_MANAGER="1")
    with (work / 'stderr.log').open('w') as output:
        process = subprocess.Popen([str(binary), '--profile', 'Permissions'], cwd=work,
            env=env, stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            def log():
                path = work / 'grancypher_host.log'
                return path.read_text(encoding='utf-8', errors='replace') if path.exists() else ''
            port = int(wait_for(lambda: (re.findall(r'调试端口: (\d+)', log()) or [''])[-1]))
            with CDP.connect_browser(port) as cdp:
                def manager_target():
                    return next((t for t in cdp.send('Target.getTargets').get('targetInfos', [])
                        if t.get('url', '').startswith('chrome://extensions')), None)
                target = wait_for(manager_target)
                session = cdp.send('Target.attachToTarget', {'targetId': target['targetId'], 'flatten': True})['sessionId']
                def info():
                    value = evaluate(cdp, session,
                        "new Promise(r=>chrome.developerPrivate.getExtensionsInfo({},x=>r(JSON.stringify(x.find(e=>e.name==='Permission Probe')||null))))")
                    return json.loads(value) if isinstance(value, str) else None
                item = wait_for(info)
                extension_id = item['id']
                evaluate(cdp, session, "location.href='chrome://extensions/?id=" + extension_id + "'")
                wait_for(lambda: evaluate(cdp, session,
                    "!!document.querySelector('extensions-manager')?.shadowRoot?.querySelector('extensions-toolbar')?.shadowRoot?.querySelector('#grancypherChromeStore')"))
                toolbar = "document.querySelector('extensions-manager').shadowRoot.querySelector('extensions-toolbar').shadowRoot"
                assert evaluate(cdp, session, toolbar + ".querySelector('#grancypherChromeStore').getBoundingClientRect().height > 0"), 'store toolbar hidden'
                assert evaluate(cdp, session, toolbar + ".querySelector('cr-toolbar').querySelector('[data-grancypher-logo]').naturalWidth > 0"), 'brand logo missing'
                sidebar = "document.querySelector('extensions-manager').shadowRoot.querySelector('extensions-sidebar').shadowRoot"
                assert evaluate(cdp, session, "getComputedStyle(" + sidebar + ".querySelector('#moreExtensions')).display === 'none'"), 'store promo visible'
                root = "document.querySelector('extensions-manager').shadowRoot.querySelector('extensions-detail-view').shadowRoot"
                wait_for(lambda: evaluate(cdp, session, root + ".querySelector('#allow-user-scripts') !== null"))
                wait_for(lambda: info().get('pinnedToToolbar') is True, what='sidebar pin reflected by native backend')
                wait_for(lambda: evaluate(cdp, session, root + '.__grancypherPinListener === true'), what='native pin bridge ready')
                pin = root + ".querySelector('#pin-to-toolbar').shadowRoot.querySelector('cr-toggle')"
                evaluate(cdp, session, pin + '.click()')
                wait_for(lambda: 'extension:' + extension_id in json.loads((profile/'settings.json').read_text(encoding='utf-8')).get('HiddenTools', []), what='native unpin hides sidebar icon')
                wait_for(lambda: info().get('pinnedToToolbar') is False)
                evaluate(cdp, session, pin + '.click()')
                wait_for(lambda: 'extension:' + extension_id not in json.loads((profile/'settings.json').read_text(encoding='utf-8')).get('HiddenTools', []), what='native pin restores sidebar icon')
                wait_for(lambda: info().get('pinnedToToolbar') is True)
                evaluate(cdp, session, root + ".querySelector('#allow-user-scripts').shadowRoot.querySelector('cr-toggle').click()")
                wait_for(lambda: info().get('userScriptsAccess', {}).get('isActive'))
                file_before = info().get('fileAccess', {}).get('isActive')
                evaluate(cdp, session, root + ".querySelector('#allow-on-file-urls').shadowRoot.querySelector('cr-toggle').click()")
                wait_for(lambda: info().get('fileAccess', {}).get('isActive') != file_before)
                # The native API applies immediately; sidebar settings follow the registry.
                evaluate(cdp, session, "chrome.management.setEnabled('" + extension_id + "', false)")
                wait_for(lambda: info().get('state') == 'DISABLED')
                wait_for(lambda: str(extension).replace('\\','/') in [f.replace('\\','/') for f in json.loads((profile/'settings.json').read_text(encoding='utf-8')).get('DisabledExtensionFolders',[])])
                evaluate(cdp, session, "chrome.management.setEnabled('" + extension_id + "', true)")
                wait_for(lambda: info().get('state') == 'ENABLED')
                wait_for(lambda: str(extension).replace('\\','/') not in [f.replace('\\','/') for f in json.loads((profile/'settings.json').read_text(encoding='utf-8')).get('DisabledExtensionFolders',[])])
                evaluate(cdp, session, "document.querySelector('extensions-manager').shadowRoot.querySelector('extensions-toolbar').shadowRoot.querySelector('#grancypherChromeStore').click()")
                wait_for(lambda: '（宿主窗口）' in log())
            print('PASS: bidirectional pin sync, user scripts and file URL grants, live enable/disable, store opens in shell window')
        finally:
            if process.poll() is None: close_window(process.pid)
            try: assert process.wait(timeout=20) == 0
            finally:
                if process.poll() is None: subprocess.run(['taskkill','/PID',str(process.pid),'/T','/F'],capture_output=True)
    print('Artifacts:', work)

if __name__ == '__main__': main()
