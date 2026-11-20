"""Capture an already running CEF battle without navigating or clicking.

Usage: python harness/tools/capture_battle_performance.py [--pid PID | --port PORT]
Requires psutil for automatic discovery. Trace data stays in the output directory.
Browser presentation feedback measures compositor output, not physical display scans.
"""

from __future__ import annotations

import argparse
import base64
from collections import defaultdict
import json
import math
from pathlib import Path
import tempfile
import time
from urllib.parse import urlsplit
import urllib.request

from cdp import CDP


def read_targets(port):
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open(f"http://127.0.0.1:{port}/json/list", timeout=1) as response:
        return json.load(response)


def discover(pid=None):
    import psutil

    endpoints = []
    for process in psutil.process_iter(["pid", "name", "exe", "cmdline"]):
        try:
            if pid is not None and process.pid != pid:
                continue
            info = process.info
            name = (info["name"] or "").lower()
            if name not in ("grancypher.exe", "grancypher_qt.exe", "chrome.exe"):
                continue
            if any(arg.startswith("--type=") for arg in info["cmdline"] or []):
                continue
            if not (Path(info["exe"]).parent / "libcef.dll").is_file():
                continue
            for connection in process.net_connections(kind="tcp"):
                if connection.status != psutil.CONN_LISTEN:
                    continue
                if connection.laddr.ip not in ("127.0.0.1", "::1"):
                    continue
                port = connection.laddr.port
                try:
                    targets = read_targets(port)
                except (OSError, ValueError):
                    continue
                endpoints.append((process.pid, port, targets))
        except (psutil.Error, OSError, TypeError):
            continue
    return endpoints


def game_pages(targets):
    return [target for target in targets
            if target.get("type") == "page"
            and urlsplit(target.get("url", "")).hostname in
            ("game.granbluefantasy.jp", "gbf.game.mbga.jp")]


def stats(values):
    ordered = sorted(values)
    if not ordered:
        return {"samples": 0}
    return {"samples": len(ordered),
            "median_ms": round(ordered[len(ordered) // 2], 3),
            "p95_ms": round(ordered[math.ceil(len(ordered) * .95) - 1], 3),
            "p99_ms": round(ordered[math.ceil(len(ordered) * .99) - 1], 3),
            "max_ms": round(ordered[-1], 3),
            "over_16_7ms": sum(value > 16.7 for value in ordered),
            "over_33_3ms": sum(value > 33.3 for value in ordered),
            "over_50ms": sum(value > 50 for value in ordered)}


def summarize(events):
    names = {}
    presentation = defaultdict(set)
    durations = defaultdict(list)
    for event in events:
        key = (event.get("pid"), event.get("tid"))
        name = event.get("name", "")
        if name == "thread_name":
            names[key] = event.get("args", {}).get("name", "")
        if name == "Display::FrameDisplayed":
            presentation[key].add(event["ts"])
        if event.get("ph") == "X" and "dur" in event:
            durations[(key, name)].append(event["dur"] / 1000)
    output = {"presentation_feedback": [], "renderer_events": []}
    for key, stamps in presentation.items():
        ordered = sorted(stamps)
        output["presentation_feedback"].append({
            "pid": key[0], "tid": key[1],
            **stats([(b - a) / 1000 for a, b in zip(ordered, ordered[1:])])})
    selected = {"RunTask", "ThreadControllerImpl::RunTask", "FireAnimationFrame",
                "FunctionCall", "Layout", "UpdateLayoutTree", "Paint",
                "MinorGC", "MajorGC", "V8.GCScavenger", "V8.GCCompactor"}
    for (key, name), values in durations.items():
        if names.get(key) != "CrRendererMain" or name not in selected:
            continue
        output["renderer_events"].append({
            "pid": key[0], "tid": key[1], "event": name, **stats(values)})
    return output


def evaluate(page, expression):
    result = page.send("Runtime.evaluate", {
        "expression": expression, "returnByValue": True})
    if "exceptionDetails" in result:
        raise RuntimeError("Cannot read page state")
    return result["result"].get("value")


def metrics(page):
    return {item["name"]: item["value"]
            for item in page.send("Performance.getMetrics")["metrics"]}


def capture(port, targets, seconds, output):
    pages = game_pages(targets)
    if len(pages) != 1:
        raise RuntimeError(f"Expected one game page, found {len(pages)}. Use single-pane mode.")
    state_expression = """({visible:document.visibilityState,
      viewport:[innerWidth,innerHeight],dpr:devicePixelRatio,
      battle:/^#raid/.test(location.hash),
      canvas:Array.from(document.querySelectorAll('canvas')).map(c=>[c.width,c.height])})"""
    with CDP(pages[0]["webSocketDebuggerUrl"]) as page, CDP.connect_browser(port) as browser:
        state = evaluate(page, state_expression)
        if state["visible"] != "visible" or not state["battle"]:
            raise RuntimeError("The visible game page must be in a battle before capture.")
        version = browser.send("Browser.getVersion")["product"]
        gpu = browser.send("SystemInfo.getInfo")["gpu"]
        page.send("Performance.enable")
        browser.send("Tracing.start", {"transferMode": "ReturnAsStream", "traceConfig": {
            "recordMode": "recordAsMuchAsPossible", "includedCategories": [
                "toplevel", "devtools.timeline", "v8", "blink.user_timing", "viz",
                "benchmark", "disabled-by-default-display.framedisplayed"]}})
        print(f"Capturing {seconds:g} seconds. Keep the battle visible.", flush=True)
        try:
            before = metrics(page)
            time.sleep(seconds)
            after = metrics(page)
        finally:
            browser.send("Tracing.end")
        # A dedicated connection receives tracingComplete; page commands use another socket.
        while True:
            message = json.loads(browser._recv_text())
            if message.get("method") == "Tracing.tracingComplete":
                completion = message["params"]
                break
        final_state = evaluate(page, state_expression)
        page.send("Performance.disable")
        stream = completion["stream"]
        try:
            with (output / "trace.json").open("wb") as handle:
                while True:
                    chunk = browser.send("IO.read", {"handle": stream, "size": 262144})
                    data = chunk["data"]
                    handle.write(base64.b64decode(data) if chunk.get("base64Encoded")
                                 else data.encode("utf-8"))
                    if chunk.get("eof"):
                        break
        finally:
            browser.send("IO.close", {"handle": stream})
    events = json.loads((output / "trace.json").read_bytes())["traceEvents"]
    result = {"browser": version, "seconds": seconds, "before": state,
              "after": final_state, "trace_data_loss": completion.get("dataLossOccurred", False),
              "renderer": gpu.get("auxAttributes", {}).get("glRenderer"),
              "gpu_features": gpu.get("featureStatus"),
              "metric_elapsed_seconds": after.get("Timestamp", 0) - before.get("Timestamp", 0),
              "performance_delta_seconds": {name: after[name] - before[name]
                  for name in ("TaskDuration", "ScriptDuration", "LayoutDuration", "RecalcStyleDuration")
                  if name in before and name in after},
              **summarize(events)}
    (output / "summary.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result, indent=2), flush=True)
    print(f"Saved: {output}", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--pid", type=int)
    group.add_argument("--port", type=int)
    parser.add_argument("--seconds", type=float, default=20)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if not 1 <= args.seconds <= 60:
        parser.error("--seconds must be between 1 and 60")
    endpoints = [(None, args.port, read_targets(args.port))] if args.port else discover(args.pid)
    candidates = [entry for entry in endpoints if game_pages(entry[2])]
    if len(candidates) != 1:
        parser.error(f"Found {len(candidates)} running CEF game instances; open one or specify --pid/--port")
    output = args.output or Path(tempfile.mkdtemp(prefix="grancypher_battle_trace_"))
    output.mkdir(parents=True, exist_ok=True)
    try:
        capture(candidates[0][1], candidates[0][2], args.seconds, output)
    except (RuntimeError, OSError) as error:
        parser.exit(1, f"Capture failed: {error}\n")


if __name__ == "__main__":
    main()
