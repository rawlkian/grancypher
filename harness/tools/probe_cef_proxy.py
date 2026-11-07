"""Verify CEF traffic follows Grancypher's proxy setting.

Regression for the 2026-10-31 fix: value switches were handed to
CefCommandLine::AppendSwitch as one "name=value" token. AppendSwitch only takes
a switch name, so Chromium never saw --proxy-server / --proxy-pac-url and every
value-carrying mode silently fell back to the system proxy.

The probe runs two isolated profiles against a local server:
  manual: ManualProxy points at the server; expect CONNECT to the game host.
  pac:    PacUrl points at the server's /proxy.pac; expect the PAC fetch, then
          CONNECT through the proxy it names.

The server answers PAC fetches and records every other request line. It replies
502, so the page itself is expected to fail — routing is what is checked.

Usage: python harness/tools/probe_cef_proxy.py
"""

import json
import os
import re
import socket
import subprocess
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
GAME_HOST = "game.granbluefantasy.jp"


class ProxyServer:
    """One loopback port: serves /proxy.pac, records and rejects the rest."""

    def __init__(self):
        self.listener = socket.socket()
        self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(32)
        self.port = self.listener.getsockname()[1]
        self.requests = []
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._serve, daemon=True)
        self._thread.start()

    def _serve(self):
        self.listener.settimeout(1.0)
        while not self._stop.is_set():
            try:
                connection, _ = self.listener.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            try:
                connection.settimeout(3.0)
                data = b""
                while b"\r\n\r\n" not in data:
                    chunk = connection.recv(4096)
                    if not chunk:
                        break
                    data += chunk
                line = data.split(b"\r\n", 1)[0].decode("latin-1", "replace")
                self.requests.append(line)
                if "/proxy.pac" in line:
                    body = (
                        "function FindProxyForURL(url, host) {"
                        f' return "PROXY 127.0.0.1:{self.port}";'
                        "}"
                    ).encode()
                    connection.sendall(
                        b"HTTP/1.1 200 OK\r\nContent-Type: application/x-ns-proxy-autoconfig\r\n"
                        + b"Content-Length: " + str(len(body)).encode()
                        + b"\r\nConnection: close\r\n\r\n" + body
                    )
                else:
                    connection.sendall(
                        b"HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\n"
                        b"Connection: close\r\n\r\n"
                    )
            except OSError:
                pass
            finally:
                connection.close()

    def waits_for(self, predicate, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if predicate(self.requests):
                return True
            time.sleep(0.2)
        return False

    def close(self):
        self._stop.set()
        try:
            self.listener.close()
        except OSError:
            pass


def run_case(name, settings, proxy, timeout=40):
    binary = ROOT / "harness/out/grancypher_qt.exe"
    assert binary.exists(), "Build the Qt host first"
    start = len(proxy.requests)
    run = Path(tempfile.mkdtemp(prefix=f"grancypher_proxy_{name}_"))
    profile = run / "Grancypher/Profiles/ProxySmoke"
    profile.mkdir(parents=True)
    payload = {
        "CheckForUpdatesOnStartup": False,
        "RuntimeLogEnabled": True,
        **settings,
    }
    (profile / "settings.json").write_text(json.dumps(payload), encoding="utf-8")
    env = dict(os.environ, LOCALAPPDATA=str(run))
    log = run / "grancypher_host.log"

    with (run / "stderr.log").open("w", encoding="utf-8") as output:
        process = subprocess.Popen(
            [str(binary), "--profile", "ProxySmoke"],
            cwd=run, env=env, stdout=output, stderr=output,
            creationflags=subprocess.CREATE_NO_WINDOW,
        )
        try:
            deadline = time.monotonic() + timeout
            seen_connect = False
            while time.monotonic() < deadline:
                assert process.poll() is None, (
                    f"{name}: host exited 0x{process.returncode & 0xffffffff:08x}")
                seen_connect = any(
                    line.startswith(f"CONNECT {GAME_HOST}:443")
                    for line in proxy.requests[start:])
                if seen_connect:
                    break
                time.sleep(0.2)
            assert seen_connect, (
                f"{name}: no CONNECT to {GAME_HOST} through the proxy; "
                f"requests={proxy.requests[:20]}")
            text = log.read_text(encoding="utf-8", errors="replace") if log.exists() else ""
            assert "命令行已处理" in text, f"{name}: CEF command line was not prepared"
        finally:
            if process.poll() is None:
                subprocess.run(
                    ["taskkill", "/PID", str(process.pid), "/T", "/F"],
                    capture_output=True)
    return run, start


def main():
    proxy = ProxyServer()
    try:
        manual_run, _ = run_case(
            "manual",
            {"ProxyMode": "Manual",
             "ManualProxy": f"http://127.0.0.1:{proxy.port}"},
            proxy)
        print(f"PASS: manual proxy routed {GAME_HOST} through "
              f"127.0.0.1:{proxy.port}")

        pac_run, pac_start = run_case(
            "pac",
            {"ProxyMode": "Pac",
             "PacUrl": f"http://127.0.0.1:{proxy.port}/proxy.pac"},
            proxy)
        assert any("GET /proxy.pac" in line
                   for line in proxy.requests[pac_start:]), (
            f"pac: PAC file was not fetched; requests={proxy.requests[pac_start:][:20]}")
        print("PASS: PAC mode fetched /proxy.pac and routed the game host")

        print("Artifacts:", manual_run)
        print("Artifacts:", pac_run)
        print("Requests seen:", len(proxy.requests))
    finally:
        proxy.close()


if __name__ == "__main__":
    main()
