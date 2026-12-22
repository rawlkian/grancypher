"""「允许用户脚本」到底挡了什么，打开之后 TM 走不走得通。

篡改猴弹窗顶部那一行「请启用“允许用户脚本”扩展设置」不是装饰。TM 后台里的判据是
`available: () => { try { return !!chrome.userScripts } catch { return false } }`，
而它只在 `runtime_content_mode` 是 `userscripts` / `userscripts-dynamic` 时才说话
——也就是说**它确实在走注册用户脚本那条路**，而这条路在这一拍是断的：内核没把
`chrome.userScripts` 挂给这个扩展（Chrome 138 起这个命名空间归扩展详情页上的
开关管，没有命令行开关）。脚本没注册 = 一条都不会跑到页面上。弹窗里脚本列出来、
`✓ 已启用`、角标数都对，这些都不证明脚本真跑了。

这个探针把三件事一次量清：

  1. **开之前**：SW 里 `typeof chrome.userScripts` 是什么，菜单里那一行在不在；
  2. **开得了吗**：外壳的 Grancypher 扩展管理页上那个
     `#grancypherAllowUserScripts` 开关点了以后，`developerPrivate` 的
     `userScriptsAccess.isActive` 会不会真的翻过来；
  3. **开之后**：绑定要不要重开后台才认得到（只翻开关等 15 秒，不动后台），
     `chrome.userScripts` 在不在，再把弹窗重载一次（等于用户关掉再点开），
     那一行必须不再出现。`getScripts()` 只打印不断言：这份 TM 的
     `runtime_content_mode` 实测是 `userscripts-dynamic`（按需注入，不预注册），
     列表天生是空的，拿它当判据会得出反的结论。

脚本库用的是用户那一份（只复制不动原目录），页面用真游戏域名（host-resolver-rules
指到本地），TM 的 `@match *://game.granbluefantasy.jp/*` 才认。

用法：
    python harness/tools/probe_userscripts_allow_toggle.py [--binary p]
        [--extension <TM 的 5.5.1_0 目录>] [--scripts-from <脚本库目录>]
"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import threading
import time
from http.server import ThreadingHTTPServer
import sys

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from cdp import CDP  # noqa: E402
from probe_dual_pane_fit import close_window, enable_dpi_awareness  # noqa: E402
from probe_tampermonkey_popup_current_page import (  # noqa: E402
    DEFAULT_TM,
    GAME_HOST,
    TM_PROFILE,
    Page,
    evaluate,
    extension_id,
    menu,
    script_names,
    wait_port,
)

BANNER = "允许用户脚本"

USER_SCRIPTS = """
new Promise(resolve => {
  const api = typeof chrome.userScripts;
  if (api !== 'object') { resolve(JSON.stringify({api, count: -1})); return; }
  chrome.userScripts.getScripts()
      .then(list => resolve(JSON.stringify({api, count: list.length,
                                           names: list.map(s => s.name)})))
      .catch(e => resolve(JSON.stringify({api, count: -1, error: String(e)})));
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
    parser.add_argument("--extension", type=Path, default=DEFAULT_TM)
    parser.add_argument("--scripts-from", type=Path, default=None)
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    assert (args.extension / "manifest.json").exists(), args.extension
    enable_dpi_awareness()

    run = Path(tempfile.mkdtemp(prefix="grancypher_userscripts_"))
    profile = run / "Grancypher/Profiles/Userscripts"
    profile.mkdir(parents=True)
    # 路径里带 `/Extensions/` 会被外壳当成「商店装的」，不走 loadUnpacked。
    unpacked = run / "tm-unpacked"
    shutil.copytree(args.extension, unpacked)
    ext_id = extension_id(args.extension)
    scripts = args.scripts_from or (
        TM_PROFILE / "Local Extension Settings" / ext_id)
    assert scripts.is_dir(), f"没有脚本库（{scripts}），这一轮量不出注册条数"
    target_store = profile / "Default/Local Extension Settings" / ext_id
    target_store.parent.mkdir(parents=True, exist_ok=True)
    shutil.copytree(scripts, target_store)
    names = sorted(script_names(target_store))
    print("脚本库里的脚本:", names or "（没抠出名字）")

    server = ThreadingHTTPServer(("127.0.0.1", 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://{GAME_HOST}/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
        "ExtensionFolders": [str(unpacked).replace("\\", "/")],
        "ExtensionsDeveloperMode": True,
    }), encoding="utf-8")
    log = run / "grancypher_host.log"
    env = dict(os.environ, LOCALAPPDATA=str(run), GRANCYPHER_DISABLE_GPU="1",
               GRANCYPHER_OPEN_EXT_POPUP="1",
               GRANCYPHER_OPEN_EXTENSION_MANAGER="details")
    stderr = (run / "stderr.log").open("w", encoding="utf-8")
    process = subprocess.Popen(
        [str(args.binary), "--profile", "Userscripts",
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
            manager, manager_url = attach_first(
                cdp, lambda t: t.get("url", "").startswith("chrome://extensions"),
                "chrome://extensions 管理页")
            print("管理页 target:", manager_url[:70])

            def info():
                value = evaluate(cdp, manager, (
                    "new Promise(r=>chrome.developerPrivate.getExtensionsInfo({},"
                    "x=>r(JSON.stringify(x.find(e=>e.id==='" + ext_id + "')||null))))"))
                return json.loads(value) if isinstance(value, str) else None

            item = None
            for _ in range(60):
                item = info()
                if item:
                    break
                time.sleep(0.5)
            assert item, f"developerPrivate 里读不到 {ext_id}"
            before_access = bool(
                (item.get("userScriptsAccess") or {}).get("isActive"))
            print("开关初值 userScriptsAccess.isActive =", before_access,
                  "| state =", item.get("state"))
            assert not before_access, \
                "新 profile 里「允许用户脚本」本来就是开的——这一轮量不到对照组"

            # 1) 开之前：后台里 API 到底在不在，菜单里那一行在不在。
            worker, worker_url = attach_first(
                cdp, lambda t: t.get("type") == "service_worker"
                and t.get("url", "").startswith(f"chrome-extension://{ext_id}/"),
                "TM service worker")
            cdp.send("Runtime.enable", session_id=worker)
            state = json.loads(evaluate(cdp, worker, USER_SCRIPTS) or "{}")
            print("开之前 sw chrome.userScripts =", state.get("api"),
                  "注册条数 =", state.get("count"), worker_url[:60])
            assert state.get("api") == "undefined", \
                f"没开开关，chrome.userScripts 却已经在了：{state}"

            popup, _ = attach_first(
                cdp, lambda t: t.get("type") == "page"
                and "/action.html" in t.get("url", ""), "TM action.html")
            time.sleep(6)
            before_menu = menu(cdp, popup)
            print("开之前菜单:", before_menu.replace("\n", " | ")[:200])
            assert BANNER in before_menu, \
                f"菜单里没有那一行横幅，这一轮的对照组不成立：{before_menu[:200]}"

            # 2) 点 Grancypher 扩展管理页详情里的「允许用户脚本」开关。
            item_selector = (f"#grancypher-ext-manager .gcm-item[data-id=\"{ext_id}\"]")
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                if evaluate(cdp, manager, f"!!document.querySelector('{item_selector}')") is True:
                    break
                time.sleep(0.4)
            else:
                raise TimeoutError("扩展管理页里等不到目标扩展列表项")
            evaluate(cdp, manager, f"document.querySelector('{item_selector}').click()")
            toggle = "#grancypherAllowUserScripts"
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                if evaluate(cdp, manager, f"!!document.querySelector('{toggle}')") is True:
                    break
                time.sleep(0.4)
            else:
                raise TimeoutError("详情页里等不到 #grancypherAllowUserScripts")
            print("详情页上开关当前 checked =",
                  evaluate(cdp, manager, f"document.querySelector('{toggle}').checked"))
            evaluate(cdp, manager, f"document.querySelector('{toggle}').click()")
            for _ in range(40):
                item = info() or {}
                if (item.get("userScriptsAccess") or {}).get("isActive"):
                    break
                time.sleep(0.5)
            else:
                raise AssertionError("点了开关，userScriptsAccess.isActive 没翻过来")
            print("点完开关 isActive =",
                  (item.get("userScriptsAccess") or {}).get("isActive"))

            # 3) 后台要不要重开一次才认得到 API？先**不动它**观察 15 秒：翻开关
            #    会不会让内核自己把这个 SW 重启（绑定是在上下文创建那一拍做的，
            #    已经在跑的上下文按理不会凭空多出 chrome.userScripts）。
            def sw_target():
                for t in cdp.send("Target.getTargets").get("targetInfos", []):
                    if t.get("type") == "service_worker" and \
                            t.get("url", "").startswith(f"chrome-extension://{ext_id}/"):
                        return t
                return None

            def read_sw():
                t = sw_target()
                if t is None:
                    return {}
                session = cdp.send("Target.attachToTarget", {
                    "targetId": t["targetId"], "flatten": True})["sessionId"]
                try:
                    return json.loads(evaluate(cdp, session, USER_SCRIPTS) or "{}")
                finally:
                    cdp.send("Target.detachFromTarget", {"sessionId": session})

            self_restart = {}
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                self_restart = read_sw()
                if self_restart.get("api") == "object":
                    break
                time.sleep(1.0)
            print("只翻开关、不动后台 15 秒后：chrome.userScripts =",
                  self_restart.get("api"), "注册条数 =", self_restart.get("count"))

            if self_restart.get("api") != "object":
                # 内核没自己重启，就把这个后台关掉让它重生一次（**不是**禁用扩展：
                # 禁用会把弹窗那个 target 一起带走，之后再没有 action.html 可读）。
                t = sw_target()
                assert t, "没有可关的后台 target"
                cdp.send("Target.closeTarget", {"targetId": t["targetId"]})
                print("关掉后台 target", t["targetId"][:8], "等它重生…")
                after = {}
                deadline = time.monotonic() + 60
                while time.monotonic() < deadline:
                    try:
                        after = read_sw()
                    except Exception:  # noqa: BLE001 - 重生过程中随时可能连不上
                        time.sleep(0.5)
                        continue
                    if after.get("api") == "object":
                        break
                    time.sleep(1.0)
                print("重启后 sw chrome.userScripts =", after.get("api"),
                      "注册条数 =", after.get("count"), "错误 =", after.get("error"))
            else:
                after = self_restart
            assert after.get("api") == "object", \
                f"开了开关、后台也重开了，chrome.userScripts 还是不在：{after}"
            # `getScripts()` 的条数**不能**当判据：TM 这份配置里
            # `runtime_content_mode = userscripts-dynamic`，那是「按需注入」，本来
            # 就不预注册，列表永远是空的。真正的判据在下面两条：API 在不在、
            # 横幅消不消失。
            t = sw_target()
            sw_session = cdp.send("Target.attachToTarget", {
                "targetId": t["targetId"], "flatten": True})["sessionId"]
            mode = evaluate(cdp, sw_session,
                            "chrome.storage.local.get('preferences').then("
                            "p=>String((p.preferences||{}).runtime_content_mode))")
            print("TM runtime_content_mode =", mode,
                  "| 当时 getScripts 条数 =", after.get("count"))
            # TM 自己每 3 秒重问一次 `available()`，一问到就把那条横幅删掉
            # （`li.all({..., deleted:true})`），给它几秒。
            time.sleep(8)

            # 4) 弹窗重载一次（等于用户关掉再点开）：那一行必须不再出现。
            cdp.send("Page.enable", session_id=popup)
            cdp.send("Page.reload", session_id=popup)
            time.sleep(7)
            popup, _ = attach_first(
                cdp, lambda t: t.get("type") == "page"
                and "/action.html" in t.get("url", ""), "重载后的 action.html")
            after_menu = menu(cdp, popup)
            print("开之后菜单:", after_menu.replace("\n", " | ")[:200])
            assert BANNER not in after_menu, \
                f"开了开关、注册好脚本之后那一行还在：{after_menu[:240]}"
            print("注册到的脚本:", after.get("names"))
        print(f"PASS: 「允许用户脚本」= chrome.userScripts 这一道门；关掉时后台里"
              f"这个 API 是 undefined，翻开后同一个活后台 {('不用重开' if self_restart.get('api')=='object' else '重开之后')}"
              f"就绑定上了（注册条数 {after.get('count')}，dynamic 模式下本来就不预注册），"
              f"弹窗里那一行横幅不再出现")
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
    print("Artifacts:", run)


if __name__ == "__main__":
    main()
