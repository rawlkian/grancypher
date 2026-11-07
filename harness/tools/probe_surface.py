"""对比「CEF alloy」和「Chrome Stable」的扩展 API 表面 + 功能可用性。

同一个 Chromium 版本（156.0.8078.48）、同一个探针扩展、同一份测试用例，
所以差异只来自宿主，不来自版本。

用法：
    python harness/tools/probe_surface.py
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "harness", "out")
EXT = os.path.join(ROOT, "harness", "probe_extension")

# 老外壳专用：GRANCYPHER_CEF_EMBED 的 alloy/child 模式和固定 9222 都是 Win32 那套
# 的行为，Qt 外壳不认（端口动态挑，见 docs/09）。这里比的是「同一份 CEF 在不同宿主
# 里的表面」，不是 Qt 外壳的功能。杀进程的名字跟着产物走，且只杀探针自己起的那些。
EXE_NAME = os.environ.get("GRANCYPHER_EXE", "grancypher_host.exe")
PROC_NAME = os.path.splitext(EXE_NAME)[0]

sys.path.insert(0, HERE)
from cdp import CDP  # noqa: E402
from probe_embed import owned_pids  # noqa: E402  归属判据只有一份

CHROME = r"C:\Program Files\Google\Chrome\Application\chrome.exe"
CHROME_PROFILE = r"D:\tmp\gc-chrome-probe"
CEF_PORT = 9222
# 别用 9333：Windows 把 9323-9422 保留掉了（netsh int ipv4 show
# excludedportrange protocol=tcp 可查），bind 会报 WSAEACCES 0x271D。
CHROME_PORT = 9223


def pids_of(name: str) -> set[int]:
    out = subprocess.run(
        ["tasklist", "/FI", f"IMAGENAME eq {name}.exe", "/FO", "CSV", "/NH"],
        capture_output=True, text=True, encoding="mbcs", errors="replace",
    ).stdout
    result = set()
    for line in out.splitlines():
        parts = [p.strip('"') for p in line.split('","')]
        if len(parts) >= 2 and parts[0].lower().startswith(name.lower()):
            try:
                result.add(int(parts[1]))
            except ValueError:
                pass
    return result


def kill(name: str) -> None:
    """杀进程，但外壳只杀探针自己起的那些。

    发行包里的产物和探针产物是同一个镜像名（grancypher_qt.exe），按名字杀会把用户
    正在玩的那一份一起干掉。对照用的 chrome.exe 不在此列。
    """
    for _ in range(3):
        pids = owned_pids() if name == PROC_NAME else pids_of(name)
        if not pids:
            break
        for pid in pids:
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(pid)],
                           capture_output=True)
        time.sleep(1.0)
    time.sleep(0.5)


def prepare_manifest() -> None:
    """用全权限 manifest，才能区分「没权限」和「不支持」。"""
    with open(os.path.join(EXT, "manifest_full.json"), "r", encoding="utf-8") as h:
        text = h.read()
    with open(os.path.join(EXT, "manifest.json"), "w", encoding="utf-8") as h:
        h.write(text)


def probe_via_cdp(port: int, label: str):
    """连上浏览器级 CDP，装探针扩展，连它的 service worker 求值。"""
    cdp = None
    for _ in range(45):
        try:
            cdp = CDP.connect_browser(port)
            break
        except Exception:  # noqa: BLE001
            time.sleep(1)
    if cdp is None:
        print(f"[{label}] 连不上 CDP:{port}")
        return None

    try:
        ext_id = cdp.send("Extensions.loadUnpacked",
                          {"path": EXT.replace("\\", "/")})["id"]
        time.sleep(3)

        targets = cdp.send("Target.getTargets").get("targetInfos", [])
        worker = next((t for t in targets
                       if t.get("type") == "service_worker"
                       and ext_id in t.get("url", "")), None)
        if worker is None:
            print(f"[{label}] 找不到 service worker")
            return None

        session = cdp.send("Target.attachToTarget",
                           {"targetId": worker["targetId"], "flatten": True})
        evaluated = cdp.send("Runtime.evaluate",
                             {"expression": "self.__probe()",
                              "returnByValue": True, "awaitPromise": True},
                             session_id=session["sessionId"])
        value = evaluated.get("result", {}).get("value")
        if not value:
            print(f"[{label}] 求值失败: {json.dumps(evaluated)[:300]}")
            return None
        report = json.loads(value)
        report["_extension_id"] = ext_id
        return report
    finally:
        try:
            cdp.close()
        except Exception:  # noqa: BLE001
            pass


def run_cef(embed="child"):
    assert os.path.exists(os.path.join(OUT, EXE_NAME)), (
        "这个探针打的是 Win32 老外壳（%s）的 embed 表面，当前构建产物里没有它。"
        % EXE_NAME)
    kill(PROC_NAME)
    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    # 默认 child（chrome 风格 + SetAsChild）。用 --embed alloy 可以对比合金风格，
    # 两者的差别在 chrome.* 的「功能性」而不是「表面命名空间」上。
    env["GRANCYPHER_CEF_EMBED"] = embed
    proc = subprocess.Popen([os.path.join(OUT, EXE_NAME)],
                            cwd=OUT, env=env,
                            stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL)
    try:
        return probe_via_cdp(CEF_PORT, "CEF")
    finally:
        kill(PROC_NAME)


def run_chrome():
    kill("chrome")
    # 不删 profile：沙箱的 safe-delete 会在 rmtree 大目录时把整个进程干掉。
    # 复用同一个目录没坏处——扩展 ID 由路径决定，装两次是同一个 ID。
    os.makedirs(CHROME_PROFILE, exist_ok=True)

    args = [
        CHROME,
        f"--user-data-dir={CHROME_PROFILE}",
        f"--remote-debugging-port={CHROME_PORT}",
        "--enable-unsafe-extension-debugging",
        "--no-first-run",
        "--no-default-browser-check",
        "--disable-features=Translate",
        "about:blank",
    ]
    subprocess.Popen(args, stdout=subprocess.DEVNULL,
                     stderr=subprocess.DEVNULL)
    try:
        return probe_via_cdp(CHROME_PORT, "Chrome")
    finally:
        kill("chrome")


def main() -> int:
    only = None
    if "--only" in sys.argv:
        only = sys.argv[sys.argv.index("--only") + 1]
    embed = "child"
    if "--embed" in sys.argv:
        embed = sys.argv[sys.argv.index("--embed") + 1]

    prepare_manifest()

    cef = chrome = None
    if only in (None, "cef"):
        print(f"=== 跑 CEF（embed={embed}） ===", flush=True)
        cef = run_cef(embed)
        print("CEF 结果:", "OK" if cef else "失败", flush=True)
    if only in (None, "chrome"):
        print("=== 跑 Chrome Stable ===", flush=True)
        chrome = run_chrome()
        print("Chrome 结果:", "OK" if chrome else "失败", flush=True)

    if only is not None:
        target = cef or chrome
        if target:
            print(json.dumps({"present": target["present"],
                              "functional": target["functional"]},
                             ensure_ascii=False, indent=2))
        return 0

    if cef is None or chrome is None:
        print("有一侧没跑通，无法对比", flush=True)
        return 1

    lines = []
    lines.append(f"# CEF（{embed}） vs Chrome Stable（同为 Chromium 156.0.8078.48）\n")

    # ---- 表面层 ----
    cef_present = cef["present"]
    chrome_present = chrome["present"]
    lines.append("## 一、命名空间表面\n")
    lines.append(f"| 命名空间 | Chrome Stable | CEF {embed} | 差距 |")
    lines.append("| --- | --- | --- | --- |")
    diff_count = 0
    for name in sorted(set(cef_present) | set(chrome_present)):
        a = "有" if chrome_present.get(name) else "无"
        b = "有" if cef_present.get(name) else "无"
        gap = "" if a == b else "**不同**"
        if gap:
            diff_count += 1
        lines.append(f"| `{name}` | {a} | {b} | {gap} |")
    lines.append(f"\n表面层差异：**{diff_count} 个**\n")

    # ---- 功能层 ----
    lines.append("## 二、功能可用性（真的调一次）\n")
    lines.append(f"| 调用 | Chrome Stable | CEF {embed} |")
    lines.append("| --- | --- | --- |")
    cef_func = cef["functional"]
    chrome_func = chrome["functional"]
    broken_in_cef = []
    for key in chrome_func:
        a = chrome_func[key]
        b = cef_func.get(key, {"ok": False, "error": "未测"})
        a_text = ("OK  " + a["value"]) if a["ok"] else ("ERR " + a["error"])
        b_text = ("OK  " + b["value"]) if b["ok"] else ("ERR " + b["error"])
        lines.append(f"| `{key}` | {a_text} | {b_text} |")
        if a["ok"] and not b["ok"]:
            broken_in_cef.append(key)

    text = "\n".join(lines)
    print()
    print(text)

    path = os.path.join(OUT, "surface_compare.md")
    with open(path, "w", encoding="utf-8") as handle:
        handle.write(text + "\n")
    print(f"\n已写入 {path}")
    print("CEF 相对 Chrome 失效的调用:", broken_in_cef or "无")
    return 0


if __name__ == "__main__":
    import traceback

    try:
        raise SystemExit(main())
    except SystemExit:
        raise
    except BaseException:
        traceback.print_exc()
        raise SystemExit(2)
