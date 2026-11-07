"""I1-I8 regression: managed static-resource cache capture and reuse.

Serves a local HTTPS page whose two sub-resources point at the real CDN host
name with a versioned path, maps that host (and the game host) to loopback via
--host-resolver-rules, loads the page twice in the same isolated profile, and
checks that:

  1. first run writes both bodies and sidecars under ManagedResources/<2hex>/;
  2. first run records the misses/writes in cache-host-stats.json;
  3. second run serves both resources from the cache (hits/bytes_served grow)
     without rewriting them.

The fake CDN host is resolved to 127.0.0.1 and the server listens on 443,
because cache eligibility requires the default https port. Isolated
LOCALAPPDATA and working directory only; real profiles are never touched.

Usage: python harness/tools/probe_managed_cache.py
"""
import ctypes
from ctypes import wintypes
import json
import os
import ssl
import subprocess
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

CDN_HOST = "prd-game-a1-granbluefantasy.akamaized.net"
GAME_HOST = "game.granbluefantasy.jp"
VERSION = "1793359240"
SCRIPT_URL = f"https://{CDN_HOST}/assets/{VERSION}/parity-test.js"
IMAGE_URL = f"https://{CDN_HOST}/assets/{VERSION}/parity.png"

SCRIPT_BODY = (
    "// managed-cache parity probe\n"
    "window.__grancypherCacheProbe = 'parity-test';\n"
).encode("utf-8")

# 1x1 transparent PNG.
IMAGE_BODY = bytes.fromhex(
    "89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c4"
    "890000000d49444154789c6360000000020001e221bc330000000049454e44ae"
    "426082")

PAGE = f"""<!doctype html>
<html><head><meta charset="utf-8"><title>cache-probe</title></head>
<body><p>managed cache probe</p>
<script src="{SCRIPT_URL}"></script>
<img src="{IMAGE_URL}" width="1" height="1">
</body></html>
""".encode("utf-8")


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path.startswith(f"/assets/{VERSION}/parity-test.js"):
            body, content_type = SCRIPT_BODY, "application/javascript"
        elif self.path.startswith(f"/assets/{VERSION}/parity.png"):
            body, content_type = IMAGE_BODY, "image/png"
        else:
            body, content_type = PAGE, "text/html; charset=utf-8"
        self.send_response(200)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Access-Control-Allow-Origin", "*")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


def start_server(work: Path):
    cert = work / "cert.pem"
    key = work / "key.pem"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(key), "-out", str(cert), "-days", "1",
         "-subj", f"/CN={GAME_HOST}",
         "-addext", f"subjectAltName=DNS:{GAME_HOST},DNS:{CDN_HOST}"],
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
    raise TimeoutError(f"Timed out waiting for {what}")


def close_window(pid):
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
    assert windows, "No Qt window to close"
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)


def managed_root(run: Path):
    # E5：ManagedResources 挂在独立缓存目录下，默认所有配置共用。
    return run / "Grancypher/Cache/ManagedResources"


def stats(run: Path, attempts: int = 6):
    """Read the host counters, tolerating the instant the host rewrites the file.

    外壳用 CREATE_ALWAYS 重建这个文件，正好撞上那几毫秒会读到半个 JSON。以前这里
    直接 json.loads，探针于是在功能正常时报一条和缓存无关的错——重试几次，实在拿不
    到再交空字典，让调用方按「计数没长」判定。
    """
    path = managed_root(run) / "cache-host-stats.json"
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


def cache_files(run: Path):
    root = managed_root(run)
    return sorted(root.glob("*/*.body")), sorted(root.glob("*/*.json"))


def run_host(binary: Path, run: Path, log: Path):
    env = dict(os.environ, LOCALAPPDATA=str(run))
    switches = [
        f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1,"
        f"MAP {CDN_HOST} 127.0.0.1",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]

    def text(check_running=True):
        if check_running and process.poll() is not None:
            raise RuntimeError(
                f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
        return log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""

    with (run / "stderr.log").open("a", encoding="utf-8") as output:
        process = subprocess.Popen([str(binary), "--profile", "ParitySmoke",
                                    *switches],
                                   cwd=run, env=env, stdout=output, stderr=output,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            wait_for(lambda: "托管缓存已启用" in text(), what="cache enabled")
            wait_for(lambda: "主窗格主框架加载完成" in text(), what="page load")
            yield process, text
        finally:
            if process.poll() is None:
                close_window(process.pid)
            try:
                assert process.wait(timeout=20) == 0, "non-zero exit"
            finally:
                if process.poll() is None:
                    subprocess.run(["taskkill", "/PID", str(process.pid),
                                    "/T", "/F"], capture_output=True)


def main():
    # GRANCYPHER_PROBE_BINARY：用另一个二进制跑同一条回归（比如还没重新链接
    # 正式产物时，先验证 grancypher_probe.exe）。
    binary = Path(os.environ.get("GRANCYPHER_PROBE_BINARY",
                                 str(ROOT / "harness/out/grancypher_qt.exe")))
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_managed_cache_"))
    server = start_server(run)
    try:
        profile = run / "Grancypher/Profiles/ParitySmoke"
        profile.mkdir(parents=True)
        (profile / "settings.json").write_text(json.dumps({
            "HomeUrl": f"https://{GAME_HOST}/",
            "CheckForUpdatesOnStartup": False,
            "AutoCropGameContentOnPageLoad": False,
            "HidePageScrollbars": True,
            "RuntimeLogEnabled": True,
            "LocalCacheEnabled": True,
            "MemoryCacheEnabled": False,
            "PagePrefetchEnabled": False,
            "DependencyPrefetchEnabled": False,
        }), encoding="utf-8")
        log = run / "grancypher_host.log"

        # Run 1: capture. Wait until both bodies and sidecars are on disk.
        for _process, text in run_host(binary, run, log):
            wait_for(lambda: len(cache_files(run)[0]) >= 2, what="two cache bodies")
            wait_for(lambda: len(cache_files(run)[1]) >= 2, what="two sidecars")
            bodies, sidecars = cache_files(run)
            urls = set()
            for sidecar in sidecars:
                data = json.loads(sidecar.read_text(encoding="utf-8"))
                urls.add(data.get("Url", ""))
            assert SCRIPT_URL in urls and IMAGE_URL in urls, urls
            sizes = {p.stat().st_size for p in bodies}
            assert len(SCRIPT_BODY) in sizes and len(IMAGE_BODY) in sizes, sizes
            assert "托管缓存目录不可用" not in text(), "cache directory unavailable"
        first = stats(run)
        assert first.get("Writes", 0) >= 2, first
        assert first.get("Misses", 0) >= 2, first
        assert first.get("BytesWritten", 0) >= len(SCRIPT_BODY) + len(IMAGE_BODY), first

        # Run 2: reuse. Cache files must stay put and the cumulative counters
        # must show hits served from disk.
        for _process, _text in run_host(binary, run, log):
            wait_for(lambda: stats(run).get("Hits", 0) >= 2, timeout=90,
                     what="cache hits")
        second = stats(run)
        assert second.get("Hits", 0) >= 2, second
        assert second.get("BytesServed", 0) >= len(SCRIPT_BODY) + len(IMAGE_BODY), second
        bodies, sidecars = cache_files(run)
        assert len(bodies) >= 2 and len(sidecars) >= 2, (bodies, sidecars)

        print("PASS: managed cache capture + reuse")
        print("stats:", json.dumps(second, sort_keys=True))
    finally:
        server.shutdown()
        print("Artifacts:", run)
        print("Log:", run / "grancypher_host.log")


if __name__ == "__main__":
    main()
