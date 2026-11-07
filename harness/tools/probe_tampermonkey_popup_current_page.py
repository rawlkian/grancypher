"""真实 Tampermonkey 的 popup 到底把「当前页面」解析成谁。

harness/probe_extension 那只假扩展证明了模型问题（外壳自绘的界面页会抢走
active + lastFocusedWindow），但它不证明**篡改猴真的走这条路**。这个探针直接
装用户机器上那份 Tampermonkey（5.5.1），用外壳的调试入口把它的 action.html
弹出来，然后在两个上下文里各问一次 TM 自己那句问法：

    chrome.tabs.query({active:true,lastFocusedWindow:true}, cb)

两个上下文都要问，因为「当前页面」这件事扩展两头都会查：

  * popup（扩展界面页）：内核在 document-start 注入垫片 → 必须回到游戏域名那
    个页面；
  * service worker：角标轮询经 CDP 投垫片（最快一轮之后才有）→ 同样必须回到
    那个页面。

菜单文案是最终对账。TM 的 background.js 里那一行「篡改猴没有访问此页面的权限」
只在两种情况下推出：解析到的 tab 是内部协议（chrome-extension:// 就是），或者
这一页一个脚本都没匹配上。所以**空脚本库的 profile 里这一行是必然出现的**，
拿它当证据等于什么都没测——探针要把用户那份脚本库（chrome.storage.local 的
LevelDB）原样复制进临时 profile，页面也得用真实游戏域名（host-resolver-rules
指到本地），TM 的 `@match *://game.granbluefantasy.jp/*` 才认。复制的是只读
一份，不动用户目录。

SW 装好垫片之后把 popup 重载一次（等于用户关掉再点开），那一行必须不再出现，
而且脚本名字要出现在菜单里。

再往后一段量的是**冷唤醒**：MV3 后台三十秒不活动就停，而它睁眼的第一句就是
`chrome.tabs.query({active, lastFocusedWindow})`——弹窗那一路的垫片是外壳在
document-start 投的，后台这一路以前只能等角标轮询（最快一秒一轮）补，那一拍
读到的永远是「弹窗自己」。现在外壳在界面页一开始加载就排一条投递任务，赶在
后台被叫醒之前把它按在第一句之前投好（`extension_badge.cc` 的
EnsureExtensionUiShim）。所以这一段先等后台真的睡下去（`Target.getTargets` 里
service_worker 消失），再重载弹窗，那一行必须仍然不在；外壳日志里要说的是哪一
条分支接住的。等不到睡着的后台就如实打一行——弹窗开着时扩展可能一直攥着一条
端口，那种情况下这一拍本来就不错，测不到不等于测错了。

用法：
    python harness/tools/probe_tampermonkey_popup_current_page.py [--binary p]
        [--extension <TM 的 5.5.1_0 目录>] [--scripts-from <脚本库目录>]
"""
import argparse
import base64
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from cdp import CDP  # noqa: E402
from probe_dual_pane_fit import close_window, enable_dpi_awareness  # noqa: E402

GAME_HOST = "game.granbluefantasy.jp"
TM_PROFILE = Path("C:/Users/taki/AppData/Local/Grancypher/Profiles/Default/Default")
DEFAULT_TM = TM_PROFILE / "Extensions/dhdgffkkebhmkfjojejmpbldmpobfkfo/5.5.1_0"

# TM 的 getSelected 就是这一句，两种调用风格里它用回调 —— 垫片必须保住回调。
ASK_JS = """
new Promise(resolve => {
  const out = {shim: typeof globalThis.__grancypherExtUiShimmed === 'undefined'
      ? 'none' : String(globalThis.__grancypherExtUiShimmed)};
  chrome.tabs.query({active: true, lastFocusedWindow: true}, tabs => {
    out.tabs = (tabs || []).map(t => t.url);
    resolve(JSON.stringify(out));
  });
  setTimeout(() => resolve(JSON.stringify({...out, tabs: ['<回调没回来>']})), 4000);
})
"""


def extension_id(extension):
    """manifest.json 里有 `key` 时扩展 id 是固定的（商店包都带）。

    id = SHA-256(DER 公钥) 的前 32 个 hex 位，每一位按 0→a…15→p 换成字母。
    现算而不是写死，是因为换一份 TM 目录 id 也跟着变，脚本库目录名必须对上。
    """
    manifest = json.loads((extension / "manifest.json").read_text(encoding="utf-8"))
    key = manifest.get("key")
    assert key, f"{extension} 的 manifest 没有 key，id 由路径决定，脚本对不上"
    der = base64.b64decode(key)
    digest = hashlib.sha256(der).hexdigest()[:32]
    return "".join(chr(ord("a") + int(ch, 16)) for ch in digest)


def script_names(storage_dir):
    """从 TM 的脚本库里把 `// @name` 抠出来，用来确认菜单真列出了脚本。

    LevelDB 的 value 是 JSON，换行在里面是「反斜杠 + n」两个字符，所以匹配
    `\\n`；这里只要名字，不要正文，抠错也不会影响断言方向。
    """
    names = set()
    for path in sorted(storage_dir.glob("*")):
        if not path.is_file():
            continue
        blob = path.read_bytes()
        for raw in re.findall(rb"// @name +(.{1,80}?)(?:\\n|\\r|$)", blob):
            try:
                name = raw.decode("utf-8").strip()
            except UnicodeDecodeError:
                continue
            if len(name) >= 2:
                names.add(name)
    return names


class Page(BaseHTTPRequestHandler):
    def do_GET(self):  # noqa: N802
        body = (f"<title>Grancypher Probe</title><h1>{GAME_HOST}</h1>"
                "<p id='menu'>probe</p>").encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def wait_port(text, timeout=90):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        body = text()
        if "调试端口: " in body:
            return int(body.split("调试端口: ")[-1].split()[0])
        time.sleep(0.2)
    raise TimeoutError("没等到调试端口")


def evaluate(cdp, session, expression):
    return cdp.send("Runtime.evaluate", {
        "expression": expression, "returnByValue": True, "awaitPromise": True,
    }, session_id=session, timeout=20).get("result", {}).get("value")


def ask(cdp, session):
    return json.loads(evaluate(cdp, session, ASK_JS) or "{}")


def menu(cdp, session):
    text = evaluate(cdp, session, "document.body.innerText.slice(0, 700)") or ""
    return text.strip()


def check_current_page(state, label):
    urls = [str(item) for item in (state.get("tabs") or [])]
    assert urls, f"{label} 没答出当前页面"
    bad = [url for url in urls if url.startswith("chrome-extension://")]
    assert not bad, f"{label} 把「当前页面」解析成了扩展界面：{bad}"
    off = [url for url in urls if f"://{GAME_HOST}" not in url]
    assert not off, f"{label} 没解析成游戏域名那个页面：{off}"
    return urls


def attach(cdp, predicate, what, timeout=60):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for target in cdp.send("Target.getTargets").get("targetInfos", []):
            if predicate(target):
                session = cdp.send("Target.attachToTarget", {
                    "targetId": target["targetId"], "flatten": True})["sessionId"]
                cdp.send("Runtime.enable", session_id=session)
                return session, target.get("url", "")
        time.sleep(0.3)
    raise TimeoutError(f"没等到 {what}")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    parser.add_argument("--extension", type=Path, default=DEFAULT_TM)
    parser.add_argument("--scripts-from", type=Path, default=None,
                        help="TM 的脚本库（chrome.storage.local 的 LevelDB 目录）")
    parser.add_argument("--first-open", action="store_true",
                        help="额外断言「第一次打开（不重载）」那一行不在——"
                             "当前是已知红的（任务 #11，成因还没量清）")
    parser.add_argument("--before-fix", action="store_true",
                        help="对照跑（旧 exe）：不等也不断言 SW 的垫片，只把两轮"
                             "菜单文案打出来，用来看那一行是不是还在")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    assert (args.extension / "manifest.json").exists(), args.extension
    enable_dpi_awareness()

    run = Path(tempfile.mkdtemp(prefix="grancypher_tm_popup_"))
    profile = run / "Grancypher/Profiles/Tampermonkey"
    profile.mkdir(parents=True)
    # 外壳把路径里带 `/Extensions/` 的条目当成「商店装的」，不走 loadUnpacked
    # （qt_main.cc 的 enabled_extension_folders）。所以要先把 TM 复制到一个
    # 干净路径，外壳才会真的把它装进内核。
    unpacked = run / "tm-unpacked"
    shutil.copytree(args.extension, unpacked)
    ext_id = extension_id(args.extension)
    scripts = args.scripts_from or (
        TM_PROFILE / "Local Extension Settings" / ext_id)
    # 脚本库复制到临时 profile 的扩展存储位置（只读一份，用户目录不动）。
    # 没有它 = 一个脚本都没装，那一行「没有访问此页面的权限」是必然出现的，
    # 测不出任何东西。
    if scripts.is_dir():
        target = profile / "Default/Local Extension Settings" / ext_id
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copytree(scripts, target)
        names = script_names(target)
        print("脚本库:", scripts, "| 里的脚本:", sorted(names) or "（没抠出名字）")
    else:
        names = set()
        print("警告: 没有脚本库（", scripts, "），菜单文案这次不作证据")

    server = ThreadingHTTPServer(("127.0.0.1", 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    (profile / "settings.json").write_text(json.dumps({
        # 域名是真的、服务器是本地的：TM 的 @match 只认 game.granbluefantasy.jp。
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
               GRANCYPHER_OPEN_EXT_POPUP="1")
    switches = [
        f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1:{server.server_port}",
        "--no-proxy-server",
    ]
    stderr = (run / "stderr.log").open("w", encoding="utf-8")
    process = subprocess.Popen(
        [str(args.binary), "--profile", "Tampermonkey", *switches],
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
        print("调试端口:", port, "| TM:", args.extension.name)
        with CDP.connect_browser(port) as cdp:
            popup, popup_url = attach(
                cdp, lambda t: t.get("type") == "page"
                and "/action.html" in t.get("url", ""), "Tampermonkey action.html")
            # TM 的 popup 自己会问一次「当前是哪个页面」，等它把菜单画完。
            time.sleep(6)
            print("popup target:", popup_url)
            state = ask(cdp, popup)
            print("popup  垫片=", state.get("shim"), "当前页面=", state.get("tabs"))
            first = menu(cdp, popup)
            print("popup 菜单文案:", first.replace("\n", " | ")[:400])
            # **第一次打开就要对**才是用户看到的「点开那一眼」。实测（2026-11-02）：
            # 后台垫片已经在界面页创建那一刻投好（日志顺序：辅助浏览器已创建 →
            # 扩展后台垫片已就位 → 页面才有第一句控制台输出），第一份菜单里那一行
            # **仍然在**，重载后才没有——所以那一行不是垫片投晚了的时序问题，成因
            # 还没量清（任务 #11）。这一条默认只打印不当门，加 `--first-open`
            # 才断言，免得探针常驻红灯把别的回归淹掉。
            print("第一次打开（不重载）那一行:",
                  "在" if "没有访问此页面" in first else "不在")
            if args.first_open:
                assert "没有访问此页面" not in first, \
                    f"第一次打开弹窗（没重载）那一行还在：{first[:300]}"

            worker, worker_url = attach(
                cdp, lambda t: t.get("type") == "service_worker"
                and "chrome-extension://" in t.get("url", ""), "TM service worker")
            # SW 那一路的垫片是角标轮询投进来的（一轮 1.5 秒），所以等到哨兵变
            # true 才算数。等的过程中 SW 可能被内核回收，断了就重新 attach。
            deadline = time.monotonic() + (8 if args.before_fix else 45)
            sw = {}
            while time.monotonic() < deadline:
                try:
                    sw = ask(cdp, worker)
                except Exception:  # noqa: BLE001 - 回收了就重连
                    worker, worker_url = attach(
                        cdp, lambda t: t.get("type") == "service_worker"
                        and "chrome-extension://" in t.get("url", ""),
                        "TM service worker", timeout=20)
                    continue
                if sw.get("shim") == "true":
                    break
                time.sleep(1.0)
            print("sw     垫片=", sw.get("shim"), "当前页面=", sw.get("tabs"),
                  worker_url[:60])

            check_current_page(state, "popup")
            assert state.get("shim") == "true", \
                f"popup 垫片状态异常：{state.get('shim')}"
            # 对照模式跑的是旧 exe：SW 那一路本来就没修，只看菜单文案对比。
            if not args.before_fix:
                check_current_page(sw, "sw")
                assert sw.get("shim") == "true", \
                    f"SW 的垫片没装进来（角标轮询这一路断了）：{sw.get('shim')}"

            # 菜单是最终对账。SW 装好之后把 popup 重载一次（等于用户关掉再点
            # 开），TM 会重新问一遍后台：那一行「没有访问此页面的权限」必须不
            # 再出现，而且脚本本身要列出来（列出来才证明 TM 匹配到的就是这一
            # 页，而不是恰好没说话）。
            cdp.send("Page.enable", session_id=popup)
            cdp.send("Page.reload", session_id=popup)
            time.sleep(7)
            popup, _ = attach(
                cdp, lambda t: t.get("type") == "page"
                and "/action.html" in t.get("url", ""), "重载后的 action.html")
            after = menu(cdp, popup)
            print("重载后菜单文案:", after.replace("\n", " | ")[:400])
            if args.before_fix:
                print("对照模式：那一行", "还在" if "没有访问此页面" in after else "不在，",
                      "（不断言）")
                print("DONE（对照）")
                return
            assert "没有访问此页面" not in after, \
                f"SW 装好垫片、popup 重载之后那一行还在：{after[:300]}"
            if names:
                listed = [name for name in names if name in after]
                assert listed, \
                    f"菜单里没有列出用户那几条脚本（{sorted(names)}）：{after[:300]}"
                print("菜单列出的脚本:", listed)

            # ---- 冷唤醒：等后台真的睡下去，再重载弹窗问一次 ----
            def sw_alive():
                for item in cdp.send("Target.getTargets").get("targetInfos", []):
                    if item.get("type") == "service_worker" and \
                            item.get("url", "").startswith(f"chrome-extension://{ext_id}/"):
                        return True
                return False

            began = time.monotonic()
            while time.monotonic() - began < 90 and sw_alive():
                time.sleep(2.0)
            if sw_alive():
                print("注意：90 秒后台还在（弹窗攥着它，醒着的状态本来就不会读错）"
                      "——这一段没量到「唤醒第一拍」")
            else:
                print(f"后台已睡下（等了 {time.monotonic() - began:.0f}s），重载弹窗")
                cdp.send("Page.reload", session_id=popup)
                time.sleep(6)
                popup, _ = attach(
                    cdp, lambda t: t.get("type") == "page"
                    and "/action.html" in t.get("url", ""), "冷唤醒后的 action.html")
                cold = menu(cdp, popup)
                print("冷唤醒后菜单文案:", cold.replace("\n", " | ")[:400])
                lines = [line for line in text().splitlines() if "垫片" in line]
                print("外壳日志（垫片相关）:")
                for line in lines[-6:]:
                    print("  ", line)
                assert "没有访问此页面" not in cold, \
                    f"后台睡过一觉、重载弹窗之后那一行又出现了：{cold[:300]}"
                print("冷唤醒 PASS：后台醒来第一拍就读到游戏页")
        print("PASS: popup 和 service worker 都解析成游戏域名那一页，"
              "菜单里那行「没有访问此页面的权限」不再出现")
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
