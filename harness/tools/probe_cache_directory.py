"""E5 regression: independent cache directory + migration.

Checks three things end to end on an isolated LOCALAPPDATA:

  1. A profile whose settings.json sets CacheDirectory uses that directory for
     both the kernel disk cache (--disk-cache-dir -> <dir>/Default/Cache) and
     the managed resource cache (<dir>/ManagedResources); the profile directory
     no longer gets a Default/Cache.
  2. A scheduled copy (PendingCacheSource/PendingCacheTarget in
     <profile>.location.json) is completed by the --migrate-data helper:
     files are copied, settings.json CacheDirectory is rewritten, pending
     fields are cleared, and the source cache is kept.
  3. The next normal launch writes --disk-cache-dir pointing at the new
     directory.

Usage: python harness/tools/probe_cache_directory.py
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
GAME_HOST = "game.granbluefantasy.jp"
PAGE = b"<!doctype html><html><body>cache-directory-probe</body></html>"


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Content-Length", str(len(PAGE)))
        self.end_headers()
        self.wfile.write(PAGE)

    def log_message(self, *_args):
        pass


def start_server(work: Path):
    cert, key = work / "cert.pem", work / "key.pem"
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey", "rsa:2048", "-nodes",
         "-keyout", str(key), "-out", str(cert), "-days", "1",
         "-subj", f"/CN={GAME_HOST}",
         "-addext", f"subjectAltName=DNS:{GAME_HOST}"],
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
    callback_type = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND,
                                       wintypes.LPARAM)
    user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                    wintypes.WPARAM, wintypes.LPARAM]
    user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND,
                                                ctypes.POINTER(wintypes.DWORD)]
    user32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR,
                                     ctypes.c_int]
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


def run_host(binary: Path, run: Path, log: Path, profile: str):
    env = dict(os.environ, LOCALAPPDATA=str(run))
    switches = [
        f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1",
        "--ignore-certificate-errors",
        "--no-proxy-server",
    ]
    # 主机日志固定写到工作目录的 grancypher_host.log，且跨启动追加。
    # 只看本次启动新写入的部分，否则第二次启动会命中上一次的
    # 「页面加载完成」，窗口还在初始化就被关掉。
    offset = log.stat().st_size if log.exists() else 0

    def text(check_running=True):
        if check_running and process.poll() is not None:
            raise RuntimeError(
                f"Host exited early: 0x{process.returncode & 0xffffffff:08x}")
        if not log.exists():
            return ""
        with log.open("rb") as stream:
            stream.seek(offset)
            return stream.read().decode("utf-8", "replace")

    with (run / "stderr.log").open("a", encoding="utf-8") as output:
        process = subprocess.Popen(
            [str(binary), "--profile", profile, *switches],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)
        try:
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
    binary = ROOT / "harness/out/grancypher_qt.exe"
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_cache_directory_"))
    data = run / "Grancypher"
    profile_dir = data / "Profiles/CacheDirSmoke"
    profile_dir.mkdir(parents=True)
    old_cache = run / "OldCache"
    new_cache = run / "NewCache"
    (old_cache / "ManagedResources/ab").mkdir(parents=True)
    (old_cache / "ManagedResources/ab/deadbeef.body").write_bytes(b"body")
    (old_cache / "Default/Cache/Cache_Data").mkdir(parents=True)
    (old_cache / "Default/Cache/Cache_Data/data_0").write_bytes(b"disk")
    settings_path = profile_dir / "settings.json"
    settings_path.write_text(json.dumps({
        "HomeUrl": f"https://{GAME_HOST}/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
        "CacheDirectory": str(old_cache),
    }), encoding="utf-8")
    log = run / "grancypher_host.log"
    server = start_server(run)
    try:
        # 1. Host uses the configured directory for both caches.
        for _process, _text in run_host(binary, run, log, "CacheDirSmoke"):
            wait_for(lambda: (old_cache / "Default/Cache/Cache_Data").is_dir(),
                     what="disk cache under CacheDirectory")
        assert (old_cache / "ManagedResources").is_dir()
        assert not (profile_dir / "Default/Cache").exists(), \
            "kernel cache leaked into the profile directory"

        # 2. Schedule a copy the way the settings dialog does, then let the
        #    migration helper perform it.
        (data / "Profiles/CacheDirSmoke.location.json").write_text(json.dumps({
            "Directory": None, "DisplayName": None, "PendingDirectory": None,
            "PendingMode": 0, "CookiesCoLocated": False,
            "PendingCacheSource": str(old_cache),
            "PendingCacheTarget": str(new_cache),
        }), encoding="utf-8")
        env = dict(os.environ, LOCALAPPDATA=str(run))
        helper = subprocess.run(
            [str(binary), "--profile", "CacheDirSmoke", "--migrate-data",
             "--wait-for-pid", "999999"],
            cwd=run, env=env, capture_output=True, text=True,
            creationflags=subprocess.CREATE_NO_WINDOW, timeout=120)
        assert helper.returncode == 0, helper.stderr
        assert (new_cache / "ManagedResources/ab/deadbeef.body").read_bytes() == b"body"
        # 内核退出时会重写 Cache_Data 分片，只验证文件被复制过去。
        assert (new_cache / "Default/Cache/Cache_Data/data_0").is_file()
        assert old_cache.exists(), "migration keeps the source cache"
        settings = json.loads(settings_path.read_text(encoding="utf-8"))
        assert settings["CacheDirectory"] == str(new_cache), settings
        location = json.loads(
            (data / "Profiles/CacheDirSmoke.location.json").read_text(
                encoding="utf-8"))
        assert location["PendingCacheSource"] is None
        assert location["PendingCacheTarget"] is None

        # 3. A fresh launch passes the new directory to the kernel.
        for _process, text in run_host(binary, run, log, "CacheDirSmoke"):
            wait_for(lambda: "--disk-cache-dir=" + str(new_cache) in text(),
                     what="new --disk-cache-dir")
        print("PASS: cache directory wiring + migration")
        print("cache dir:", new_cache)
    finally:
        server.shutdown()
        print("Artifacts:", run)
        print("Log:", log)


if __name__ == "__main__":
    main()
