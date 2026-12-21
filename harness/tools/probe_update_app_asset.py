"""K regression: app-only update assets selected by CEF runtime key.

The client reads `libcef.dll` ProductVersion, derives a runtime key
(`156.0.8078.48`), and prefers `Grancypher-App-<tag>-cef<key>-win-x64.zip`
over the full package. The fixture serves a full zip that carries different
CEF files, so the probe can prove which archive was applied:

  match     app asset key matches    -> app zip applied, CEF untouched
  mismatch  app asset key differs    -> full zip applied
  missing   no app asset             -> full zip applied

Usage: python harness/tools/probe_update_app_asset.py [match|mismatch|missing]
"""
import ctypes
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile
import threading
import time
import zipfile
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "harness/out"
BINARY = OUT / "grancypher_qt.exe"
LIBCEF = OUT / "libcef.dll"
MARKER = OUT / "unins000.exe"
MINGW = Path("C:/Qt/Tools/mingw1310_64/bin/g++.exe")
TAG = "v99.0.0"
ARCH = "x64"
PROFILE = "AppAsset"

STUB_SOURCE = r"""
#define UNICODE
#include <windows.h>
#include <string>
static void WriteMarker(const std::string& text) {
  HANDLE file = CreateFileA("relaunched.txt", GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(file, text.data(), (DWORD)text.size(), &written, nullptr);
    CloseHandle(file);
  }
}
int APIENTRY wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  std::string text = "__TAG__ v2 | ";
  text += GetCommandLineA();
  WriteMarker(text);
  return 0;
}
"""


class Handler(BaseHTTPRequestHandler):
    release = b""
    asset = b""
    downloads = []

    def do_GET(self):
        if self.path == "/latest":
            body, kind = Handler.release, "application/json"
        elif self.path == "/selected.zip":
            Handler.downloads.append(self.path)
            body, kind = Handler.asset, "application/octet-stream"
        else:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", kind)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *_args):
        pass


def wait_for(predicate, timeout=90, what="condition"):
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
    user32.EnumWindows.argtypes = [callback_type, wintypes.LPARAM]
    windows = []

    @callback_type
    def visit(hwnd, _):
        owner = wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd, ctypes.byref(owner))
        if owner.value == pid:
            windows.append(hwnd)
        return True

    user32.EnumWindows(visit, 0)
    for hwnd in windows:
        user32.PostMessageW(hwnd, 0x0010, 0, 0)


def compile_stub(tag, output):
    source_path = output.with_suffix(".cc")
    source_path.write_text(STUB_SOURCE.replace("__TAG__", tag),
                           encoding="utf-8")
    subprocess.run(
        [str(MINGW), "-O2", "-static", "-mwindows", "-municode", "-o",
         str(output), str(source_path)],
        check=True, capture_output=True)


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def cef_runtime_key():
    script = ("(Get-Item -LiteralPath '" + str(LIBCEF) +
              "').VersionInfo.ProductVersion")
    result = subprocess.run(
        ["powershell", "-NoProfile", "-Command", script],
        check=True, capture_output=True, text=True)
    product_version = result.stdout.strip()
    match = re.search(r"(?i)chromium-([0-9]+(?:\.[0-9]+){2,})",
                      product_version)
    if match is None:
        match = re.match(r"^([0-9]+(?:\.[0-9]+){2,})", product_version)
    assert match is not None, product_version
    return product_version, match.group(1)


def make_zip(path, folder, files):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(f"{folder}/{name}", data)
    return path.read_bytes()


def build_release(app_name, app_data, full_name, full_data):
    assets = []
    for name, data in ((app_name, app_data), (full_name, full_data)):
        if name is None:
            continue
        assets.append({
            "name": name,
            "browser_download_url":
                f"https://github.com/rawlkian/grancypher-release/releases/"
                f"download/{TAG}/{name}",
            "digest": "sha256:" + sha256_bytes(data),
            "size": len(data),
        })
    Handler.release = json.dumps({
        "draft": False,
        "prerelease": False,
        "tag_name": TAG,
        "body": "app asset fixture",
        "assets": assets,
    }).encode("utf-8")


def main():
    mode = sys.argv[1] if len(sys.argv) > 1 else "match"
    assert mode in ("match", "mismatch", "missing"), mode
    assert BINARY.exists(), "Build the Qt host first"
    assert LIBCEF.exists(), "libcef.dll missing from harness/out"
    assert MINGW.exists(), f"MinGW not found: {MINGW}"
    assert not MARKER.exists(), (
        f"{MARKER} exists; this probe covers the portable/installed-by-copy "
        "branch only")

    product_version, key = cef_runtime_key()
    wrong_key = "0.0.0.0"
    work = Path(tempfile.mkdtemp(prefix=f"grancypher_update_app_{mode}_"))
    app_stub = work / "app_v2.exe"
    full_stub = work / "full_v2.exe"
    compile_stub("app", app_stub)
    compile_stub("full", full_stub)

    # The installed tree: old exe, old alias and CEF files that must survive
    # an app-only update.
    sandbox = work / "install dir"
    sandbox.mkdir()
    (sandbox / "Grancypher.exe").write_bytes(b"old grancypher")
    (sandbox / "grancypher_qt.exe").write_bytes(b"old alias")
    (sandbox / "libcef.dll").write_bytes(b"cef-old" * 128)
    (sandbox / "icudtl.dat").write_bytes(b"icu-old" * 64)
    cef_before = sha256_file(sandbox / "libcef.dll")
    icu_before = sha256_file(sandbox / "icudtl.dat")

    app_folder = f"Grancypher-App-{TAG}-cef{key}-win-{ARCH}"
    app_name = f"{app_folder}.zip"
    app_data = make_zip(work / app_name, app_folder,
                        {"Grancypher.exe": app_stub.read_bytes()})

    full_folder = f"Grancypher-{TAG}-Portable-win-{ARCH}"
    full_name = f"{full_folder}.zip"
    full_data = make_zip(work / full_name, full_folder, {
        "Grancypher.exe": full_stub.read_bytes(),
        "libcef.dll": b"cef-new" * 128,
        "icudtl.dat": b"icu-new" * 64,
    })

    if mode == "match":
        selected_name, selected_data = app_name, app_data
    elif mode == "mismatch":
        selected_name, selected_data = full_name, full_data
        app_name = f"Grancypher-App-{TAG}-cef{wrong_key}-win-{ARCH}.zip"
        app_data = make_zip(work / app_name, app_name[:-4],
                            {"Grancypher.exe": app_stub.read_bytes()})
    else:
        selected_name, selected_data = full_name, full_data
        app_name, app_data = None, None

    build_release(app_name, app_data, full_name, full_data)
    Handler.asset = selected_data
    Handler.downloads = []
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]

    run = Path(tempfile.mkdtemp(prefix="grancypher_update_app_profile_"))
    profile_dir = run / f"Grancypher/Profiles/{PROFILE}"
    profile_dir.mkdir(parents=True)
    (profile_dir / "settings.json").write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>Updater fixture</title>",
        "CheckForUpdatesOnStartup": False,
        "AccelerateUpdateDownloads": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
    }), encoding="utf-8")

    log = run / "grancypher_host.log"
    env = dict(
        os.environ,
        LOCALAPPDATA=str(run),
        GRANCYPHER_DISABLE_GPU="1",
        GRANCYPHER_UPDATE_API=f"http://127.0.0.1:{port}/latest",
        GRANCYPHER_UPDATE_ASSET_URL=f"http://127.0.0.1:{port}/selected.zip",
        GRANCYPHER_UPDATE_TARGET=str(sandbox),
        GRANCYPHER_UPDATE_TEST="apply",
    )
    process = None
    try:
        with (run / "stderr.log").open("w", encoding="utf-8") as output:
            process = subprocess.Popen(
                [str(BINARY), "--profile", PROFILE,
                 "--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1",
                 "--ignore-certificate-errors", "--no-proxy-server"],
                cwd=run, env=env, stdout=output, stderr=output,
                creationflags=subprocess.CREATE_NO_WINDOW)

            def text():
                return log.read_text(encoding="utf-8", errors="replace") \
                    if log.exists() else ""

            wait_for(lambda: "更新包已下载并校验" in text(),
                     what="payload download")
            wait_for(lambda: "已启动更新脚本" in text(),
                     what="apply script start")
            wait_for(lambda: "启动检查更新" in text(), what="host log")
            wait_for(lambda: process.poll() is not None, timeout=60,
                     what="host exit")
            assert process.returncode == 0, \
                f"host exited 0x{process.returncode & 0xffffffff:08x}"
            wait_for(lambda: (sandbox / "relaunched.txt").is_file(),
                     what="relaunched stub")

            host_text = text()
            assert f"本地 CEF {key}" in host_text, host_text[-2000:]
            assert f"（{len(selected_data)} 字节）" in host_text, \
                host_text[-2000:]
            if mode == "match":
                assert "使用程序包" in host_text, host_text[-2000:]
            else:
                assert "使用全量包" in host_text, host_text[-2000:]
            assert Handler.downloads == ["/selected.zip"], Handler.downloads

            relaunched = (sandbox / "relaunched.txt").read_text(
                encoding="utf-8", errors="replace")
            expected_tag = "app" if mode == "match" else "full"
            assert f"{expected_tag} v2" in relaunched, relaunched
            assert "--profile" in relaunched, relaunched
            assert PROFILE in relaunched, relaunched

            installed = sha256_file(sandbox / "Grancypher.exe")
            if mode == "match":
                assert installed == sha256_bytes(app_stub.read_bytes())
                assert sha256_file(sandbox / "libcef.dll") == cef_before
                assert sha256_file(sandbox / "icudtl.dat") == icu_before
            else:
                assert installed == sha256_bytes(full_stub.read_bytes())
                assert sha256_file(sandbox / "libcef.dll") == \
                    sha256_bytes(b"cef-new" * 128)
                assert sha256_file(sandbox / "icudtl.dat") == \
                    sha256_bytes(b"icu-new" * 64)

            alias = sandbox / "grancypher_qt.exe"
            assert alias.is_file(), "old executable alias disappeared"
            assert sha256_file(alias) == installed, \
                "alias still points at the previous executable"

            print(f"PASS: {mode} -> "
                  f"{'app' if mode == 'match' else 'full'} package applied")
            print("  cef key:", key, "from", product_version)
            print("  asset:", selected_name, f"({len(selected_data)} bytes)")
            print("  relaunched:", relaunched)
            print("Artifacts:", work)
            print("Profile run:", run)
        server.shutdown()
    finally:
        server.shutdown()
        if process is not None and process.poll() is None:
            close_window(process.pid)
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(process.pid),
                                "/T", "/F"], capture_output=True)
        print("Log:", log)


if __name__ == "__main__":
    main()