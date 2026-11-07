"""用户机器上「允许用户脚本」已经是开的，横幅为什么还在？

量到的两份事实互相冲突：

  * 用户真实 profile 的 `Secure Preferences` 里，篡改猴那条
    `extensions.settings[dhdgff…].user_scripts_enabled` **已经是 true**
    （2026-11-02 读的原文）；
  * 但弹窗顶部那一行「请启用“允许用户脚本”扩展设置」还在，而 TM 的判据是
    `available: () => !!chrome.userScripts`，它自己每分钟重问一次、一问到就把
    这条横幅删掉（`li.all({..., deleted:true})`）。

两种解释都能自圆其说，得分开验：

  A. **持久化的开关没生效**——这一版内核（或这条装载路径）不认已经落盘的
     `user_scripts_enabled`，后台里 `chrome.userScripts` 至今是 undefined；
  B. **开关生效了，横幅是残留**——TM 那条提示是 `chrome.storage.local` 里的
     一条 hint（timeout 24 小时），只有 `GA()` 问到可用时才删；如果它这一轮
     没跑到那一步，页面上就会一直挂着一条已经不成立的提示。

这个探针把用户 profile 里**只读一份**（不动原目录）：`Secure Preferences` +
`Preferences` + `Extensions/<id>` + `Local Extension Settings/<id>` + `Local State`
+ `Local Storage`，改一个 `settings.json`（HomeUrl 换成 http 的真游戏域名，
host-resolver-rules 指到本地），然后照实读三样东西：

  1. `developerPrivate` 报的 `userScriptsAccess.isActive`（开关的真实状态）；
  2. 后台里 `typeof chrome.userScripts`（**有没有**绑上来——A 和 B 的分水岭）；
  3. 弹窗菜单里那一行在不在，以及 TM 自己那条 hint 在 `chrome.storage.local`
     里的时间戳（B 的证据）。

不断言横幅消失：这一轮的目的就是看它为什么不消失。

用法：
    python harness/tools/probe_userscripts_persisted_profile.py
        [--from <Profiles/Default 目录>] [--binary p]
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from http.server import ThreadingHTTPServer

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from cdp import CDP  # noqa: E402
from probe_dual_pane_fit import close_window, enable_dpi_awareness  # noqa: E402
from probe_tampermonkey_popup_current_page import (  # noqa: E402
    GAME_HOST,
    Page,
    evaluate,
    extension_id,
    menu,
    wait_port,
)

DEFAULT_SOURCE = Path("C:/Users/taki/AppData/Local/Grancypher/Profiles/Default")
TM_ID = "dhdgffkkebhmkfjojejmpbldmpobfkfo"
BANNER = "允许用户脚本"

# 后台里一次问清三件事：API 在不在、注册了几条、TM 那条 developer_mode 提示
# 是什么时候写进 storage 的（hint 的 value 就是它的创建时间戳）。
ASK_SW = """
new Promise(resolve => {
  const out = {api: typeof chrome.userScripts};
  const prefs = chrome.storage.local.get('preferences');
  const hints = chrome.storage.local.get('misc.global_hints.items');
  const scripts = chrome.userScripts
      ? chrome.userScripts.getScripts() : Promise.resolve([]);
  Promise.all([prefs, hints, scripts]).then(([p, h, list]) => {
    out.mode = String((p.preferences || {}).runtime_content_mode);
    out.count = list.length;
    const items = (h['misc.global_hints.items'] || {}).value || {};
    out.hint_developer_mode = items.developer_mode || null;
    resolve(JSON.stringify(out));
  }).catch(e => resolve(JSON.stringify({error: String(e)})));
})
"""


def attach_first(cdp, predicate, what, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for target in cdp.send("Target.getTargets").get("targetInfos", []):
            if predicate(target):
                session = cdp.send("Target.attachToTarget", {
                    "targetId": target["targetId"], "flatten": True})["sessionId"]
                return session, target.get("url", "")
        time.sleep(0.3)
    raise TimeoutError(f"没等到 {what}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--from", dest="source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--profile-name", default="TMReal")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    src_chrome = args.source / "Default"
    assert (src_chrome / "Secure Preferences").exists(), src_chrome
    enable_dpi_awareness()

    run = Path(tempfile.mkdtemp(prefix="grancypher_tm_real_profile_"))
    profile = run / f"Grancypher/Profiles/{args.profile_name}"
    (profile / "Default").mkdir(parents=True)
    # 只读一份：原目录一个字节都不改。
    for name in ["Secure Preferences", "Preferences", "Local Storage"]:
        item = src_chrome / name
        if item.is_dir():
            shutil.copytree(item, profile / "Default" / name)
        elif item.exists():
            shutil.copy2(item, profile / "Default" / name)
    for sub in ["Extensions", "Local Extension Settings"]:
        source = src_chrome / sub / TM_ID
        if source.is_dir():
            target = profile / "Default" / sub
            target.mkdir(parents=True, exist_ok=True)
            shutil.copytree(source, target / TM_ID)
    # user-data-dir 就是 Profiles/<name>（`Local State` 在它根上），照这个层级摆。
    if (args.source / "Local State").exists():
        shutil.copy2(args.source / "Local State", profile / "Local State")
    settings_path = args.source / "settings.json"
    settings = json.loads(settings_path.read_text(encoding="utf-8")) \
        if settings_path.exists() else {}
    # 域名是真的、服务器是本地的：TM 的 `@match` 只认 game.granbluefantasy.jp，
    # 而 https 我们起不来（本地是 http 桩），所以 HomeUrl 换成 http。
    settings.update({
        "HomeUrl": f"http://{GAME_HOST}/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
    })
    settings.pop("ExtensionFolders", None)  # 这一轮只测商店装载那一路
    (profile / "settings.json").write_text(
        json.dumps(settings, ensure_ascii=False), encoding="utf-8")
    print("复制自:", src_chrome, "| 运行目录:", run)

    server = ThreadingHTTPServer(("127.0.0.1", 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    log = run / "grancypher_host.log"
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_DISABLE_GPU="1",
               GRANCYPHER_OPEN_EXT_POPUP="1",
               GRANCYPHER_OPEN_EXTENSION_MANAGER="details")
    stderr = (run / "stderr.log").open("w", encoding="utf-8")
    process = subprocess.Popen(
        [str(args.binary), "--profile", args.profile_name,
         f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1:{server.server_port}",
         "--no-proxy-server"],
        cwd=run, env=env, stdout=stderr, stderr=stderr,
        creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        def text():
            if process.poll() is not None:
                raise RuntimeError(
                    f"host exited 0x{process.returncode & 0xffffffff:08x}")
            return log.read_text(encoding="utf-8", errors="replace") \
                if log.exists() else ""

        port = wait_port(text)
        print("调试端口:", port)
        with CDP.connect_browser(port) as cdp:
            manager, _ = attach_first(
                cdp, lambda t: t.get("url", "").startswith("chrome://extensions"),
                "chrome://extensions 管理页")
            time.sleep(3)
            raw = evaluate(cdp, manager, (
                "new Promise(r=>chrome.developerPrivate.getExtensionsInfo({},"
                "x=>r(JSON.stringify(x.find(e=>e.id==='" + TM_ID + "')||null))))"))
            item = json.loads(raw) if isinstance(raw, str) else None
            assert item, "内核里没有篡改猴这条记录——这一份复制没被认成商店装载"
            print("developerPrivate: state =", item.get("state"),
                  "isActive =", (item.get("userScriptsAccess") or {}).get("isActive"),
                  "| path 尾 =", str(item.get("path"))[-40:])

            worker, worker_url = attach_first(
                cdp, lambda t: t.get("type") == "service_worker"
                and t.get("url", "").startswith(f"chrome-extension://{TM_ID}/"),
                "TM service worker")
            cdp.send("Runtime.enable", session_id=worker)
            state = json.loads(evaluate(cdp, worker, ASK_SW) or "{}")
            print("后台一次问清:", state, "|", worker_url[:60])

            popup, popup_url = attach_first(
                cdp, lambda t: t.get("type") == "page"
                and "/action.html" in t.get("url", ""), "TM action.html")
            time.sleep(6)
            first = menu(cdp, popup)
            print("菜单:", first.replace("\n", " | ")[:300])
            print("横幅在不在:", BANNER in first,
                  "| 权限那一行在不在:", "没有访问此页面" in first)

            # 一致性判据：开关报 true 就必须真的绑上；报 false 就必须没有。
            active = bool((item.get("userScriptsAccess") or {}).get("isActive"))
            bound = state.get("api") == "object"
            assert active == bound, (
                f"开关状态和绑定不一致：isActive={active} 但 chrome.userScripts={state.get('api')}")
            print("结论：",
                  "开关已经是开的，API 也确实绑上了——那一行是 TM 自己的残留提示"
                  if (active and bound and BANNER in first) else
                  "开关是开的、API 也在、横幅也不在：这一份复制没有复现用户看到的那一行"
                  if (active and bound) else
                  "开关报的是关：用户机器上那条 user_scripts_enabled 没被这份内核认下来"
                  if not active else
                  "开关开着但 API 没绑上：这一版内核不认已经落盘的开关")
        print("Artifacts:", run)
    finally:
        stderr.close()
        server.shutdown()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=20)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                               capture_output=True)


if __name__ == "__main__":
    main()
