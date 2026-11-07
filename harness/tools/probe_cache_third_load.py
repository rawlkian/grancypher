"""在已经采集好的探针目录上再加载一遍，判断某个条目是「命不中」还是「写得晚」。

用法：
  python harness/tools/probe_cache_third_load.py <探针产物目录>

复用 probe_managed_cache_chunked 的假 CDN 与启动逻辑，只多跑一遍页面，
然后打印 Hits / Misses 的增量和每份脚本的 Resource Timing（走网络时
encodedBodySize 才是真实字节数，命中我们的缓存处理器时传输字节是 0）。
"""
import json
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import probe_managed_cache_chunked as P  # noqa: E402


def main() -> int:
    run = Path(sys.argv[1])
    assert run.exists(), run
    before = P.stats(run)
    # run_host 靠日志里的字符串等页面加载完；旧日志已经有这些字，先挪走，
    # 否则等待会立刻返回、读到半加载的页面。
    log = run / "grancypher_host.log"
    if log.exists():
        log.rename(run / "grancypher_host.prev.log")
    # 和其他缓存探针同一套：默认打正式产物，GRANCYPHER_PROBE_BINARY 才用来指
    # 另一个尚未链接的构建。写死 grancypher_probe.exe 会让人以为修好的东西没修。
    binary = Path(os.environ.get("GRANCYPHER_PROBE_BINARY",
                                 str(P.ROOT / "harness/out/grancypher_qt.exe")))
    assert binary.exists(), "先构建 Qt 外壳：%s" % binary
    server = P.start_server(run)
    try:
        for _process, _text in P.run_host(binary, run):
            snapshot = P.page_snapshot(run)
    finally:
        server.shutdown()
    after = P.stats(run)
    print("before:", json.dumps(before, sort_keys=True))
    print("after: ", json.dumps(after, sort_keys=True))
    # 计数文件空了就不该再报增量：以前读不到直接抛异常，改成容错后必须留一句
    # 显眼的话，免得把「没读到」当成「没变化」。
    if not before or not after:
        print("PROBLEM: 计数文件缺失或读不出（before/after 有一边是空的），下面的增量没有意义")
    print("delta:  Hits %+d Misses %+d BytesServed %+d Writes %+d" % (
        after.get("Hits", 0) - before.get("Hits", 0),
        after.get("Misses", 0) - before.get("Misses", 0),
        after.get("BytesServed", 0) - before.get("BytesServed", 0),
        after.get("Writes", 0) - before.get("Writes", 0)))
    for res in snapshot.get("resources", []):
        print("   %-34s enc=%-8s dec=%-8s dur=%sms" % (
            res.get("n"), res.get("enc"), res.get("dec"), res.get("dur")))
    print("markers:", json.dumps(snapshot.get("markers"), sort_keys=True))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
