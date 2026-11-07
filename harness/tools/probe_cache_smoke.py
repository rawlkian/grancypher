# -*- coding: utf-8 -*-
"""冒烟：抓取的正文还能不能落盘。

managed_cache.cc 刚把 CaptureState 的正文改成带锁取走，最坏的情况是「不崩了但
也永远不写」——所以这里用一份全新缓存目录跑几轮带 ignoreCache 的刷新，数 .body
文件的数量，并确认进程还活着。只用探针自己创建的窗口和临时配置。
"""

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from probe_mypage_layers import (  # noqa: E402
    EXE, OUT, PROBE_PROFILE, build_profile, close, enable_dpi_awareness,
    evaluate, open_page, wait_port)

REPORT = Path(OUT) / "cache_smoke.json"
ROUNDS = 3
WAIT_AFTER_RELOAD = 25


def count_bodies(root: Path) -> int:
    if not root.exists():
        return 0
    return sum(1 for p in root.rglob("*.body") if p.is_file())

def main() -> int:
    enable_dpi_awareness()
    work = Path(tempfile.mkdtemp(prefix="grancypher_cache_smoke_"))
    log_path = work / "grancypher_host.log"
    build_profile(work, 1448)
    cache_root = work / "Grancypher" / "Cache"
    env = dict(os.environ, LOCALAPPDATA=str(work))
    env.pop("GRANCYPHER_SETTINGS_PAGE", None)
    proc = subprocess.Popen([str(EXE), "--profile", PROBE_PROFILE], cwd=str(work), env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    report: dict = {"workdir": str(work), "pid": proc.pid, "cache_root": str(cache_root),
                    "rounds": []}
    try:
        port = wait_port(log_path)
        report["port"] = port
        deadline = time.time() + 150
        text = ""
        while time.time() < deadline:
            text = log_path.read_text(encoding="utf-8", errors="replace")
            if "主框架加载完成 status=200" in text:
                break
            time.sleep(1)
        if "主框架加载完成 status=200" not in text:
            report["log_tail"] = text.splitlines()[-25:]
            raise RuntimeError("主页没加载成功（多半是网络/代理）")

        for round_index in range(ROUNDS):
            time.sleep(WAIT_AFTER_RELOAD)
            bodies = count_bodies(cache_root)
            # 缓存根目录可能还套了一层，兜底扫整个工作目录，别把路径猜错当成回归。
            everywhere = count_bodies(work)
            report["rounds"].append({"round": round_index, "body_files": bodies,
                                     "body_files_anywhere": everywhere,
                                     "alive": proc.poll() is None})
            print("第 {} 轮：缓存正文 {} 个（全盘 {} 个），进程存活={}".format(
                round_index + 1, bodies, everywhere, proc.poll() is None))
            if round_index + 1 < ROUNDS:
                cdp = open_page(port, timeout=60)
                try:
                    cdp.send("Page.reload", {"ignoreCache": True})
                finally:
                    cdp.close()
        report["exit_code"] = proc.poll()
        text = log_path.read_text(encoding="utf-8", errors="replace")
        report["cache_log_lines"] = [line for line in text.splitlines()
                                     if "缓存" in line][-25:]
    finally:
        REPORT.write_text(json.dumps(report, ensure_ascii=False, indent=1), encoding="utf-8")
        print(json.dumps({"report": str(REPORT), "rounds": report["rounds"],
                          "exit_code": report.get("exit_code")}, ensure_ascii=False))
        try:
            close(proc.pid)
            proc.wait(timeout=30)
        except Exception as exc:
            print("收尾失败: {}".format(exc))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
