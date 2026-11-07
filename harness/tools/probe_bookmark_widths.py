"""Full-mode bookmark bar cells must hug their titles, not sit at the 102 cap.

Regression for the fixed-width bar: 主页 / 共斗 / HL used to get exactly the
same cell as a ten-character title, so the bar was mostly empty gap.

Usage: python harness/tools/probe_bookmark_widths.py [--binary path]
"""
import argparse
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
from http.server import ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, main_window, wait_for, window_scale)
from probe_sidebar_bookmarks import Handler, bookmark, capture_composed  # noqa: E402

LONG_A = "一个很长很长的书签标题"
LONG_B = "另一个更加长得多的书签标题内容"
TITLES = ["肉", "主页", "HL", "共斗救援", LONG_A, LONG_B]


def run(binary, run_dir, port):
    profile = run_dir / "Grancypher/Profiles/BarWidths"
    profile.mkdir(parents=True)
    (profile / "settings.json").write_text(json.dumps({
        "HomeUrl": f"http://127.0.0.1:{port}/a",
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        "ColorMode": "Light",
        "WindowWidth": 900,
        "WindowHeight": 780,
        "WindowX": 80,
        "WindowY": 60,
        "BookmarkBarMode": "Top",
        "BookmarkEmbeddedDisplay": "Full",
        "BookmarkEmbeddedMaxRows": 1,
    }), encoding="utf-8")
    (profile / "bookmarks.json").write_text(json.dumps([
        bookmark(i + 1, title, f"http://127.0.0.1:{port}/a")
        for i, title in enumerate(TITLES)
    ]), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run_dir), GRANCYPHER_LOG_SIDEBAR="1")
    log = run_dir / "grancypher_host.log"

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                f"host exited 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") \
            if log.exists() else ""

    stderr = (run_dir / "stderr-widths.log").open("w", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", "BarWidths"],
                               cwd=run_dir, env=env, stdout=stderr,
                               stderr=stderr,
                               creationflags=subprocess.CREATE_NO_WINDOW)
    try:
        wait_for(lambda: "主框架加载完成" in text(), timeout=30)
        wait_for(lambda: "书签栏格子宽:" in text(), timeout=30)
        top = main_window(process.pid)
        assert top, "no shell window"
        scale = window_scale(top)
        # 窗口初建时栏宽会连着变几次，取不再变化的那一次，否则量到中间态。
        widths = None
        previous = None
        for _ in range(40):
            matches = re.findall(r"书签栏格子宽:([^\n]*)", text())
            current = matches[-1] if matches else None
            if current is not None and current == previous:
                widths = [int(v) for v in current.split()]
                break
            previous = current
            time.sleep(0.25)
        assert widths, "cell widths never settled"
        # 前两格是星标和加号，与图标格同宽；之后按标题顺序一一对应。
        cell = {t: w for t, w in zip(TITLES, widths[2:])}
        print("scale:", scale, "cells:", cell)
        assert len(cell) == len(TITLES), widths

        cap = 102  # 日志里是逻辑像素，书签栏自己的缩放没开
        assert all(w <= cap for w in cell.values()), (cell, cap)
        assert cell["肉"] < cell["主页"] < cell["共斗救援"] < cell[LONG_A], cell
        assert cell["HL"] < cell["主页"], cell
        # 两个都超长的标题截到同一个上限，所以格子必须一样宽。
        assert cell[LONG_A] == cell[LONG_B], cell
        assert cell[LONG_A] < cap, f"never saturates: {cell}"
        # 定宽回归的特征就是所有格子一模一样。
        assert len(set(cell.values())) > 1, f"cells are fixed width: {cell}"
        # 短标题不该被压到图标格以下。
        assert cell["肉"] > widths[0], (cell["肉"], widths[0])

        capture_composed(top).save(run_dir / "top-full-widths.png")
        close_window(process.pid)
        assert process.wait(timeout=20) == 0
    finally:
        stderr.close()
        if process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid),
                                "/T", "/F"], capture_output=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", type=Path,
                        default=ROOT / "harness/out/grancypher_qt.exe")
    args = parser.parse_args()
    assert args.binary.exists(), args.binary
    enable_dpi_awareness()
    run_dir = Path(tempfile.mkdtemp(prefix="grancypher_bookmark_widths_"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        run(args.binary, run_dir, server.server_port)
    finally:
        server.shutdown()
    print("PASS: bookmark cells hug their titles up to the 102 cap")
    print("Artifacts:", run_dir)


if __name__ == "__main__":
    main()
