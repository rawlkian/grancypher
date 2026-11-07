"""实测：在指定 runtime 下加载探针扩展，读出它实际拿到的 chrome.* 命名空间。

用法：
    python harness/tools/probe_extension.py alloy
    python harness/tools/probe_extension.py child

回答的问题：alloy runtime 到底缺哪些 chrome.* API？缺的是不是旧版真的用到的？
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "harness", "out")
EXT = os.path.join(ROOT, "harness", "probe_extension")

# 老外壳专用：固定 9222 + GRANCYPHER_CEF_EMBED 都是 Win32 那套的行为，Qt 外壳不认。
# 想验 Qt 外壳的扩展加载：probe_extensions.py / probe_extension_manager.py。
# 要对比老外壳：GRANCYPHER_EXE=grancypher_host.exe（默认就是它）。
EXE_NAME = os.environ.get("GRANCYPHER_EXE", "grancypher_host.exe")
PROC_NAME = os.path.splitext(EXE_NAME)[0]

sys.path.insert(0, HERE)
from cdp import CDP  # noqa: E402
from probe_embed import owned_pids  # noqa: E402  归属判据只有一份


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


def kill_all() -> None:
    """只杀探针自己起的外壳；发行包里的同名产物是用户正在玩的那一份，不能碰。"""
    for _ in range(3):
        pids = owned_pids()
        if not pids:
            break
        for pid in pids:
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(pid)],
                           capture_output=True)
        time.sleep(1.0)
    time.sleep(0.5)


def main() -> int:
    mode = sys.argv[1] if len(sys.argv) > 1 else "alloy"
    full = "--full" in sys.argv
    assert os.path.exists(os.path.join(OUT, EXE_NAME)), (
        "这个探针打的是 Win32 老外壳（%s），当前构建产物里没有它；"
        "Qt 外壳的扩展加载用 probe_extensions.py / probe_extension_manager.py 验。"
        % EXE_NAME)
    kill_all()

    # 切换 manifest：最小权限 vs 全权限。
    # 只有全权限版才能区分「runtime 不支持」和「没申请权限」。
    source = os.path.join(EXT, "manifest_full.json" if full
                          else "manifest_min.json")
    with open(source, "r", encoding="utf-8") as handle:
        manifest_text = handle.read()
    with open(os.path.join(EXT, "manifest.json"), "w", encoding="utf-8") as handle:
        handle.write(manifest_text)

    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_CEF_EMBED"] = mode
    proc = subprocess.Popen(
        [os.path.join(OUT, EXE_NAME)],
        cwd=OUT, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )

    cdp = None
    for _ in range(40):
        if proc.poll() is not None:
            break
        try:
            cdp = CDP.connect_browser()
            break
        except Exception:  # noqa: BLE001
            time.sleep(1)

    if cdp is None:
        print("连不上 CDP")
        kill_all()
        return 1

    try:
        result = cdp.send("Extensions.loadUnpacked",
                          {"path": EXT.replace("\\", "/")})
        extension_id = result.get("id", "")
        print("模式:", mode)
        print("loadUnpacked 返回:", json.dumps(result, ensure_ascii=False))

        time.sleep(3)
        listed = cdp.send("Extensions.getExtensions")
        print("getExtensions:", json.dumps(listed, ensure_ascii=False)[:400])

        # 直接连扩展的 service worker 求值，比绕 storage 可靠。
        targets = cdp.send("Target.getTargets").get("targetInfos", [])
        worker = next(
            (t for t in targets
             if t.get("type") == "service_worker"
             and extension_id in t.get("url", "")),
            None,
        )
        print("service worker target:",
              worker.get("url") if worker else "没找到")
        if worker is None:
            print("可用 target:", [t.get("type") for t in targets])
            return 0

        session = cdp.send("Target.attachToTarget",
                           {"targetId": worker["targetId"], "flatten": True})
        session_id = session.get("sessionId")

        expression = "self.__probe()"

        evaluated = cdp.send("Runtime.evaluate",
                             {"expression": expression, "returnByValue": True,
                              "awaitPromise": True},
                             session_id=session_id)
        value = evaluated.get("result", {}).get("value")
        if not value:
            print("求值失败:", json.dumps(evaluated, ensure_ascii=False)[:600])
            return 0

        report = json.loads(value)
        have = sorted(k for k, v in report["present"].items() if v)
        miss = sorted(k for k, v in report["present"].items() if not v)
        print("manifest version:", report["mv"])
        print("chrome 实际键:", ", ".join(report["keys"]))
        print("有(%d):" % len(have), ", ".join(have))
        print("缺(%d):" % len(miss), ", ".join(miss))

        # ---- UI 问题：popup / 侧边栏 ----
        print()
        print("=== 扩展 UI 能力 ===")
        print("action.hasOpenPopup:", report["action"]["hasOpenPopup"])
        print("actionClicks(点图标次数):", report["actionClicks"])
        print("sidePanel.setOptions:", report["sidePanel"].get("setOptions"))
        print("sidePanel.getOptions:", report["sidePanel"].get("getOptions"))
        print("sidePanel.open:", report["sidePanel"].get("open"))
        print("action.openPopup:", report["action"].get("openPopup"))

        # 用 CDP 模拟「点扩展图标」——这是宿主唯一能主动触发的路径。
        print("所有 target 类型:",
              [(t.get("type"), t.get("url", "")[:50]) for t in targets])
        triggered_ok = False
        for candidate in targets:
            if candidate.get("type") not in ("tab", "page", "other"):
                continue
            try:
                cdp.send("Extensions.triggerAction",
                         {"id": extension_id,
                          "targetId": candidate["targetId"]})
                print("triggerAction 成功，target:",
                      candidate.get("type"), candidate.get("url", "")[:60])
                triggered_ok = True
                break
            except Exception as exc:  # noqa: BLE001
                print("triggerAction 失败({}):".format(candidate.get("type")),
                      exc)

        if triggered_ok:
            time.sleep(2)
            after = cdp.send("Target.getTargets").get("targetInfos", [])
            popups = [t for t in after
                      if "popup.html" in t.get("url", "")
                      or "panel.html" in t.get("url", "")]
            print("triggerAction 之后出现的扩展页面:",
                  [(t.get("type"), t.get("url"), t.get("title"))
                   for t in popups] or "无")

        # 退路验证：宿主自己开一个子浏览器加载扩展页面，能不能正常跑起来。
        popup_url = "chrome-extension://{}/popup.html".format(extension_id)
        try:
            created = cdp.send("Target.createTarget", {"url": popup_url})
            print("Target.createTarget(popup.html):", json.dumps(created))
            time.sleep(2)
            after = cdp.send("Target.getTargets").get("targetInfos", [])
            hit = [t for t in after if "popup.html" in t.get("url", "")]
            print("宿主自开 popup 结果:",
                  [(t.get("type"), t.get("title")) for t in hit] or "无")
        except Exception as exc:  # noqa: BLE001
            print("Target.createTarget 失败:", exc)

        if "--cleanup" in sys.argv:
            # loadUnpacked 会把扩展写进 profile 的 Preferences，测完要摘掉。
            removed = cdp.send("Extensions.uninstall", {"id": extension_id})
            print("已卸载探针扩展:", json.dumps(removed, ensure_ascii=False))
    finally:
        cdp.close()
        kill_all()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
