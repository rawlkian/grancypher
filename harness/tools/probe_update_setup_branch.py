"""K regression: the installed (Setup.exe) update branch.

`probe_dual_pane_fit.py`-style local fixture for updates. The host decides
between Setup and Portable by looking for `unins000.exe` next to the running
executable. This probe temporarily creates that marker in the build output,
serves a stub "Setup" executable from a local HTTP server, and points
`GRANCYPHER_UPDATE_TARGET` at a sandbox install directory so nothing real is
replaced.

The stub Setup behaves like an installer: on `/DIR=...` (quoted or bare) it
copies itself over the sandbox `grancypher_qt.exe` and records its arguments;
when relaunched with `--profile` it writes `relaunched.txt`. The sandbox path
contains a space so the probe also covers PowerShell's quote stripping. That
lets the probe assert the whole path: installer detection, plan.Installer=true,
silent arguments, exit-code handling and restart with the same profile.

Uses isolated LOCALAPPDATA and a temporary working directory. The marker
`harness/out/unins000.exe` is removed in `finally`.

Usage: python harness/tools/probe_update_setup_branch.py [mirror|corrupt-mirror]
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
from ctypes import wintypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "harness/out"
BINARY = OUT / "grancypher_qt.exe"
MARKER = OUT / "unins000.exe"
MINGW = Path("D:/Qt/Tools/mingw1310_64/bin/g++.exe")
TAG = "v99.0.0"
ASSET_NAME = f"Grancypher-{TAG}-Setup-win-x64.exe"

SETUP_SOURCE = r"""
#define UNICODE
#include <windows.h>
#include <shellapi.h>
#include <string>
#include <vector>
static void WriteText(const wchar_t* name, const std::wstring& text) {
  HANDLE file = CreateFileW(name, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file != INVALID_HANDLE_VALUE) {
    DWORD written = 0;
    WriteFile(file, text.data(), (DWORD)(text.size() * sizeof(wchar_t)),
              &written, nullptr);
    CloseHandle(file);
  }
}
int APIENTRY wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  int argc = 0;
  LPWSTR* raw = CommandLineToArgvW(GetCommandLineW(), &argc);
  std::vector<std::wstring> args;
  for (int i = 0; i < argc; ++i) args.emplace_back(raw[i]);
  LocalFree(raw);
  std::wstring directory;
  // PowerShell's Start-Process drops the inner quotes, so /DIR may arrive as
  // /DIR="X" (CommandLineToArgvW strips them) or with literal quotes intact.
  const std::wstring prefix = L"/DIR=";
  for (const auto& arg : args) {
    if (arg.rfind(prefix, 0) == 0) {
      directory = arg.substr(prefix.size());
      if (directory.size() >= 2 && directory.front() == L'"' &&
          directory.back() == L'"') {
        directory = directory.substr(1, directory.size() - 2);
      }
    }
  }
  if (!directory.empty()) {
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const std::wstring target = directory + L"\\grancypher_qt.exe";
    CopyFileW(self, target.c_str(), FALSE);
    SetCurrentDirectoryW(directory.c_str());
    std::wstring text = L"setup v2\r\n";
    for (size_t i = 1; i < args.size(); ++i) text += args[i] + L"\r\n";
    WriteText(L"setup-run.txt", text);
  } else {
    std::wstring text = L"relaunched v2";
    for (size_t i = 1; i < args.size(); ++i) text += L" " + args[i];
    WriteText(L"relaunched.txt", text);
  }
  return 0;
}
"""

APP_V1_SOURCE = r"""
#define UNICODE
#include <windows.h>
int APIENTRY wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
  HANDLE file = CreateFileW(L"relaunched-v1.txt", GENERIC_WRITE, FILE_SHARE_READ,
                            nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                            nullptr);
  if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
  return 0;
}
"""


class Handler(BaseHTTPRequestHandler):
    release = b""
    asset = b""
    mirror = b""
    downloads = []

    def do_GET(self):
        if self.path == "/latest":
            body, kind = Handler.release, "application/json"
        elif self.path == "/mirror.exe":
            Handler.downloads.append(self.path)
            body, kind = Handler.mirror, "application/octet-stream"
        elif self.path == "/asset.exe":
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


def compile_stub(source, output):
    source_path = output.with_suffix(".cc")
    source_path.write_text(source, encoding="utf-8")
    subprocess.run(
        [str(MINGW), "-O2", "-static", "-mwindows", "-municode", "-o",
         str(output), str(source_path), "-lshell32"],
        check=True, capture_output=True)


def sha256(path):
    digest = hashlib.sha256()
    digest.update(path.read_bytes())
    return digest.hexdigest()


def main():
    assert BINARY.exists(), "Build the Qt host first"
    assert MINGW.exists(), f"MinGW not found: {MINGW}"
    assert not MARKER.exists(), (
        f"{MARKER} already exists; refusing to touch a real install marker")

    work = Path(tempfile.mkdtemp(prefix="grancypher_update_setup_"))
    # A space forces PowerShell to quote /DIR and exercises unquoting.
    sandbox = work / "install dir"
    sandbox.mkdir()
    setup_exe = work / ASSET_NAME
    compile_stub(SETUP_SOURCE, setup_exe)
    app_v1 = work / "grancypher_qt_v1.exe"
    compile_stub(APP_V1_SOURCE, app_v1)
    (sandbox / "grancypher_qt.exe").write_bytes(app_v1.read_bytes())
    setup_digest = sha256(setup_exe)

    asset = setup_exe.read_bytes()
    release = json.dumps({
        "draft": False,
        "prerelease": False,
        "tag_name": TAG,
        "body": "setup branch fixture",
        "assets": [{
            "name": ASSET_NAME,
            "browser_download_url":
                f"https://github.com/rawlkian/grancypher-release/releases/"
                f"download/{TAG}/{ASSET_NAME}",
            "digest": "sha256:" + hashlib.sha256(asset).hexdigest(),
            "size": len(asset),
        }],
    }).encode("utf-8")
    Handler.release = release
    Handler.asset = asset
    mirror_mode = sys.argv[1] if len(sys.argv) > 1 else ""
    Handler.mirror = (bytes([asset[0] ^ 1]) + asset[1:]
                      if mirror_mode == "corrupt-mirror" else asset)
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    port = server.server_address[1]

    run = Path(tempfile.mkdtemp(prefix="grancypher_update_profile_"))
    profile_dir = run / "Grancypher/Profiles/SetupBranch"
    profile_dir.mkdir(parents=True)
    (profile_dir / "settings.json").write_text(json.dumps({
        "HomeUrl": "data:text/html,<title>Updater fixture</title>",
        "CheckForUpdatesOnStartup": False,
        "AccelerateUpdateDownloads": bool(mirror_mode),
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
        GRANCYPHER_UPDATE_ASSET_URL=f"http://127.0.0.1:{port}/asset.exe",
        GRANCYPHER_UPDATE_TEST_MIRROR_URL=f"http://127.0.0.1:{port}/mirror.exe",
        GRANCYPHER_UPDATE_TARGET=str(sandbox),
        GRANCYPHER_UPDATE_TEST="apply",
    )
    MARKER.write_bytes(b"stub install marker")
    process = None
    try:
        with (run / "stderr.log").open("w", encoding="utf-8") as output:
            process = subprocess.Popen(
                [str(BINARY), "--profile", "SetupBranch",
                 "--host-resolver-rules=MAP game.granbluefantasy.jp 127.0.0.1",
                 "--ignore-certificate-errors", "--no-proxy-server"],
                cwd=run, env=env, stdout=output, stderr=output,
                creationflags=subprocess.CREATE_NO_WINDOW)

            def text():
                return log.read_text(encoding="utf-8", errors="replace") \
                    if log.exists() else ""

            wait_for(lambda: "更新包已下载并校验" in text(),
                     what="installer download")
            wait_for(lambda: "已启动更新脚本" in text(),
                     what="apply script start")
            wait_for(lambda: "启动检查更新" in text(), what="host log")

            # 宿主保存设置后退出，脚本等进程结束后才跑 Setup。
            wait_for(lambda: process.poll() is not None, timeout=60,
                     what="host exit")
            assert process.returncode == 0, \
                f"host exited 0x{process.returncode & 0xffffffff:08x}"

            wait_for(lambda: (sandbox / "relaunched.txt").is_file(),
                     what="relaunched stub")
            wait_for(lambda: (sandbox / "setup-run.txt").is_file(),
                     what="setup marker")

            host_text = text()
            assert "（安装版）" in host_text, host_text[-2000:]
            expected_downloads = ["/mirror.exe"] if mirror_mode else ["/asset.exe"]
            if mirror_mode == "corrupt-mirror":
                expected_downloads.append("/asset.exe")
                assert "加速下载失败，回退 GitHub" in host_text
            assert Handler.downloads == expected_downloads, Handler.downloads
            setup_text = (sandbox / "setup-run.txt").read_bytes().decode(
                "utf-16-le", "replace")
            assert "/VERYSILENT" in setup_text, setup_text
            assert f"/DIR={sandbox}" in setup_text, setup_text
            assert sha256(sandbox / "grancypher_qt.exe") == setup_digest
            relaunched = (sandbox / "relaunched.txt").read_bytes().decode(
                "utf-16-le", "replace")
            assert "v2" in relaunched, relaunched
            assert "--profile" in relaunched, relaunched
            assert "SetupBranch" in relaunched, relaunched

            print("PASS: Setup branch installs silently and restarts")
            print("  setup args:", setup_text.replace("\r\n", " | ")[:160])
            print("  relaunched:", relaunched)
            print("Artifacts:", work)
            print("Profile run:", run)
        server.shutdown()
    finally:
        server.shutdown()
        MARKER.unlink(missing_ok=True)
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
