"""托管缓存采集完整性探针：复现 GBF CDN 的真实报文形态。

已有的 probe_managed_cache.py 用的资源只有几十字节，而且老老实实发
Content-Length——正文在第一次 Filter() 回调里就写完了，永远走不到「多次回调 +
空输入」那条路径，所以 239 条单测全绿也没抓到截断。本探针把两件事改成线上
真实的样子：

  1. 正文约 600 KB，必须分很多次回调才读得完；
  2. 三种传输形态各来一份：
       plain-chunked   分块传输、不发 Content-Length（GBF CDN 对 js/css 实测就是这样）
       cl              同样大小、发 Content-Length（对照组）
       gzip-chunked    分块 + Content-Encoding: gzip（链路上多一个解码器，
                       它推不动时会拿空输入回调下游过滤器）

对账有三把尺子：服务端实际发出的字节数、缓存落盘的正文长度与 sidecar
Length、页面自己的 __tail_* 标记与 resource timing。三把尺子都齐才叫通过——
只有缓存坏还是页面也一起坏，是两回事，必须分开报。

用法：python harness/tools/probe_managed_cache_chunked.py
需要 harness/out/grancypher_qt.exe 已构建（会另起一个隔离 profile，不碰 Default）。
"""
import ctypes
from ctypes import wintypes
import gzip
import json
import os
import socket
import ssl
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness" / "tools"))

from cdp import CDP  # noqa: E402

CDN_HOST = "prd-game-a1-granbluefantasy.akamaized.net"
GAME_HOST = "game.granbluefantasy.jp"
VERSION = "1793359240"

FLAVORS = ("plain-chunked", "plain-fast", "cl-onewrite", "cl-pieces",
           "gzip-chunked", "exact-multiple", "aborted")
TARGET_PLAIN = 600_000
# 每个形态的传输方式：是否发 Content-Length、单次写还是分块、块大小与间隔。
# plain-fast 是线上 GBF CDN 的真实形状（分块、无 Content-Length、局域网里一口气
# 推完）；cl-onewrite 是无延迟的极端形状；exact-multiple 专门踩「正文正好是 64
# KiB 整数倍」这个边界——这时最后一次数据回调会把输出缓冲正好填满，紧接着的空
# 输入回调到底是「倒输出」还是「读完」，过滤器只能猜；aborted 只发到一半就把
# 连接掐掉，验的是另一头：传输没跑完就不许入库。
DELIVERY = {
    "plain-chunked": dict(cl=False, chunk=16384, delay=0.008, gzip=False),
    "plain-fast": dict(cl=False, chunk=16384, delay=0.0, gzip=False),
    "cl-onewrite": dict(cl=True, chunk=0, delay=0.0, gzip=False),
    "cl-pieces": dict(cl=True, chunk=16384, delay=0.008, gzip=False),
    "gzip-chunked": dict(cl=False, chunk=16384, delay=0.008, gzip=True),
    "exact-multiple": dict(cl=False, chunk=0, delay=0.0, gzip=False,
                           exact=131072),
    "aborted": dict(cl=False, chunk=16384, delay=0.0, gzip=False,
                    abort_after=200000),
}
# 这些形态「不该出现在缓存里」，写进去才是问题。
EXPECT_NO_ENTRY = {"aborted"}


def build_script(name: str) -> bytes:
    """约 600 KB 的合法 JS：首行、末行各留一个标记，中间填变量声明。

    DELIVERY[name] 里有 exact 时，正文补到那个字节数（用来踩 64 KiB 整数倍）。
    """
    cfg = DELIVERY[name]
    head = "window.__head_%s = 1;\n" % name.replace("-", "_")
    tail = "window.__tail_%s = 1;\n" % name.replace("-", "_")
    exact = cfg.get("exact")
    if exact:
        fill = exact - len(head) - len(tail) - 5
        assert fill > 0, exact
        return (head + "/*" + "*" * fill + "*/\n" + tail).encode("ascii")
    parts = [head]
    index = 0
    total = len(head)
    while total < TARGET_PLAIN:
        line = "var v%06d = %d;\n" % (index, index)
        parts.append(line)
        total += len(line)
        index += 1
    parts.append(tail)
    return "".join(parts).encode("ascii")


SCRIPTS = {name: build_script(name) for name in FLAVORS}
SCRIPT_URLS = {
    name: "https://%s/assets/%s/big-%s.js" % (CDN_HOST, VERSION, name)
    for name in FLAVORS
}

PAGE = (
    "<!doctype html>\n<html><head><meta charset=\"utf-8\">"
    "<title>chunked-cache-probe</title></head>\n<body><p>probe</p>\n"
    + "".join("<script src=\"%s\"></script>\n" % SCRIPT_URLS[name] for name in FLAVORS)
    + "</body></html>\n"
).encode("utf-8")

# 服务端实际写到 socket 上的字节数（gzip 那份统计的是压缩后的线上字节）。
SENT = {}
SENT_LOCK = threading.Lock()


def record(path: str, count: int) -> None:
    with SENT_LOCK:
        SENT[path] = SENT.get(path, 0) + count


def flavor_of(path: str):
    for name in FLAVORS:
        if path.startswith("/assets/%s/big-%s.js" % (VERSION, name)):
            return name
    return None


class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def do_GET(self):
        name = flavor_of(self.path)
        if name is None:
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(PAGE)))
            self.end_headers()
            self.wfile.write(PAGE)
            return

        body = SCRIPTS[name]
        cfg = DELIVERY[name]
        self.send_response(200)
        self.send_header("Content-Type", "application/javascript")
        self.send_header("Access-Control-Allow-Origin", "*")

        if cfg["cl"]:
            # 有明确 Content-Length：chunk=0 表示一次写完，否则分次写但不用分块帧。
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            try:
                if cfg["chunk"]:
                    for offset in range(0, len(body), cfg["chunk"]):
                        piece = body[offset:offset + cfg["chunk"]]
                        self.wfile.write(piece)
                        self.wfile.flush()
                        record(self.path, len(piece))
                        time.sleep(cfg["delay"])
                else:
                    self.wfile.write(body)
                    self.wfile.flush()
                    record(self.path, len(body))
            except (BrokenPipeError, ConnectionResetError):
                pass
            return

        # 分块传输：BaseHTTPRequestHandler 不会自动加头，自己按 chunk 格式写。
        payload = gzip.compress(body, 1) if cfg["gzip"] else body
        self.send_header("Transfer-Encoding", "chunked")
        if cfg["gzip"]:
            self.send_header("Content-Encoding", "gzip")
        self.end_headers()
        size = cfg["chunk"] or len(payload)
        for offset in range(0, len(payload), size):
            piece = payload[offset:offset + size]
            try:
                self.wfile.write(b"%X\r\n" % len(piece))
                self.wfile.write(piece + b"\r\n")
                self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                return
            record(self.path, len(piece))
            abort_after = cfg.get("abort_after")
            if abort_after and SENT.get(self.path, 0) >= abort_after:
                # 只发到一半就掐掉连接：没有结束块，浏览器侧是
                # ERR_INCOMPLETE_CHUNKED_ENCODING。这条绝不能进缓存。
                try:
                    self.connection.shutdown(socket.SHUT_RDWR)
                except OSError:
                    pass
                self.close_connection = True
                return
            time.sleep(cfg["delay"])
        try:
            self.wfile.write(b"0\r\n\r\n")
            self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *_args):
        pass


def start_server(work: Path):
    cert = work / "cert.pem"
    key = work / "key.pem"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(key), "-out", str(cert), "-days", "1",
         "-subj", "/CN=%s" % GAME_HOST,
         "-addext", "subjectAltName=DNS:%s,DNS:%s" % (GAME_HOST, CDN_HOST)],
        check=True, capture_output=True)
    server = ThreadingHTTPServer(("127.0.0.1", 443), Handler)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    server.socket = context.wrap_socket(server.socket, server_side=True)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server


def wait_for(predicate, timeout=60, what="condition"):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.2)
    raise TimeoutError("Timed out waiting for %s" % what)


def close_windows(pid):
    user32 = ctypes.WinDLL("user32")
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                                ctypes.POINTER(wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    windows = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            name = ctypes.create_unicode_buffer(256)
            user32.GetClassNameW(hwnd, name, 256)
            if name.value.startswith("Qt"):
                windows.append(hwnd)
        return True

    user32.EnumWindows(visit, 0)
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)
    return bool(windows)


def managed_root(run: Path) -> Path:
    return run / "Grancypher/Cache/ManagedResources"


def stats_path(run: Path) -> Path:
    return managed_root(run) / "cache-host-stats.json"


def stats(run: Path, attempts: int = 6):
    """读宿主计数，容忍「宿主正在写」这一瞬间。

    外壳用 CREATE_ALWAYS + FILE_SHARE_READ 重写这个文件：读的一方多数时候没事，
    但正好撞上它重建的那几毫秒就会拿到空文件或半个 JSON。以前这里直接 json.loads，
    于是探针在**功能其实正常**的时候报一条和缓存无关的崩溃。重试几次，实在拿不到
    再交空字典，让调用方按「计数没长」判定，而不是把读取失败算成问题。
    """
    path = stats_path(run)
    last = None
    for _ in range(attempts):
        try:
            return json.loads(path.read_text(encoding="utf-8"))
        except FileNotFoundError:
            return {}
        except (OSError, ValueError) as exc:
            last = exc
            time.sleep(0.5)
    print("stats 读不到（%s）：%s" % (path, last))
    return {}


def stats_text(run: Path) -> str:
    """给日志用的一行原文，读不到就说读不到，别把整趟跑挂。"""
    path = stats_path(run)
    if not path.exists():
        return "无"
    try:
        return path.read_text(encoding="utf-8")
    except (OSError, ValueError) as exc:
        return "读不到: %s" % exc


def cache_entries(run: Path):
    """sidecar 的 Url -> {正文实际字节数, sidecar 记的 Length}。"""
    found = {}
    root = managed_root(run)
    if not root.exists():
        return found
    for sidecar in sorted(root.glob("*/*.json")):
        try:
            data = json.loads(sidecar.read_text(encoding="utf-8"))
        except Exception as exc:  # noqa: BLE001
            continue
        body_path = Path(str(sidecar)[:-len(".json")] + ".body")
        found[data.get("Url", "")] = {
            "body_bytes": body_path.stat().st_size if body_path.exists() else None,
            "length": data.get("Length"),
            "sha": (data.get("Sha256") or "")[:12],
            "stored_at": data.get("StoredAt"),
        }
    return found


def debug_port(log: Path):
    if not log.exists():
        return None
    text = log.read_text(encoding="utf-8", errors="replace")
    marker = "调试端口: "
    idx = text.rfind(marker)
    if idx < 0:
        return None
    digits = ""
    for ch in text[idx + len(marker):]:
        if ch.isdigit():
            digits += ch
        else:
            break
    return int(digits) if digits else None


def page_snapshot(run: Path):
    """经 CDP 从活的页面读：每份脚本的标记 + resource timing。"""
    port = debug_port(run / "grancypher_host.log")
    if not port:
        return {"error": "日志里读不到调试端口"}
    try:
        targets = CDP.list_targets(port)
    except Exception as exc:  # noqa: BLE001
        return {"error": "列 target 失败: %s" % exc}
    page = next((t for t in targets if t.get("type") == "page"
                 and str(t.get("url", "")).startswith("https://" + GAME_HOST)), None)
    if not page or not page.get("webSocketDebuggerUrl"):
        return {"error": "没有游戏域页面 target",
                "targets": [str(t.get("url"))[:60] for t in targets]}

    marker_js = ", ".join(
        "\"%s\": {head: window.__head_%s === 1, tail: window.__tail_%s === 1}"
        % (name, name.replace("-", "_"), name.replace("-", "_"))
        for name in FLAVORS)
    expression = (
        "({markers: {%s}, resources: performance.getEntriesByType('resource')"
        ".filter(function(r){return r.name.indexOf('big-') > 0})"
        ".map(function(r){return {n: r.name.slice(-32), enc: r.encodedBodySize,"
        "dec: r.decodedBodySize, dur: +(r.responseEnd - r.startTime).toFixed(0)}}),"
        "error: window.__probeError || null})" % marker_js)
    try:
        with CDP(page["webSocketDebuggerUrl"]) as cdp:
            result = cdp.send("Runtime.evaluate",
                              {"expression": expression, "returnByValue": True,
                               "awaitPromise": False})
    except Exception as exc:  # noqa: BLE001
        return {"error": "Runtime.evaluate 失败: %s" % exc}
    if "exceptionDetails" in result:
        return {"error": json.dumps(result["exceptionDetails"])[:300]}
    return result.get("result", {}).get("value") or {}


def run_host(binary: Path, run: Path):
    env = dict(os.environ, LOCALAPPDATA=str(run))
    switches = [
        "--host-resolver-rules=MAP %s 127.0.0.1,MAP %s 127.0.0.1" % (GAME_HOST, CDN_HOST),
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    log = run / "grancypher_host.log"

    def text():
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (run / "stderr.log").open("a", encoding="utf-8") as output:
        process = subprocess.Popen([str(binary), "--profile", "ChunkedProbe", *switches],
                                   cwd=run, env=env, stdout=output, stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "托管缓存已启用" in text(), what="cache enabled")
            wait_for(lambda: "主窗格主框架加载完成" in text(), what="page load")
            yield process, text
        finally:
            if process.poll() is None:
                close_windows(process.pid)
            try:
                process.wait(timeout=25)
            finally:
                if process.poll() is None:
                    subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                                   capture_output=True)


def main() -> int:
    binary = Path(os.environ.get("GRANCYPHER_PROBE_BINARY",
                                str(ROOT / "harness/out/grancypher_qt.exe")))
    assert binary.exists(), "Build the Qt host first: %s" % binary
    run = Path(tempfile.mkdtemp(prefix="grancypher_chunked_cache_"))
    server = start_server(run)
    lines = ["binary: %s" % binary]
    problems = []
    try:
        profile = run / "Grancypher/Profiles/ChunkedProbe"
        profile.mkdir(parents=True)
        (profile / "settings.json").write_text(json.dumps({
            "HomeUrl": "https://%s/" % GAME_HOST,
            "CheckForUpdatesOnStartup": False,
            "AutoCropGameContentOnPageLoad": False,
            "HidePageScrollbars": True,
            "RuntimeLogEnabled": True,
            "LocalCacheEnabled": True,
            "MemoryCacheEnabled": False,
            "PagePrefetchEnabled": False,
            "DependencyPrefetchEnabled": False,
        }), encoding="utf-8")

        snapshots = {}
        # 第一遍：走网络，采集落盘。第二遍：同一份缓存直接命中，看页面是否被执行到
        # 最后一行——缓存被写坏时，这里才会真的坏给用户看。
        for phase in ("capture", "reuse"):
            for _process, _text in run_host(binary, run):
                if phase == "capture":
                    # 该入库的档位必须**全部**落盘再进第二遍：晚写一条，第二遍
                    # 就会在它还没到位时去请求，把「写得晚」误报成「命不中」。
                    want = len(FLAVORS) - len(EXPECT_NO_ENTRY)
                    try:
                        wait_for(lambda: len(cache_entries(run)) >= want,
                                 timeout=60, what="cache entries")
                    except TimeoutError as exc:
                        # 该入库的档位少一条就是问题，不再退档：早先这里允许
                        # 「边界档可能没入库」，结果 60 秒只等到 5 条也算通过，
                        # 把判定不稳定性藏掉了。
                        lines.append("capture: %s" % exc)
                        problems.append("capture: 60 秒内只等到 %d 条（应为 %d 条）" % (
                            len(cache_entries(run)), want))
                    time.sleep(2.0)
                else:
                    # 命中计数长出来了才算真的从缓存回；再看页面。边界档可能没
                    # 入库，所以按「盘上确实有几条」来等。
                    try:
                        wait_for(lambda: stats(run).get("Hits", 0) >= len(cache_entries(run)),
                                 timeout=45, what="cache hits")
                    except (TimeoutError, FileNotFoundError) as exc:
                        lines.append("reuse: %s" % exc)
                    time.sleep(1.5)
                snapshots[phase] = page_snapshot(run)
            if snapshots.get(phase, {}).get("error"):
                lines.append("%s 页面读取失败: %s" % (phase, snapshots[phase]["error"]))

        cache = cache_entries(run)
        lines.append("")
        lines.append("服务端发出 / 缓存落盘 / 页面是否执行到末行（正文约 %d 字节）：" %
                     TARGET_PLAIN)
        for name in FLAVORS:
            expected = len(SCRIPTS[name])
            wire = SENT.get("/assets/%s/big-%s.js" % (VERSION, name), 0)
            entry = cache.get(SCRIPT_URLS[name]) or {}
            cap = (snapshots.get("capture", {}).get("markers") or {}).get(name) or {}
            use = (snapshots.get("reuse", {}).get("markers") or {}).get(name) or {}
            lines.append("  %-14s want=%-7d wire=%-8d body=%-8s sidecar=%-8s "
                         "网络=%s%s 缓存=%s%s" % (
                             name, expected, wire, entry.get("body_bytes"),
                             entry.get("length"),
                             "H" if cap.get("head") else "-",
                             "T" if cap.get("tail") else "-",
                             "H" if use.get("head") else "-",
                             "T" if use.get("tail") else "-"))
            if name in EXPECT_NO_ENTRY:
                if entry:
                    problems.append("%s: 传输被掐断了却还是写进缓存（body=%s）" % (
                        name, entry.get("body_bytes")))
                else:
                    lines.append("    ^ 未入库（传输没跑完，正是应该的样子）")
            elif not entry:
                # 每一档都必须入库：判定不再依赖过滤器对「读没读到收尾」的猜测
                # （那会让正好是输出缓冲整数倍的正文随机漏写），漏写一条就是回归。
                problems.append("%s: 没有写入缓存条目" % name)
            elif entry.get("body_bytes") != expected or entry.get("length") != expected:
                problems.append("%s: 缓存正文不完整（body=%s sidecar=%s 应为 %d）" % (
                    name, entry.get("body_bytes"), entry.get("length"), expected))
            else:
                for label, marker in (("网络", cap), ("缓存", use)):
                    if marker and not (marker.get("head") and marker.get("tail")):
                        problems.append("%s: %s回页面没执行到末行（head=%s tail=%s）" % (
                            name, label, marker.get("head"), marker.get("tail")))
        # 判定过程本身也要断言：日志里那行「采集定稿」说清了入库/拒收各自的
        # 两路证据，光看盘上结果分不出「判对了」和「碰巧没写坏」。
        try:
            host_log = (run / "grancypher_host.log").read_text(
                encoding="utf-8", errors="replace")
        except FileNotFoundError:
            host_log = ""
        verdicts = {}
        for raw in host_log.splitlines():
            if "采集定稿" not in raw:
                continue
            for name in FLAVORS:
                if ("big-%s.js" % name) in raw:
                    verdicts.setdefault(name, []).append(raw.strip())
        lines.append("")
        lines.append("采集定稿日志（判定只看请求状态 + 字节账；过滤器那句「收尾」只记录）：")
        for name in FLAVORS:
            got = verdicts.get(name) or []
            lines.append("  %-14s %s" % (
                name, " ".join("入库" if "入库" in v else "拒收" for v in got) or "无"))
            if name in EXPECT_NO_ENTRY:
                if not got:
                    problems.append("%s: 日志里没有它的定稿记录" % name)
                for line in got:
                    if "入库" in line:
                        problems.append("%s: 传输被掐断却还是判成入库：%s" % (name, line))
                    elif "请求状态=4" not in line:
                        problems.append("%s: 拒收原因不是请求状态 4：%s" % (name, line))
            else:
                for line in got:
                    if "拒收" in line:
                        problems.append("%s: 完整传输被拒收（判定不稳定）：%s" % (
                            name, line))
                if not any("入库" in line for line in got):
                    problems.append("%s: 没有「入库」的定稿记录" % name)
        expired = [raw.strip() for raw in host_log.splitlines()
                   if "等不到请求结束" in raw]
        if expired:
            problems.append("请求结束信号丢了 %d 次：%s" % (
                len(expired), expired[0]))
        lines.append("")
        lines.append("capture markers: %s" % json.dumps(
            snapshots.get("capture", {}).get("markers")))
        lines.append("reuse markers:   %s" % json.dumps(
            snapshots.get("reuse", {}).get("markers")))
        lines.append("stats: %s" % stats_text(run))
    finally:
        server.shutdown()

    body = "\n".join(lines)
    out = ROOT / "harness/out/chunked-cache-probe.log"
    out.write_text("artifacts: %s\nproblems: %s\n%s\n" % (
        run, json.dumps(problems, ensure_ascii=False), body), encoding="utf-8")
    print(body.encode("ascii", "replace").decode("ascii"))
    print("\nPROBLEMS: %d" % len(problems))
    for problem in problems:
        print(" - " + problem.encode("ascii", "replace").decode("ascii"))
    print("full output: %s" % out)
    print("artifacts: %s" % run)
    return 1 if problems else 0


if __name__ == "__main__":
    raise SystemExit(main())
