"""Regression: the current-page shim must exist in kernel-created extension pages.

Kernel-created extension pages (side panels opened through the extension API,
windows a caller makes itself) never go through the shell's CreateAuxBrowser, so
they carry no extra_info and used to miss the renderer document-start shim. The
badge poll then injected it about one second later; by then the page had already
asked chrome.tabs.query({active,currentWindow}) and cached its own tab as the
"current page". Tarou caches that answer as obTabId, attaches its debugger to
the side panel instead of the game tab, and never receives battle frames again.

This probe creates a throwaway MV3 extension, opens an extension page in a new
kernel window from its service worker, and has that page record, at page start
and just before its mount query, whether the sentinel was set and which tab ids
the query returned. A pass means the sentinel is already defined before the
page's own JS runs and the query resolves to the web tab.

(chrome.sidePanel.open itself needs a real user gesture, so the side panel path
cannot be driven from a probe; its window is the same class of kernel-created
extension page.)

Usage: python harness/tools/probe_sidepanel_shim_document_start.py
"""

from __future__ import annotations

import json
import os
import re
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent.parent
sys.path.insert(0, str(HERE))

from cdp import CDP, _http_get  # noqa: E402

EXE = ROOT / "harness" / "out" / "grancypher_qt.exe"
PROFILE = "PanelShim"

MANIFEST = {
    "manifest_version": 3,
    "name": "PanelShimProbe",
    "version": "1.0",
    "permissions": ["sidePanel", "tabs"],
    "background": {"service_worker": "background.js"},
    "side_panel": {"default_path": "panel.html"},
}

PANEL_JS = r"""
(() => {
  const rec = {
    atStart: String(globalThis.__grancypherExtUiShimmed),
    tries: String(globalThis.__grancypherExtUiShimTries),
    // The badge poll also wraps chrome.sidePanel.open in every target it
    // reaches; the document-start shim never touches it. Seeing this hook
    // before our first line means the poll won the race, not the fix.
    polled: typeof globalThis.__grancypherSidePanelRequests !== 'undefined',
    t0: performance.now(),
  };
  setTimeout(async () => {
    rec.atQuery = String(globalThis.__grancypherExtUiShimmed);
    rec.t = performance.now();
    try {
      const self = await chrome.tabs.getCurrent();
      rec.self = self ? self.id : null;
      const list = await chrome.tabs.query({active: true, currentWindow: true});
      rec.ids = list.map(t => t.id);
      rec.urls = list.map(t => String(t.url || ''));
    } catch (e) { rec.error = String(e && e.message || e); }
    document.title = 'done';
    document.body.textContent = 'RESULT:' + JSON.stringify(rec);
  }, 200);
})();
"""

PANEL_HTML = """<!doctype html><meta charset="utf-8"><title>PanelShim</title>
<script src="panel.js"></script><body></body>"""


def wait_for(fn, timeout=20.0, interval=0.1):
    deadline = time.time() + timeout
    while time.time() < deadline:
        value = fn()
        if value:
            return value
        time.sleep(interval)
    raise AssertionError("timeout")


def find_port(log: Path, proc: subprocess.Popen) -> int:
    def probe():
        if proc.poll() is not None:
            raise AssertionError("host crashed: %#x" % proc.returncode)
        if not log.exists():
            return None
        ports = re.findall(r"调试端口: (\d+)", log.read_text(encoding="utf-8", errors="replace"))
        if not ports:
            return None
        try:
            _http_get("/json/list", int(ports[-1]))
            return int(ports[-1])
        except Exception:
            return None

    return wait_for(probe)


def main() -> int:
    run = Path(tempfile.mkdtemp(prefix="grancypher_panelshim_"))
    ext = run / "Extension"
    ext.mkdir()
    (ext / "manifest.json").write_text(json.dumps(MANIFEST), encoding="utf-8")
    (ext / "background.js").write_text("", encoding="utf-8")
    (ext / "panel.html").write_text(PANEL_HTML, encoding="utf-8")
    (ext / "panel.js").write_text(PANEL_JS, encoding="utf-8")
    profile = run / "Grancypher" / "Profiles" / PROFILE
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "about:blank",
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        "ExtensionFolders": [str(ext)],
    }), encoding="utf-8")

    env = {k: v for k, v in os.environ.items() if not k.startswith("GRANCYPHER_")}
    env.update(LOCALAPPDATA=str(run))
    proc = subprocess.Popen(
        [str(EXE), "--profile", PROFILE], cwd=run, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        port = find_port(run / "grancypher_host.log", proc)
        print("port", port)

        def sw_target():
            targets = _http_get("/json/list", port)
            for target in targets:
                if target.get("type") != "service_worker":
                    continue
                if "chrome-extension://" not in target.get("url", ""):
                    continue
                try:
                    with CDP(target["webSocketDebuggerUrl"]) as cdp:
                        res = cdp.send("Runtime.evaluate", {
                            "expression": "chrome.runtime.getManifest().name",
                            "returnByValue": True}, timeout=5)
                    if res.get("result", {}).get("value") == "PanelShimProbe":
                        return target
                except Exception:
                    continue
            return None

        sw = wait_for(sw_target, timeout=30)
        ext_id = sw["url"].split("://")[1].split("/")[0]
        print("extension", ext_id)

        with CDP(sw["webSocketDebuggerUrl"]) as cdp:
            res = cdp.send("Runtime.evaluate", {
                "expression": r"""
(async () => {
  const tabs = await chrome.tabs.query({});
  const web = tabs.find(t => !String(t.url || '').startsWith('chrome-extension://'));
  if (!web) return 'NO-WEB-TAB ' + JSON.stringify(tabs.map(t => t.url));
  try {
    await chrome.windows.create({url: chrome.runtime.getURL('panel.html'),
                                type: 'popup', width: 360, height: 800});
    return 'opened tab=' + web.id;
  } catch (e) { return 'THROW ' + String(e && e.message || e); }
})()
""", "returnByValue": True, "awaitPromise": True}, timeout=30)
            open_result = res.get("result", {}).get("value")
        print("windows.create:", open_result)

        def panel_target():
            targets = _http_get("/json/list", port)
            return next((t for t in targets
                         if t.get("type") == "page"
                         and any(u in t.get("url", "") for u in ("panel.html",))), None)

        panel = wait_for(panel_target, timeout=20)
        print("panel", panel["url"])

        text = None

        def read_panel(target_page):
            nonlocal text
            with CDP(target_page["webSocketDebuggerUrl"]) as cdp:
                res = cdp.send("Runtime.evaluate", {
                    "expression": "document.body && document.body.textContent",
                    "returnByValue": True}, timeout=10)
                text = res.get("result", {}).get("value")
            return text and text.startswith("RESULT:")

        wait_for(lambda: read_panel(panel), timeout=15)
        print("page:", text)

        rec = json.loads(text[len("RESULT:"):])
        web_id = int(open_result.split("tab=")[-1]) if "opened" in open_result else None
        failures = []
        if rec.get("atStart") in (None, "undefined"):
            failures.append("sentinel was not installed before the panel's own JS")
        if rec.get("polled"):
            failures.append("badge poll injected the shim first; document-start path missed")
        if rec.get("error"):
            failures.append("panel query threw: %s" % rec["error"])
        if web_id is not None and web_id not in (rec.get("ids") or []):
            failures.append("query did not resolve to the web tab (ids=%s, self=%s)"
                            % (rec.get("ids"), rec.get("self")))
        if rec.get("self") in (rec.get("ids") or []):
            failures.append("query still returned the panel's own tab")

        if failures:
            print("FAIL: " + "; ".join(failures))
            return 1
        print("PASS: shim present at page start; query resolved to the web tab")
        return 0
    finally:
        if proc.poll() is None:
            subprocess.run(["taskkill", "/PID", str(proc.pid), "/T", "/F"],
                           capture_output=True)
        print("artifacts:", run)


if __name__ == "__main__":
    raise SystemExit(main())