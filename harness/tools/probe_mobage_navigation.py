"""Isolated CEF Mobage navigation regression; synthetic tokens, no payments.

HTTPS documents are fulfilled through CDP, never fetched from Mobage. DNS for
the test origin is disabled as an additional guard. Test the real resource
handler in both the main page and a popup, including POST and HTTP redirects.
"""
import base64
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from cdp import CDP, _http_get
from probe_popup_window import wait_for, top_level_windows, post_close

ROOT = Path(__file__).resolve().parents[2]
QUERY = '?id_token=synthetic%2Btoken%2F%3D&state=a+b'
ORIGIN = 'https://www.mbga.jp/'
GAME = 'https://game.granbluefantasy.jp/'
DOCUMENT = b"<title>fixture</title><script>window.fedCmAtStartup = typeof window.IdentityCredential === 'function'</script>"


class Fixture(CDP):
    def __init__(self, url):
        super().__init__(url)
        self.requests = []

    def send(self, method, params=None, **_):
        self._next_id += 1
        wanted = self._next_id
        self._send_text(json.dumps({'id': wanted, 'method': method,
                                   'params': params or {}}))
        while True:
            message = json.loads(self._recv_text())
            if message.get('method') == 'Fetch.requestPaused':
                args = message['params']
                request = args['request']
                self.requests.append(request)
                gateway = '/_connect_session_gateway?' in request['url']
                headers = ([{'name': 'Location', 'value':
                             'http://www.mbga.jp/_coin_buy' + QUERY}]
                           if gateway else [{'name': 'Content-Type',
                                             'value': 'text/html'}])
                self._next_id += 1
                self._send_text(json.dumps({'id': self._next_id,
                    'method': 'Fetch.fulfillRequest', 'params': {
                        'requestId': args['requestId'],
                        'responseCode': 307 if gateway else 200,
                        'responseHeaders': headers,
                        'body': base64.b64encode(DOCUMENT).decode()}}))
            if message.get('id') == wanted:
                if 'error' in message:
                    raise RuntimeError(message['error'])
                return message.get('result', {})

    def evaluate(self, expression):
        result = self.send('Runtime.evaluate', {'expression': expression,
                                              'userGesture': True,
                                              'returnByValue': True})
        assert 'exceptionDetails' not in result, result
        return result.get('result', {}).get('value')

    def enable(self):
        self.send('Fetch.enable', {'patterns': [
            {'urlPattern': origin + '*', 'resourceType': 'Document'}
            for origin in (ORIGIN, GAME)]})

    def landed(self, path):
        return self.evaluate('location.href') == ORIGIN + path + QUERY


def main():
    binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else (
        ROOT / 'harness/out/grancypher_qt.exe')
    run = Path(tempfile.mkdtemp(prefix='grancypher_mobage_'))
    profile = run / 'Grancypher/Profiles/MobageProbe'
    profile.mkdir(parents=True)
    (profile / 'settings.json').write_text(json.dumps({
        'HomeUrl': 'data:text/html,<title>mobage-probe</title>fixture',
        'CheckForUpdatesOnStartup': False, 'RuntimeLogEnabled': True,
        'AutoCropGameContentOnPageLoad': False}), encoding='utf-8')
    with (run / 'stderr.log').open('w') as output:
        process = subprocess.Popen([str(binary), '--profile', 'MobageProbe',
            '--host-resolver-rules=MAP www.mbga.jp ~NOTFOUND, MAP game.granbluefantasy.jp ~NOTFOUND'], cwd=run,
            env=dict(os.environ, LOCALAPPDATA=str(run)), stdout=output,
            stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            log = run / 'grancypher_host.log'
            def port_ready():
                text = log.read_text(encoding='utf-8', errors='replace') if log.exists() else ''
                match = re.search(r'调试端口: (\d+)', text)
                return int(match[1]) if match and '主框架加载完成' in text else None
            port = wait_for(port_ready)
            pages = lambda: [p for p in _http_get('/json/list', port) if p['type'] == 'page']
            home = pages()[0]
            with Fixture(home['webSocketDebuggerUrl']) as channel:
                channel.enable()
                channel.send('Page.navigate', {'url': GAME})
                wait_for(lambda: channel.evaluate("document.title === 'fixture' && location.href === " + repr(GAME)))
                assert channel.evaluate('window.fedCmAtStartup') is False, 'GBF still sees FedCM'
                channel.evaluate("""
                    window.addEventListener('message', event => {
                        if (event.origin === 'https://www.mbga.jp' && event.source === window.loginPopup)
                            window.loginResult = event.data;
                    });
                    window.loginPopup = window.open('about:blank', 'authorize_consent_window',
                                                    'width=520,height=420');
                    void 0;
                """)
                popup = wait_for(lambda: next((p for p in pages() if p['id'] != home['id']), None))
                with Fixture(popup['webSocketDebuggerUrl']) as child:
                    assert child.evaluate('!!window.opener'), 'opener lost'
                    for target in (child, channel):
                        if target is child:
                            target.enable()
                        else:
                            assert child.evaluate('window.fedCmAtStartup') is True, 'FedCM changed outside GBF'
                            # The provider's confirmation page sends its result and closes itself.
                            child.evaluate("""
                                const button = document.createElement('button');
                                button.addEventListener('click', () => {
                                    window.opener.postMessage('synthetic-login-complete',
                                                              'https://game.granbluefantasy.jp');
                                    window.close();
                                });
                                document.body.append(button);
                            """)
                            # Evaluate asynchronously so the CDP call can return before the target closes.
                            child.evaluate("setTimeout(() => document.querySelector('button').click(), 0)")
                            wait_for(lambda: channel.evaluate(
                                "window.loginPopup.closed && window.loginResult === 'synthetic-login-complete'"))
                        target.send('Page.navigate', {'url': 'http://www.mbga.jp/_connect_session_gateway' + QUERY})
                        wait_for(lambda: target.landed('_coin_buy'))
                        wait_for(lambda: target.evaluate("document.readyState === 'complete'"))
                        assert any(request['url'] == ORIGIN + '_connect_session_gateway' + QUERY
                                   for request in target.requests)
                        # Start the POST from a neutral fixture. Chromium's
                        # mixed-form warning precedes network interception for
                        # HTTPS forms explicitly targeting an HTTP action.
                        target.send('Page.navigate', {'url': 'data:text/html,<title>post-fixture</title><body>POST</body>'})
                        wait_for(lambda: target.evaluate("document.title === 'post-fixture' && document.readyState === 'complete'"))
                        target.evaluate("document.body.innerHTML = '<form method=post action=\"http://www.mbga.jp/_connect_login" + QUERY + "\"><input name=probe value=synthetic></form>'; document.forms[0].submit()")
                        try:
                            wait_for(lambda: target.landed('_connect_login'), timeout=10)
                        except Exception:
                            print('POST diagnostic:', target.requests,
                                  target.evaluate('location.href'),
                                  target.evaluate('document.body.innerText'))
                            raise
                        request = target.requests[-1]
                        assert request['method'] == 'POST', request
                        assert request.get('postData') == 'probe=synthetic', request
            print('PASS: main/popup HTTP upgrade, signed query, redirect chain, POST body and cross-origin login callback on close')
        finally:
            for window in top_level_windows(process.pid):
                post_close(window['hwnd'])
            try:
                process.wait(timeout=15)
            except subprocess.TimeoutExpired:
                subprocess.run(['taskkill', '/PID', str(process.pid), '/T', '/F'],
                               capture_output=True)
            print('Isolated run:', run)


if __name__ == '__main__':
    main()
