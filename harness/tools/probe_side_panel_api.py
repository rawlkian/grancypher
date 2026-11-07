"""Verify native sidePanel.open reaches the shell without toggling it closed."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile
import time
import urllib.request

from cdp import CDP
from probe_bookmark_bar import find_window
from probe_extension_surfaces import find_panel
from probe_dual_pane_fit import enable_dpi_awareness
from probe_sidebar_bookmarks import capture_composed

ROOT = Path(__file__).resolve().parents[2]


def wait_for(check, description, timeout=35):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(.2)
    raise AssertionError("Timed out: " + description)


def evaluate(client, expression, gesture=False):
    result = client.send("Runtime.evaluate", {
        "expression": expression, "returnByValue": True,
        "awaitPromise": True, "userGesture": gesture,
    })
    assert "exceptionDetails" not in result, result
    return result.get("result", {}).get("value")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--split", action="store_true")
    parser.add_argument("--missing-panel-registration", action="store_true")
    parser.add_argument("--game-content", action="store_true")
    args = parser.parse_args()
    enable_dpi_awareness()
    work = Path(tempfile.mkdtemp(prefix="grancypher_sidepanel_api_"))
    server = None
    switches = []
    home = "about:blank"
    if args.game_content:
        from probe_dual_pane_fit import start_server
        os.environ["PATH"] += r";C:\Users\taki\.qoder-cn\bin\git\usr\bin"
        server, port = start_server(work)
        home = f"https://game.granbluefantasy.jp:{port}/"
        switches = [f"--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1:{port}",
                    "--ignore-certificate-errors", "--no-proxy-server"]
    extension = work / "extension"
    extension.mkdir()
    manifest = {
        "manifest_version": 3, "name": "API Panel", "version": "1.0",
        "permissions": ["sidePanel", "tabs", "contextMenus"],
        "background": {"service_worker": "background.js"},
        "side_panel": {"default_path": "panel.html"},
    }
    if args.missing_panel_registration:
        manifest.pop("side_panel")
    (extension / "manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
    (extension / "background.js").write_text("""
chrome.runtime.onInstalled.addListener(() => chrome.contextMenus.create({
  id: 'open-panel', title: 'Open sidebar', contexts: ['all']
}));
chrome.contextMenus.onClicked.addListener((info, tab) => {
  if (info.menuItemId === 'open-panel') chrome.sidePanel.open({tabId: tab.id});
});
chrome.runtime.onMessage.addListener((message, sender, respond) => {
  chrome.sidePanel.open({tabId: message.tabId}).then(
    () => respond({ok:true}), error => respond({error:String(error)}));
  return true;
});
""", encoding="utf-8")
    (extension / "caller.html").write_text(
        '<!doctype html><button id="open">Open panel</button><script src="caller.js"></script>',
        encoding="utf-8")
    (extension / "caller.js").write_text("""
document.querySelector('button').onclick = () => {
  window.result = null;
  chrome.runtime.sendMessage({tabId:Number(location.search.slice(1))})
    .then(result => window.result = result);
};
""", encoding="utf-8")
    (extension / "panel.html").write_text(
        '<!doctype html><html style="color-scheme:dark"><body>API panel</body></html>',
        encoding="utf-8")
    profile = work / "Grancypher/Profiles/SidePanelAPI"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": home, "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": args.game_content,
        "RuntimeLogEnabled": True, "ChromeExtensionsEnabled": True,
        "ExtensionFolders": [str(extension)], "WindowWidth": 900,
        "WindowHeight": 780,
        "StartInSplitView": args.split,
    }), encoding="utf-8")
    with (work / "stderr.log").open("w") as output:
        process = subprocess.Popen(
            [str(args.binary.resolve()), "--profile", "SidePanelAPI", *switches],
            cwd=work, env=dict(os.environ, LOCALAPPDATA=str(work),
                              GRANCYPHER_DISABLE_GPU="1"),
            stdout=output, stderr=output, creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            log = work / "grancypher_host.log"
            def read_log():
                return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
            port = int(wait_for(lambda: (re.findall(r"调试端口: (\d+)", read_log()) or [""])[-1], "debug port"))
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            def targets():
                with opener.open(f"http://127.0.0.1:{port}/json/list", timeout=10) as response:
                    return json.load(response)
            worker = wait_for(lambda: next((t for t in targets() if t["type"] == "service_worker"
                and t["url"].endswith("/background.js")), None), "worker")
            with CDP(worker["webSocketDebuggerUrl"]) as client:
                wait_for(lambda: evaluate(client, "!!globalThis.__grancypherSidePanelRequests"), "side panel bridge")
                if args.game_content:
                    wait_for(lambda: "游戏区适配：" in read_log(), "game canvas measurement")
                    time.sleep(1)
                tab = evaluate(client, "chrome.tabs.query({active:true}).then(t=>t[0].id)")
                # Exercise runtime-only, tab-specific paths, rather than the guessed URL.
                if not args.missing_panel_registration:
                    evaluate(client, f"chrome.sidePanel.setOptions({{tabId:{tab},path:'panel.html?runtime-path',enabled:true}}).then(()=>true)")
                expected_path = "panel.html" if args.missing_panel_registration else "panel.html?runtime-path"
                assert not find_window(process.pid, "API Panel")
                denied = evaluate(client, f"chrome.sidePanel.open({{tabId:{tab}}}).then(()=>false,()=>true)")
                assert denied, "Native user gesture validation was bypassed"
                time.sleep(1.3)
                assert not find_window(process.pid, "API Panel"), "Rejected open showed a panel"
                # A real input event supplies the extension user gesture; CDP's
                # userGesture flag alone does not do so for service workers.
                evaluate(client, f"chrome.tabs.create({{url:chrome.runtime.getURL('caller.html?{tab}')}}).then(()=>true)")
                caller = wait_for(lambda: next((t for t in targets() if "caller.html?" in t["url"]), None), "caller page")
                caller_client = CDP(caller["webSocketDebuggerUrl"])
                wait_for(lambda: evaluate(caller_client, "!!document.querySelector('button')"), "caller button")
                def click_open():
                    point = json.loads(evaluate(caller_client, "JSON.stringify((()=>{const r=document.querySelector('button').getBoundingClientRect();return {x:r.x+r.width/2,y:r.y+r.height/2}})())"))
                    caller_client.send("Input.dispatchMouseEvent", {"type":"mousePressed", "button":"left", "clickCount":1, **point})
                    caller_client.send("Input.dispatchMouseEvent", {"type":"mouseReleased", "button":"left", "clickCount":1, **point})
                    result = wait_for(lambda: evaluate(caller_client, "window.result"), "native API response")
                    assert result.get("ok"), result
                games = [t for t in targets() if t["type"] == "page" and t["url"] == home]
                game_widths = {t["id"]: evaluate(CDP(t["webSocketDebuggerUrl"]), "innerWidth") for t in games}
                click_open()
                hwnd = wait_for(lambda: find_panel(process.pid, "API Panel"), "visible embedded API panel")
                wait_for(lambda: any(t["url"].endswith(expected_path) for t in targets()), "runtime path")
                for target in games:
                    width = evaluate(CDP(target["webSocketDebuggerUrl"]), "innerWidth")
                    assert width >= game_widths[target["id"]] - 2, (width, game_widths)
                    if args.game_content:
                        assert width >= 480, width
                print("Game widths preserved:", game_widths, flush=True)
                click_open()
                time.sleep(2)
                assert find_panel(process.pid, "API Panel") == hwnd, "Repeated open toggled or recreated the panel"
                assert not find_window(process.pid, "API Panel"), "API opened a floating window"
                capture_composed(find_window(process.pid, "Grancypher")).save(work / "side-panel-api.png")
                print("PASS: native gesture rejection, runtime tab path, visible open, idempotent reopen")
                print("Artifacts:", work)
        finally:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"], capture_output=True)
            if server:
                server.shutdown()


if __name__ == "__main__":
    main()
