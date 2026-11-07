"""Does the shell catch an extension's very first setIcon after install?

ZeroOmega's symptom: the rail keeps the manifest icon until the user switches
profile, i.e. the write done by the worker at startup was never recorded. The
badge poll only reaches a new extension ~2.5s after load (it waits for the
kernel id), and the worker writes long before that.

The fix this measures: hold the worker at line 0 (Target.setAutoAttach +
Debugger.setBreakpointByUrl), inject the recorder there, then let it run. The
synthetic worker below reports, over plain HTTP, whether the shell's recorder
was already installed at the moment of its first write. It reports to a local
sink instead of being read over CDP on purpose: reading it through the service
worker's WebSocket means racing the worker's lifetime, and the worker is gone
(or never started) by the time the probe attaches -- Runtime.evaluate then just
times out.

Run: python harness/tools/probe_extension_startup_icon.py
"""

from __future__ import annotations

import base64
import json
from http.server import BaseHTTPRequestHandler, HTTPServer
import os
from pathlib import Path
import subprocess
import tempfile
import threading
import time
import urllib.parse

ROOT = Path(__file__).resolve().parents[2]

PNG = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="
)

# The recorder key must match ICON_PREFIX in grancypher/host/extension_badge.cc.
ICON_KEY = "__grancypherIcon:global"

WORKER = """
const report = (event, extra) => {
  try {
    fetch('__SINK__' + encodeURIComponent(JSON.stringify(
        Object.assign({event, seq: ++globalThis.__seq}, extra))),
        {mode: 'no-cors', cache: 'no-store'});
  } catch (error) {}
};
globalThis.__seq = globalThis.__seq || 0;

// Was the shell's recorder already installed at the moment of *this* write?
// The first report is the one that matters: it is the write done when the
// worker is woken by the install, before the badge poll has ever run.
globalThis.__firstWrite = !!globalThis.__grancypherIconPatched;
chrome.action.setIcon({path: {16: 'icon16.png', 32: 'icon32.png'}});
report('write', {patched: globalThis.__firstWrite});

// The recorder's storage write is async, and a worker with no pending work is
// torn down: these timers are what keep it alive long enough for the shell's
// badge poll to attach and read the record back. The last report also tells us
// whether the record landed.
for (const delay of [250, 750, 1500, 3000]) {
  setTimeout(() => {
    chrome.storage.session.get(null).then(stored => {
      report('storage', {delay, keys: Object.keys(stored).sort(),
                         recorded: stored['__KEY__'] || null});
    }, error => report('storage', {delay, error: String(error)}));
  }, delay);
}

// A listener is what makes the kernel start the worker at install at all; the
// top-level code above then runs as part of that same start-up.
chrome.runtime.onInstalled.addListener(() => report('installed'));
""".replace("__KEY__", ICON_KEY)


class Sink:
    """Collects the worker's reports; they arrive as GET query strings."""

    def __init__(self):
        self.events = []
        self.lock = threading.Lock()
        self.start = time.monotonic()
        server = self

        class Handler(BaseHTTPRequestHandler):
            def do_GET(self):
                raw = urllib.parse.parse_qs(self.path.partition("?")[2]).get("e", [""])[0]
                try:
                    event = json.loads(raw)
                except ValueError:
                    event = {"event": "malformed", "raw": raw}
                event["recv_at"] = round(time.monotonic() - server.start, 2)
                with server.lock:
                    server.events.append(event)
                self.send_response(204)
                self.end_headers()

            def log_message(self, *args):
                pass

        self.server = HTTPServer(("127.0.0.1", 0), Handler)
        self.thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        self.thread.start()

    @property
    def url(self):
        return "http://127.0.0.1:{}/?e=".format(self.server.server_address[1])

    def wait_for(self, predicate, description, timeout=90):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            with self.lock:
                matches = [e for e in self.events if predicate(e)]
            if matches:
                return matches
            time.sleep(0.2)
        raise AssertionError("timed out: " + description + "; got " + repr(self.snapshot()))

    def snapshot(self):
        with self.lock:
            return list(self.events)


def check_until(check, timeout=40):
    """Same as wait_for but reports absence instead of raising, so a failed
    run still prints the rest of the measurements."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(0.2)
    return None


def main() -> int:
    sink = Sink()
    work = Path(tempfile.mkdtemp(prefix="grancypher_startup_icon_"))
    extension = work / "extension"
    extension.mkdir()
    (extension / "manifest.json").write_text(json.dumps({
        "manifest_version": 3,
        "name": "Startup Icon",
        "version": "1.0",
        "permissions": ["storage", "tabs"],
        "action": {"default_icon": {"16": "icon16.png", "32": "icon32.png"}},
        "background": {"service_worker": "background.js"},
    }), encoding="utf-8")
    (extension / "icon16.png").write_bytes(PNG)
    (extension / "icon32.png").write_bytes(PNG)
    (extension / "background.js").write_text(
        WORKER.replace("__SINK__", sink.url), encoding="utf-8")

    profile = work / "Grancypher/Profiles/StartupIcon"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "about:blank",
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        "ChromeExtensionsEnabled": True,
        "ExtensionFolders": [str(extension)],
        "WindowWidth": 900,
        "WindowHeight": 700,
    }), encoding="utf-8")

    log = work / "grancypher_host.log"

    def read_log():
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (work / "stderr.log").open("w") as output:
        process = subprocess.Popen(
            [str((ROOT / "harness/out/grancypher_qt.exe").resolve()),
             "--profile", "StartupIcon"],
            cwd=work,
            env=dict(os.environ, LOCALAPPDATA=str(work), GRANCYPHER_DISABLE_GPU="1"),
            stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)

    failed = False
    try:
        write = sink.wait_for(
            lambda e: e.get("event") == "write",
            "worker to run its first setIcon")[0]
        # The recorder is injected while the worker is still held at line 0, so
        # the first write of the first worker run must already see it.
        time.sleep(5)
        print("reports:", json.dumps(sink.snapshot(), ensure_ascii=False), flush=True)
        print("recorder ready at the startup write:", write.get("patched"), flush=True)

        storages = [e for e in sink.snapshot() if e.get("event") == "storage"]
        storage = storages[-1] if storages else {}
        print("worker answered at delays:", [e.get("delay") for e in storages], flush=True)
        print("chrome.storage.session keys:", storage.get("keys"), flush=True)
        print("recorded entry:", json.dumps(storage.get("recorded"), ensure_ascii=False),
              flush=True)

        applied = check_until(
            lambda: "扩展动态图标已应用" in read_log(),
            timeout=15)
        print("rail icon replaced:", bool(applied), flush=True)
        # 记录器必须是**事前**那一路装上的（停在下标处注入）。事后补装的那条日志
        # 出现就说明注入没接住，启动那一笔照样会丢。
        print("recorder injected before the first line:",
              "扩展图标记录器已抢先就位" in read_log(), flush=True)
        print("late patch used:", "扩展图标记录器已就位" in read_log(), flush=True)
        # 关掉「新 target 一出生就按住」这一步不能砸：砸了之后每个新标签页、
        # 每个 browser_ui 弹窗都停在第一行等一个再也不会来的放行。
        print("auto-attach left armed:",
              "解除扩展启动暂停失败" in read_log(), flush=True)

        if not write.get("patched"):
            print("FAIL: the worker's first setIcon happened before the recorder")
            failed = True
        if ICON_KEY not in (storage.get("keys") or []):
            print("FAIL: recorder was installed but the write was not recorded")
            failed = True
        if not applied:
            print("FAIL: the rail never received a dynamic icon")
            failed = True
        if "扩展图标记录器已抢先就位" not in read_log():
            print("FAIL: the recorder was not injected before the worker's first line")
            failed = True
        if "解除扩展启动暂停失败" in read_log():
            print("FAIL: auto-attach was left armed, new targets will be held")
            failed = True
        if failed:
            print("Artifacts:", work)
            return 1
        print("PASS: startup setIcon is recorded and reaches the rail")
        print("Artifacts:", work)
        return 0
    finally:
        subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                       capture_output=True)
        sink.server.shutdown()


if __name__ == "__main__":
    raise SystemExit(main())
