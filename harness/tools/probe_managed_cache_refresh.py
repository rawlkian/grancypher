"""回归：一条「自洽的坏条目」只能靠设置「数据」→「更新缓存 / 强制刷新」修回来。

背景：2026-11-02 的采集截断缺陷把正文按第一次采集自己算的长度和 sha 写了下去，
所以命中校验、内容校验、体检全都放行——程序自己分辨不出哪条被截断。用户反馈
的修复路径只有一条：「更新缓存」在 30 秒刷新窗口里绕过命中、重新采集并**覆盖**
旧条目。这个开关的采集侧原本是「盘上已经有条目就不再采集」，少了刷新窗口的
例外，那个按钮只是绕过 30 秒命中，坏条目永远修不掉。本探针把这条路径按用户
实际操作走一遍：

  1. 走网络加载一次，六条该入库的资源全部落盘。
  2. 手工把 plain-chunked 截到 1000 字节，并把 sidecar 的 Length / Sha256 改成
     截断结果自己的值——从此它在程序眼里是好的。
  3. 再加载一次：页面必须真的坏给用户看（那份脚本执行不到末行），并且这条不会
     被自动修好（「看不出坏」是前提，不是这一轮要修的东西）。
  4. 打开设置「数据」，点「更新缓存 / 强制刷新」：断言 sidecar 回到完整长度、
     sha 等于线上正文的 sha，日志里能看到这条重新定稿入库。
  5. 再加载一次：全命中的页面上，被修好的脚本又能跑到末行。

用法：python harness/tools/probe_managed_cache_refresh.py
需要已构建 host（默认 harness/out/grancypher_qt.exe，可用 GRANCYPHER_PROBE_BINARY
指定 grancypher_probe.exe）。全程用临时 LOCALAPPDATA 里的独立 profile，不碰真实
账户；只操作本探针自己创建的窗口。
"""
import hashlib
import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))

import probe_managed_cache_chunked as chunked  # noqa: E402
from probe_dual_pane_fit import (  # noqa: E402
    enable_dpi_awareness, window_scale,
)
from probe_settings_buttons import (  # noqa: E402
    button_row, click_row, close_window, dump_rows, find_titled_window,
    wait_until,
)

PROFILE = "RefreshProbe"
VICTIM = "plain-chunked"
KEEP = 1000
SWITCHES = [
    "--host-resolver-rules=MAP %s 127.0.0.1,MAP %s 127.0.0.1" % (
        chunked.GAME_HOST, chunked.CDN_HOST),
    "--ignore-certificate-errors",
    "--no-proxy-server",
]


def entry_paths(run: Path, url: str):
    """按 sidecar 里的 Url 找到 (sidecar, body)；没有就返回 (None, None)。"""
    for sidecar in sorted(chunked.managed_root(run).glob("*/*.json")):
        try:
            data = json.loads(sidecar.read_text(encoding="utf-8"))
        except Exception:  # noqa: BLE001
            continue
        if data.get("Url") == url:
            return sidecar, Path(str(sidecar)[:-len(".json")] + ".body")
    return None, None


def read_entry(run: Path, url: str):
    sidecar, body = entry_paths(run, url)
    if sidecar is None:
        return None
    data = json.loads(sidecar.read_text(encoding="utf-8"))
    return {
        "sidecar": data,
        "body_bytes": body.stat().st_size if body.exists() else None,
        "sha": data.get("Sha256"),
    }


def poison(run: Path, url: str) -> str:
    """截正文 + 改写 sidecar，让坏条目对自己的元数据完全自洽。"""
    sidecar, body = entry_paths(run, url)
    assert sidecar is not None, "victim entry not cached"
    truncated = body.read_bytes()[:KEEP]
    body.write_bytes(truncated)
    data = json.loads(sidecar.read_text(encoding="utf-8"))
    data["Length"] = len(truncated)
    data["Sha256"] = hashlib.sha256(truncated).hexdigest()
    sidecar.write_text(json.dumps(data, separators=(",", ":")), encoding="utf-8")
    return data["Sha256"]


def launch(binary: Path, run: Path, log, extra_env=None):
    """另起一次 host。按启动前的日志偏移等，不然读到的是上一遍的加载完成。"""
    offset = log.stat().st_size if log.exists() else 0
    env = dict(os.environ, LOCALAPPDATA=str(run), **(extra_env or {}))
    output = (run / "stderr.log").open("a", encoding="utf-8")
    process = subprocess.Popen([str(binary), "--profile", PROFILE, *SWITCHES],
                               cwd=run, env=env, stdout=output, stderr=output,
                               creationflags=subprocess.CREATE_NO_WINDOW)

    def text():
        if process.poll() is not None:
            raise RuntimeError(
                "Host exited early: 0x%08x" % (process.returncode & 0xffffffff))
        if not log.exists():
            return ""
        with log.open("rb") as stream:
            stream.seek(offset)
            return stream.read().decode("utf-8", "replace")

    wait_until(lambda: "托管缓存已启用" in text(), timeout=90, what="cache enabled")
    wait_until(lambda: "主窗格主框架加载完成" in text(), timeout=90, what="page load")
    return process, output, text


def finish(process, output):
    if process.poll() is None:
        close_window(process.pid)
    try:
        process.wait(timeout=30)
    finally:
        if process.poll() is None:
            subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                           capture_output=True)
    output.close()


def main() -> int:
    enable_dpi_awareness()
    binary = Path(os.environ.get("GRANCYPHER_PROBE_BINARY",
                                 str(ROOT / "harness/out/grancypher_qt.exe")))
    assert binary.exists(), "Build the Qt host first: %s" % binary
    run = Path(tempfile.mkdtemp(prefix="grancypher_cache_refresh_"))
    log = run / "grancypher_host.log"
    url = chunked.SCRIPT_URLS[VICTIM]
    full = chunked.SCRIPTS[VICTIM]
    full_sha = hashlib.sha256(full).hexdigest()
    want = len(chunked.FLAVORS) - len(chunked.EXPECT_NO_ENTRY)
    problems = []
    lines = ["binary: %s" % binary, "victim: %s (%d 字节)" % (url, len(full))]

    server = chunked.start_server(run)
    try:
        profile = run / "Grancypher/Profiles" / PROFILE
        profile.mkdir(parents=True)
        (profile / "settings.json").write_text(json.dumps({
            "HomeUrl": "https://%s/" % chunked.GAME_HOST,
            "CheckForUpdatesOnStartup": False,
            "AutoCropGameContentOnPageLoad": False,
            "HidePageScrollbars": True,
            "RuntimeLogEnabled": True,
            "LocalCacheEnabled": True,
            "MemoryCacheEnabled": False,
            "PagePrefetchEnabled": False,
            "DependencyPrefetchEnabled": False,
        }), encoding="utf-8")

        # 1. 采集：该入库的档位全部落盘。
        process, output, text = launch(binary, run, log)
        wait_until(lambda: len(chunked.cache_entries(run)) >= want,
                   timeout=90, what="capture phase entries")
        time.sleep(2.0)
        before = read_entry(run, url)
        if not before or before["body_bytes"] != len(full) or before["sha"] != full_sha:
            problems.append("采集：%s 第一次就没写好（%s）" % (VICTIM, before))
        finish(process, output)

        # 2. 投毒：截正文 + 让 sidecar 跟着改口。
        bad_sha = poison(run, url)
        poisoned = read_entry(run, url)
        lines.append("poison: body=%s sidecar Length=%s sha=%s（线上 sha=%s）" % (
            poisoned["body_bytes"], poisoned["sidecar"].get("Length"),
            (bad_sha or "")[:12], full_sha[:12]))

        # 3. 坏条目既打得开、也修不好——这一条是「程序看不出坏」的地面证据。
        process, output, text = launch(binary, run, log)
        time.sleep(1.5)
        broken = chunked.page_snapshot(run)
        mark = (broken.get("markers") or {}).get(VICTIM)
        # 截到 1000 字节：首行还在，末行跑到不了——这才是用户看到的坏法。
        if not mark or not mark.get("head") or mark.get("tail"):
            problems.append("投毒后页面没有按预期坏掉（应为 head 到、tail 不到；"
                            "实际 head=%s tail=%s）: %s" % (
                                (mark or {}).get("head"), (mark or {}).get("tail"),
                                broken.get("error")))
        # 这一遍里它不能重新定稿：盘上已有的条目会被采集侧直接跳过，所以日志
        # 里连「拒收」都不该出现——程序看不出坏，也就不会自己修。
        untouched = [line for line in text().splitlines()
                     if "采集定稿" in line and ("big-%s.js" % VICTIM) in line]
        if untouched:
            problems.append("没有任何操作时坏条目被重新采集了：%s" % untouched[0])
        after_broken = read_entry(run, url)
        if not after_broken or after_broken["sha"] != bad_sha:
            problems.append("坏条目在没有任何操作时被改写了，投毒现场没保住（%s）" %
                            after_broken)
        else:
            lines.append("broken load: %s 末行没跑到，条目仍是截断的（sha=%s）" % (
                VICTIM, bad_sha[:12]))
        finish(process, output)

        # 4. 点「更新缓存 / 强制刷新」：绕过命中 + 重新采集覆盖。
        process, output, text = launch(binary, run, log, {
            "GRANCYPHER_SETTINGS_PAGE": "数据",
            "GRANCYPHER_DUMP_SETTINGS": "1",
        })
        wait_until(lambda: find_titled_window(process.pid, "设置"),
                   timeout=60, what="settings window")
        dialog = find_titled_window(process.pid, "设置")
        wait_until(lambda: "---- 设置窗口控件结束 ----" in text(),
                   timeout=60, what="settings dump")
        rows = dump_rows(text())
        scale = window_scale(dialog)
        refresh_row = button_row(rows, "更新缓存 / 强制刷新")
        # 点下去之前的这一条日志计数：只认点击之后新增的定稿。
        click_row(dialog, refresh_row, scale)
        lines.append("clicked 更新缓存 / 强制刷新 at row %s scale %.2f" % (
            refresh_row[1:5], scale))
        repaired = None

        def fixed():
            nonlocal repaired
            repaired = read_entry(run, url)
            return repaired and repaired["body_bytes"] == len(full) and \
                repaired["sha"] == full_sha

        try:
            wait_until(fixed, timeout=90, what="entry repaired by refresh")
        except TimeoutError as exc:
            problems.append("强制刷新没有把坏条目覆盖回完整正文：%s（现在=%s）" % (
                exc, repaired))
        recent = text()
        decided = [line.strip() for line in recent.splitlines()
                   if "采集定稿" in line and ("big-%s.js" % VICTIM) in line]
        if repaired:
            lines.append("refresh: sidecar 回到 Length=%s sha=%s" % (
                repaired["sidecar"].get("Length"), (repaired["sha"] or "")[:12]))
        for line in decided:
            lines.append("recapture: %s" % line)
        if not any("入库" in line for line in decided):
            problems.append("刷新窗口里没有这条重新定稿入库的记录（%d 行相关日志）" %
                            len(decided))
        if any("拒收" in line for line in decided):
            problems.append("刷新时重新采集被判拒收：%s" % next(
                line for line in decided if "拒收" in line))
        # 覆盖写之后，其余档位也该一并重新采集（刷新窗口里全部绕过命中）。
        lines.append("entries after refresh: %s" % json.dumps(
            {name: (read_entry(run, chunked.SCRIPT_URLS[name]) or {}).get(
                "body_bytes") for name in chunked.FLAVORS}))
        finish(process, output)

        # 5. 再加载：全命中页面上，修好的脚本又能跑到末行。
        process, output, text = launch(binary, run, log)
        time.sleep(1.5)
        back = chunked.page_snapshot(run)
        mark = (back.get("markers") or {}).get(VICTIM)
        if not mark or not (mark.get("head") and mark.get("tail")):
            problems.append("修复后 %s 仍然跑不到末行（head=%s tail=%s）" % (
                VICTIM, (mark or {}).get("head"), (mark or {}).get("tail")))
        still = read_entry(run, url)
        if not still or still["sha"] != full_sha:
            problems.append("修复后条目又变了（%s）" % still)
        res = next((r for r in (back.get("resources") or [])
                    if VICTIM in r.get("n", "")), None)
        lines.append("final load: markers=%s resource=%s" % (
            mark, res))
        lines.append("stats: %s" % chunked.stats_text(run))
        finish(process, output)
    finally:
        server.shutdown()

    body = "\n".join(lines + ["", "PROBLEMS: %d" % len(problems)] +
                     ["  " + p for p in problems])
    out = ROOT / "harness/out/cache-refresh-probe.log"
    out.write_text(body + "\n", encoding="utf-8")
    print(body)
    print("full output: %s" % out)
    print("artifacts: %s" % run)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
