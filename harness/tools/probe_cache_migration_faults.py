"""E5 fault injection: cache-directory migration must fail safely and resume.

The happy path is covered by probe_cache_directory.py. This probe exercises
the failure paths of the --migrate-data helper on an isolated LOCALAPPDATA:

  1. ACL denied: the target's parent denies creating subdirectories. The
     helper exits non-zero, the pending copy stays queued, settings.json is
     untouched and nothing is created. After removing the deny ACE the same
     helper run completes normally.
  2. Partial target: ten files were already copied by an earlier attempt.
     A resumed run skips them (overwrite=false), copies the rest, keeps an
     unrelated stale file and clears the pending fields.
  3. Killed mid-copy: the helper is terminated while copying 8000 files.
     The pending copy survives, settings are unchanged, and a rerun finishes
     the remaining files.
  4. QFileDialog: clicking "更改缓存目录…" opens the folder picker and
     cancelling it leaves the shell alive with the settings dialog intact.

Disk-full cannot be simulated without a controlled quota; the copy path uses
the same error return as the ACL case, so that scenario is documented rather
than exercised here.

Usage: python harness/tools/probe_cache_migration_faults.py
"""
import ctypes
import json
import os
import subprocess
import sys
import tempfile
import time
from ctypes import wintypes
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "harness/tools"))
from probe_dual_pane_fit import (  # noqa: E402
    close_window, enable_dpi_awareness, start_server, window_scale,
)
from probe_settings_buttons import (  # noqa: E402
    button_row, click_row, dump_rows, find_titled_window, kill_orphans,
)

WM_CLOSE = 0x0010
PROFILE = "CacheFault"
GAME_HOST = "game.granbluefantasy.jp"


def wait_until(predicate, what, timeout=60):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        value = predicate()
        if value:
            return value
        time.sleep(0.1)
    raise TimeoutError(f"Timed out waiting for {what}")


def write_location(data, source, target):
    (data / f"Profiles/{PROFILE}.location.json").write_text(json.dumps({
        "Directory": None, "DisplayName": None, "PendingDirectory": None,
        "PendingMode": 0, "CookiesCoLocated": False,
        "PendingCacheSource": str(source),
        "PendingCacheTarget": str(target),
    }), encoding="utf-8")


def read_location(data):
    return json.loads((data / f"Profiles/{PROFILE}.location.json").read_text(
        encoding="utf-8"))


def run_helper(binary, run):
    log = run / "grancypher_host.log"
    offset = log.stat().st_size if log.exists() else 0
    result = subprocess.run(
        [str(binary), "--profile", PROFILE, "--migrate-data",
         "--wait-for-pid", "999999"],
        cwd=run, env=dict(os.environ, LOCALAPPDATA=str(run)),
        capture_output=True, text=True,
        creationflags=subprocess.CREATE_NO_WINDOW, timeout=180)
    output = result.stdout + result.stderr
    if log.exists():
        with log.open("rb") as stream:
            stream.seek(offset)
            output += stream.read().decode("utf-8", "replace")
    return result, output


def read_settings(profile_dir):
    return json.loads((profile_dir / "settings.json").read_text(
        encoding="utf-8"))


def write_settings(profile_dir, cache_dir):
    (profile_dir / "settings.json").write_text(json.dumps({
        "HomeUrl": f"https://{GAME_HOST}/",
        "CheckForUpdatesOnStartup": False,
        "AutoCropGameContentOnPageLoad": False,
        "RuntimeLogEnabled": True,
        "LocalCacheEnabled": False,
        "CacheDirectory": str(cache_dir),
    }), encoding="utf-8")


def assert_pending(data, source, target):
    location = read_location(data)
    assert location["PendingCacheSource"] == str(source), location
    assert location["PendingCacheTarget"] == str(target), location


def assert_cleared(data):
    location = read_location(data)
    assert location["PendingCacheSource"] is None, location
    assert location["PendingCacheTarget"] is None, location


def file_count(path):
    try:
        return len(os.listdir(path))
    except FileNotFoundError:
        return 0


def main():
    binary = Path(os.environ.get("GRANCYPHER_HOST_BINARY",
                                 ROOT / "harness/out/grancypher_qt.exe"))
    assert binary.exists(), "Build the Qt host first"
    run = Path(tempfile.mkdtemp(prefix="grancypher_cache_faults_"))
    data = run / "Grancypher"
    profile_dir = data / f"Profiles/{PROFILE}"
    profile_dir.mkdir(parents=True)
    old_cache = run / "OldCache"
    (old_cache / "ManagedResources/ab").mkdir(parents=True)
    (old_cache / "ManagedResources/ab/deadbeef.body").write_bytes(b"body")
    (old_cache / "Default/Cache/Cache_Data").mkdir(parents=True)
    (old_cache / "Default/Cache/Cache_Data/data_0").write_bytes(b"disk")
    write_settings(profile_dir, old_cache)
    user = os.environ.get("USERNAME") or os.environ.get("USER", "")

    denied_root = run / "DeniedRoot"
    denied_root.mkdir()
    denied_target = denied_root / "DeniedTarget"
    partial_target = run / "PartialTarget"
    kill_target = run / "KillTarget"
    try:
        # --- 1. ACL denied target -------------------------------------
        deny = subprocess.run(
            ["icacls", str(denied_root), "/deny", f"{user}:(OI)(CI)(AD)"],
            capture_output=True, text=True)
        assert deny.returncode == 0, deny.stderr or deny.stdout
        try:
            write_location(data, old_cache, denied_target)
            result, output = run_helper(binary, run)
            assert result.returncode != 0, (
                "helper should fail when the target cannot be created\n"
                + output)
            assert "缓存复制失败" in output, output
            assert "无法创建目标配置目录" in output, output
            assert "迁移进程未完成" in output, output
            assert not denied_target.exists(), "target was created despite deny"
            assert_pending(data, old_cache, denied_target)
            assert read_settings(profile_dir)["CacheDirectory"] == str(old_cache), \
                "settings changed after a failed copy"
            print("PASS: ACL-denied target keeps pending copy + settings")
        finally:
            subprocess.run(["icacls", str(denied_root), "/remove:d", user],
                           capture_output=True)

        result, output = run_helper(binary, run)
        assert result.returncode == 0, output
        assert (denied_target / "ManagedResources/ab/deadbeef.body").read_bytes() == b"body"
        assert read_settings(profile_dir)["CacheDirectory"] == str(denied_target)
        assert_cleared(data)
        print("PASS: rerun after removing the deny ACE completes")

        # --- 2. Partial target resume ---------------------------------
        (partial_target / "ManagedResources/ab").mkdir(parents=True)
        for name in ("deadbeef.body",):
            (partial_target / "ManagedResources/ab" / name).write_bytes(b"body")
        (partial_target / "ManagedResources/stale.body").write_bytes(b"keep")
        write_location(data, denied_target, partial_target)
        result, output = run_helper(binary, run)
        assert result.returncode == 0, output
        assert (partial_target / "ManagedResources/ab/deadbeef.body").read_bytes() == b"body"
        assert (partial_target / "ManagedResources/stale.body").read_bytes() == b"keep"
        assert (partial_target / "Default/Cache/Cache_Data/data_0").is_file()
        assert read_settings(profile_dir)["CacheDirectory"] == str(partial_target)
        assert_cleared(data)
        print("PASS: partial target resumes and skips existing files")

        # --- 3. Kill mid-copy, then resume ----------------------------
        bulk = partial_target / "ManagedResources/bulk"
        bulk.mkdir(parents=True)
        total = 8000
        payload = b"x" * 1024
        for index in range(total):
            (bulk / f"f{index:05d}.bin").write_bytes(payload)
        write_location(data, partial_target, kill_target)
        env = dict(os.environ, LOCALAPPDATA=str(run))
        process = subprocess.Popen(
            [str(binary), "--profile", PROFILE, "--migrate-data",
             "--wait-for-pid", "999999"],
            cwd=run, env=env, stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
            creationflags=subprocess.CREATE_NO_WINDOW)
        target_bulk = kill_target / "ManagedResources/bulk"

        def halfway():
            if process.poll() is not None:
                raise RuntimeError("helper finished before the kill window")
            count = file_count(target_bulk)
            return count if 200 <= count < total - 200 else None

        copied = wait_until(halfway, "mid-copy state", timeout=60)
        subprocess.run(["taskkill", "/PID", str(process.pid), "/T", "/F"],
                       capture_output=True)
        assert process.wait(timeout=30) != 0, "killed helper exited cleanly"
        count = file_count(target_bulk)
        assert 0 < count < total, f"expected a partial copy, got {count}"
        assert_pending(data, partial_target, kill_target)
        assert read_settings(profile_dir)["CacheDirectory"] == str(partial_target)
        print(f"PASS: killed mid-copy keeps pending ({count}/{total} files)")

        result, output = run_helper(binary, run)
        assert result.returncode == 0, output
        assert file_count(target_bulk) == total, (
            f"resume left {file_count(target_bulk)}/{total} files")
        assert read_settings(profile_dir)["CacheDirectory"] == str(kill_target)
        assert_cleared(data)
        print("PASS: resume after kill completes every file")

        # --- 4. QFileDialog open / cancel -----------------------------
        dialog_profile = "CacheDialog"
        dialog_dir = data / f"Profiles/{dialog_profile}"
        dialog_dir.mkdir(parents=True)
        (dialog_dir / "settings.json").write_text(json.dumps({
            "HomeUrl": f"https://{GAME_HOST}/",
            "CheckForUpdatesOnStartup": False,
            "AutoCropGameContentOnPageLoad": False,
            "RuntimeLogEnabled": True,
            "LocalCacheEnabled": False,
        }), encoding="utf-8")
        log = run / "grancypher_host.log"
        offset = log.stat().st_size if log.exists() else 0
        server, port = start_server(run)
        env = dict(os.environ, LOCALAPPDATA=str(run),
                   GRANCYPHER_SETTINGS_PAGE="数据",
                   GRANCYPHER_DUMP_SETTINGS="1",
                   GRANCYPHER_DISABLE_GPU="1")
        output = (run / "stderr.log").open("a", encoding="utf-8")
        host = subprocess.Popen(
            [str(binary), "--profile", dialog_profile,
             f"--host-resolver-rules=MAP {GAME_HOST} 127.0.0.1:{port}",
             "--ignore-certificate-errors", "--no-proxy-server"],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW)

        def text():
            if host.poll() is not None:
                raise RuntimeError(
                    f"Host exited early: 0x{host.returncode & 0xffffffff:08x}")
            if not log.exists():
                return ""
            with log.open("rb") as stream:
                stream.seek(offset)
                return stream.read().decode("utf-8", "replace")

        try:
            wait_until(lambda: "---- 设置窗口控件结束 ----" in text(),
                       "settings dump")
            dialog = find_titled_window(host.pid, "设置")
            assert dialog, "settings dialog not found"
            rows = dump_rows(text())
            change = button_row(rows, "更改缓存目录…")
            click_row(dialog, change, window_scale(dialog))
            picker = wait_until(lambda: find_titled_window(host.pid, "选择缓存目录"),
                                "cache folder picker")
            user32 = ctypes.WinDLL("user32")
            user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT,
                                            wintypes.WPARAM, wintypes.LPARAM]
            user32.PostMessageW(picker, WM_CLOSE, 0, 0)
            wait_until(lambda: not find_titled_window(host.pid, "选择缓存目录"),
                       "picker to close")
            assert find_titled_window(host.pid, "设置"), \
                "settings dialog disappeared after cancel"
            assert host.poll() is None, "host exited after cancelling the picker"
            print("PASS: cache folder picker opens and cancels cleanly")
        finally:
            close_window(host.pid)
            try:
                host.wait(timeout=20)
            except subprocess.TimeoutExpired:
                subprocess.run(["taskkill", "/PID", str(host.pid), "/T", "/F"],
                               capture_output=True)
            output.close()
            server.shutdown()
            kill_orphans(run)
    finally:
        print("Artifacts:", run)


if __name__ == "__main__":
    enable_dpi_awareness()
    main()
