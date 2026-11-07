"""Spike: can we patch an extension's service worker before its first line runs?

Round 2. Round 1 established that browser-level Target.setAutoAttach
{waitForDebuggerOnStart, flatten} does hold the worker before its top-level
script runs -- but at that instant the extension bindings are not installed
yet, so `chrome.action` cannot be hooked there.

This round tries the DevTools mechanism that fires later: a
Debugger.setInstrumentationBreakpoint on "beforeScriptExecution", which stops
between "context + bindings ready" and "first user statement".

Run: python harness/tools/probe_sw_pause.py
"""

from __future__ import annotations

import base64
import json
import os
from pathlib import Path
import re
import socket
import subprocess
import tempfile
import time

from cdp import CDP

ROOT = Path(__file__).resolve().parents[2]

PNG = base64.b64decode(
    "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mP8z8BQDwAEhQGAhKmMIQAAAABJRU5ErkJggg=="
)

# Distinct from the shell's own __grancypherIconPatched marker, so a hook the
# shell installs later cannot be mistaken for ours.
HOOK = """(() => {
  const action = chrome.action;
  if (!action || !action.setIcon) return 'no-action-api';
  globalThis.__probeHookHits = 0;
  const original = action.setIcon.bind(action);
  action.setIcon = (details, ...rest) => {
    globalThis.__probeHookHits += 1;
    globalThis.__probeHookLast = JSON.stringify(details && details.path ? details.path : details);
    return original(details, ...rest);
  };
  return 'hooked';
})()"""

EVENTS: list = []


def call(client: CDP, method: str, params: dict | None = None,
         session: str | None = None, timeout: float = 20.0):
    client._next_id += 1
    message_id = client._next_id
    message = {"id": message_id, "method": method, "params": params or {}}
    if session:
        message["sessionId"] = session
    client._send_text(json.dumps(message))
    deadline = time.monotonic() + timeout
    client._sock.settimeout(0.5)
    while time.monotonic() < deadline:
        try:
            incoming = json.loads(client._recv_text())
        except socket.timeout:
            continue
        EVENTS.append(incoming)
        if incoming.get("id") != message_id:
            continue
        if "error" in incoming:
            raise RuntimeError("{} failed: {}".format(method, incoming["error"]))
        return incoming.get("result", {})
    raise RuntimeError("{} timed out".format(method))


def pump_for(client: CDP, predicate, timeout: float, label: str):
    """Keep reading frames until an event matches, else None."""
    deadline = time.monotonic() + timeout
    client._sock.settimeout(0.5)
    while time.monotonic() < deadline:
        for event in EVENTS:
            if predicate(event):
                return event
        try:
            EVENTS.append(json.loads(client._recv_text()))
        except socket.timeout:
            continue
    print("!! timed out waiting for " + label, flush=True)
    return None


def evaluate(client: CDP, session: str, expression: str, quiet: bool = False):
    result = call(client, "Runtime.evaluate", {
        "expression": expression, "returnByValue": True, "awaitPromise": True,
    }, session=session)
    if "exceptionDetails" in result:
        if quiet:
            return "<<error: " + result["exceptionDetails"]["exception"].get(
                "description", "?").split("\n")[0] + ">>"
        raise AssertionError(result)
    return result.get("result", {}).get("value")


def main() -> int:
    work = Path(tempfile.mkdtemp(prefix="grancypher_sw_pause_"))
    extension = work / "extension"
    extension.mkdir()
    (extension / "manifest.json").write_text(json.dumps({
        "manifest_version": 3,
        "name": "Startup Icon",
        "version": "1.0",
        "permissions": ["storage"],
        "action": {"default_icon": {"16": "icon16.png", "32": "icon32.png"}},
        "background": {"service_worker": "background.js"},
    }), encoding="utf-8")
    (extension / "icon16.png").write_bytes(PNG)
    (extension / "icon32.png").write_bytes(PNG)
    # A setIcon call in the worker's top-level script -- the earliest possible
    # write. ZeroOmega's resetAll() lands in this window today.
    (extension / "background.js").write_text("""
globalThis.__startupRan = false;
chrome.action.setIcon({path: {16: 'icon16.png', 32: 'icon32.png'}});
globalThis.__startupRan = true;
""", encoding="utf-8")

    profile = work / "Grancypher/Profiles/SwPause"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": "about:blank",
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        "ChromeExtensionsEnabled": True,
        "ExtensionFolders": [],
        "WindowWidth": 900,
        "WindowHeight": 700,
    }), encoding="utf-8")

    log = work / "grancypher_host.log"
    with (work / "stderr.log").open("w") as output:
        process = subprocess.Popen(
            [str((ROOT / "harness/out/grancypher_qt.exe").resolve()),
             "--profile", "SwPause"],
            cwd=work, env=dict(os.environ, LOCALAPPDATA=str(work),
                               GRANCYPHER_DISABLE_GPU="1"),
            stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)

    failures = []
    try:
        deadline = time.monotonic() + 40
        port = 0
        while time.monotonic() < deadline and not port:
            if log.exists():
                found = re.findall(
                    r"调试端口: (\d+)",
                    log.read_text(encoding="utf-8", errors="replace"))
                if found:
                    port = int(found[-1])
            time.sleep(0.2)
        assert port, "no debug port in log"
        print("debug port:", port, flush=True)

        with CDP.connect_browser(port) as client:
            client.send("Target.setAutoAttach", {
                "autoAttach": True, "waitForDebuggerOnStart": True,
                "flatten": True})
            extension_id = client.send(
                "Extensions.loadUnpacked", {"path": str(extension)})["id"]
            print("loaded", extension_id, flush=True)

            attached = pump_for(
                client,
                lambda e: e.get("params", {}).get("targetInfo", {}).get("type")
                == "service_worker"
                and e.get("method") == "Target.attachedToTarget",
                30, "attachedToTarget(service_worker)")
            if not attached:
                print("!! events seen:", [e.get("method") for e in EVENTS],
                      flush=True)
                raise AssertionError("worker never auto-attached")
            session = attached["params"]["sessionId"]
            print("1. attached, waitingForDebugger =",
                  attached["params"].get("waitingForDebugger"), flush=True)

            # Arm a real breakpoint on the worker script's first line, then let
            # the worker proceed to it. An instrumentation breakpoint stops in a
            # frame with no scope to evaluate in (Runtime.evaluate hangs), so the
            # hook has to land on a line breakpoint instead.
            script_url = "chrome-extension://{}/background.js".format(extension_id)
            call(client, "Debugger.enable", session=session)
            breakpoint_id = call(
                client, "Debugger.setBreakpointByUrl",
                {"url": script_url, "lineNumber": 0},
                session=session)["breakpointId"]
            print("2. breakpoint", breakpoint_id, "at", script_url, flush=True)
            call(client, "Runtime.runIfWaitingForDebugger", session=session)

            paused = pump_for(
                client,
                lambda e: e.get("method") == "Debugger.paused"
                and e.get("params", {}).get("reason") in ("Breakpoint", "other"),
                15, "Debugger.paused(breakpoint)")
            if not paused:
                print("!! events seen:", [e.get("method") for e in EVENTS],
                      flush=True)
                failures.append("first-line breakpoint never fired")
            else:
                params = paused["params"]
                frames = params.get("callFrames", [])
                frame_id = frames[0]["callFrameId"] if frames else None
                print("3. paused reason:", params.get("reason"),
                      "| frames:", [(f.get("url"), f.get("lineNumber"))
                                    for f in frames], flush=True)

                def at_frame(expression, timeout=6.0):
                    """evaluateOnCallFrame is the only evaluate that can answer
                    while the isolate is suspended."""
                    result = call(client, "Debugger.evaluateOnCallFrame", {
                        "callFrameId": frame_id, "expression": expression,
                        "returnByValue": True, "includeCommandLineAPI": True},
                        session=session, timeout=timeout)
                    if "exceptionDetails" in result:
                        return "<<error>> " + str(result["exceptionDetails"])[:160]
                    return result.get("result", {}).get("value")

                print("   __startupRan at breakpoint:",
                      at_frame("String(globalThis.__startupRan)"), flush=True)
                print("   typeof chrome at breakpoint:",
                      at_frame("typeof chrome"), flush=True)
                print("4. hook install:", at_frame(HOOK), flush=True)
                call(client, "Debugger.resume", session=session)

            deadline = time.monotonic() + 10
            hits = 0
            while time.monotonic() < deadline:
                hits = evaluate(client, session,
                                "globalThis.__probeHookHits || 0") or 0
                if hits:
                    break
                time.sleep(0.2)
            print("5. hook hits:", hits, "last:",
                  evaluate(client, session, "globalThis.__probeHookLast"),
                  flush=True)
            print("6. __startupRan:",
                  evaluate(client, session,
                           "globalThis.__startupRan === true"), flush=True)
            if not hits:
                failures.append("hook missed the worker's startup setIcon")
    except Exception as exc:
        failures.append("probe raised: " + repr(exc))
    finally:
        subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                       capture_output=True)
    print("Artifacts:", work, flush=True)
    if failures:
        print("FAIL:", *failures, sep="\n  - ", flush=True)
        return 1
    print("PASS: worker is patchable before its first line runs", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
