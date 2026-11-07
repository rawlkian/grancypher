"""检查 CEF 在指定嵌入模式下暴露了哪些 CDP 域。

用途：判断扩展相关能力（Extensions 域）在 alloy / chrome 两种 runtime
下是否存在。这是「能不能用 Extensions.loadUnpacked 装扩展」的前提。

用法：
    python harness/tools/probe_cdp.py alloy
    python harness/tools/probe_cdp.py child
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import time
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
OUT = os.path.join(ROOT, "harness", "out")

# 这个探针整体还是 Win32 + Direct2D 老外壳那一套：固定 9222 调试端口、
# GRANCYPHER_CEF_EMBED 的 alloy/child/reparent 模式，Qt 外壳都不认（端口是动态挑的，
# 见 docs/09）。所以默认仍然指向 grancypher_host.exe，别把它起成一个既连不上也
# 没验证任何东西的 Qt 窗口。想验 Qt 外壳的页面通道：probe_page_script.py。
EXE_NAME = os.environ.get("GRANCYPHER_EXE", "grancypher_host.exe")
PROC_NAME = os.path.splitext(EXE_NAME)[0]

sys.path.insert(0, HERE)
from probe_embed import owned_pids  # noqa: E402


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
    """只杀探针自己起的外壳。

    按镜像名杀在 Qt 时代会误伤：用户发行包里的产物同名，正在玩的那一份会被一起
    taskkill 掉。归属判据只有 probe_embed 那一份，别再各写一套。
    """
    for _ in range(3):
        pids = owned_pids()
        if not pids:
            break
        for pid in pids:
            subprocess.run(["taskkill", "/F", "/T", "/PID", str(pid)],
                           capture_output=True)
        time.sleep(1.0)
    time.sleep(0.5)


def fetch(path: str):
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    with opener.open("http://127.0.0.1:9222" + path, timeout=8) as resp:
        return json.load(resp)


def main() -> int:
    mode = sys.argv[1] if len(sys.argv) > 1 else "alloy"

    assert os.path.exists(os.path.join(OUT, EXE_NAME)), (
        "这个探针打的是 Win32 老外壳（%s），当前构建产物里没有它；"
        "Qt 外壳的页面通道请用 probe_page_script.py 验。" % EXE_NAME)
    kill_all()
    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_CEF_EMBED"] = mode

    proc = subprocess.Popen(
        [os.path.join(OUT, EXE_NAME)],
        cwd=OUT, env=env,
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
    )

    proto = None
    for _ in range(60):
        if proc.poll() is not None:
            break
        try:
            proto = fetch("/json/protocol")
            break
        except Exception:  # noqa: BLE001
            time.sleep(1)

    if proto is None:
        print("拿不到 CDP 协议表（进程是否启动失败？）")
        kill_all()
        return 1

    domains = [d["domain"] for d in proto["domains"]]
    print("模式:", mode)
    print("CDP 域总数:", len(domains))
    print("含 Extensions 域:", "Extensions" in domains)
    interesting = [d for d in domains
                   if any(k in d.lower() for k in
                          ("exten", "target", "page", "runtime", "browser"))]
    print("相关域:", ", ".join(interesting))

    if "Extensions" in domains:
        ext = next(d for d in proto["domains"] if d["domain"] == "Extensions")
        print("Extensions 命令:",
              ", ".join(c["name"] for c in ext.get("commands", [])))

    # 顺带看 target 数量，确认没有多余 browser
    try:
        targets = fetch("/json/list")
        pages = [t for t in targets if t.get("type") == "page"]
        print("page target 数:", len(pages))
    except Exception as exc:  # noqa: BLE001
        print("查 target 失败:", exc)

    kill_all()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
