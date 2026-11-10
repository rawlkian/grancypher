"""受控复现：本内核的 chrome.debugger 到底能不能撑起太郎那条抓帧链路。

为什么要单独测这个：太郎的战斗数据（含贡献度）只有一个来源——
`chrome.debugger` attach 到游戏页 + `Network.enable` + 收
`Network.webSocketFrameReceived`。它 attach 前有一句去重判断：

    (await chrome.debugger.getTargets()).some(t => t.tabId === e && t.attached)
        || await attach(...)

在真 Chrome 里 getTargets() 会列出所有标签页，所以这句能认出「我已经挂着了」。
2026-11-02 在用户实机上量到的是：没有外部 DevTools 客户端时
`chrome.debugger.getTargets()` 返回 **0 条**（挂了外部客户端才冒出 target）。
如果这个内核里 getTargets() 永远看不到网页 tab，太郎每次都会重新 attach 一遍，
而重复 attach 在 Chromium 里是报错的——报错就轮到 `Network.enable` 发不出去。
这条链一旦成立，「刷新之后贡献度不再实时」就是我们这层的问题，跟代理无关。

所以这个探针只回答四个问题，全部在**自己的实例、自己的窗口、本地回环页面**上做：

  1. 扩展 SW 里 `chrome.debugger.getTargets()` 能不能看到普通网页 tab？
  2. `chrome.debugger.attach({tabId})` 能不能成功？
  3. attach 之后重复 attach 报什么错？（太郎代码里那句去重判断的前提）
  4. `Network.enable` 之后，真的能收到 `Network.webSocketFrameReceived` 吗？

不动用户的实例，不动游戏服务器，只监听 127.0.0.1。

用法：python harness/tools/probe_debugger_ws.py
"""

from __future__ import annotations

import base64
import hashlib
import json
import os
import re
import shutil
import socket
import struct
import subprocess
import sys
import threading
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "harness", "tools"))

from cdp import CDP  # noqa: E402

EXE = os.path.join(ROOT, "harness", "out", "grancypher_qt.exe")
PROFILE = "Test"
EXT_DIR = os.path.join(ROOT, "harness", "probe_extension")
HTTP_PORT = 8791
WS_PORT = 8792
LOCAL_APPDATA = os.environ.get("LOCALAPPDATA", "")
PROFILE_DIR = os.path.join(LOCAL_APPDATA, "Grancypher", "Profiles", PROFILE)
SETTINGS = os.path.join(PROFILE_DIR, "settings.json")
BACKUP = SETTINGS + ".dbg-probe-backup"
OUT = os.path.join(ROOT, "harness", "out", "debugger-ws-probe.log")
GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"

PAGE = """<!doctype html><meta charset=utf-8><title>dbg-ws-probe</title>
<body><pre id=o>wait</pre><script>
let n = 0;
function dial() {
  try {
    const w = new WebSocket('ws://127.0.0.1:%d/');
    w.onopen = () => { n += 1; w.send('PING' + n); };
    w.onmessage = e => { document.getElementById('o').textContent = e.data; w.close(); };
    w.onerror = () => {};
  } catch (e) {}
  setTimeout(dial, 1500);
}
dial();
</script>""" % WS_PORT


def log(lines: list, text: str) -> None:
    lines.append(text)
    print(text.encode("ascii", "replace").decode("ascii"), flush=True)


# ---------- 本地 echo：HTTP 只服务一个页面，WS 只回一行文本 ----------

def _ws_handshake(conn: socket.socket) -> bool:
    buf = b""
    while b"\r\n\r\n" not in buf:
        chunk = conn.recv(2048)
        if not chunk:
            return False
        buf += chunk
    key = None
    for line in buf.decode("latin-1").splitlines():
        if line.lower().startswith("sec-websocket-key:"):
            key = line.split(":", 1)[1].strip()
    if not key:
        return False
    accept = base64.b64encode(
        hashlib.sha1((key + GUID).encode()).digest()).decode()
    conn.sendall(
        ("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
         "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n" % accept).encode())
    return True


def _ws_read_frame(conn: socket.socket) -> tuple:
    head = conn.recv(2)
    if len(head) < 2:
        return (None, None)
    opcode = head[0] & 0x0F
    length = head[1] & 0x7F
    if length == 126:
        length = struct.unpack(">H", conn.recv(2))[0]
    elif length == 127:
        length = struct.unpack(">Q", conn.recv(8))[0]
    mask = conn.recv(4) if head[1] & 0x80 else None
    payload = b""
    while len(payload) < length:
        chunk = conn.recv(length - len(payload))
        if not chunk:
            break
        payload += chunk
    if mask:
        payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
    return (opcode, payload)


def _ws_write_text(conn: socket.socket, text: str) -> None:
    payload = text.encode()
    header = bytearray([0x81, len(payload)]) if len(payload) < 126 else \
        bytearray([0x81, 126]) + struct.pack(">H", len(payload))
    conn.sendall(bytes(header) + payload)


def serve_http(lines: list, stop: threading.Event) -> None:
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", HTTP_PORT))
    srv.listen(8)
    srv.settimeout(0.5)
    while not stop.is_set():
        try:
            conn, _ = srv.accept()
        except socket.timeout:
            continue
        with conn:
            conn.settimeout(3)
            try:
                conn.recv(4096)
                body = PAGE.encode()
                conn.sendall(b"HTTP/1.1 200 OK\r\nContent-Type: text/html; "
                             b"charset=utf-8\r\nContent-Length: %d\r\n"
                             b"Connection: close\r\n\r\n" % len(body) + body)
            except OSError:
                pass
    srv.close()


def serve_ws(lines: list, stop: threading.Event) -> None:
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", WS_PORT))
    srv.listen(8)
    srv.settimeout(0.5)
    hits = []
    while not stop.is_set():
        try:
            conn, _ = srv.accept()
        except socket.timeout:
            continue
        try:
            conn.settimeout(6)
            if not _ws_handshake(conn):
                conn.close()
                continue
            while True:
                opcode, payload = _ws_read_frame(conn)
                if opcode is None or opcode == 0x8:
                    break
                if opcode == 0x1:
                    text = payload.decode("utf-8", "replace")
                    hits.append(text)
                    _ws_write_text(conn, "PONG-from-server")
                if len(hits) > 400:
                    break
        except OSError:
            pass
        finally:
            try:
                conn.close()
            except OSError:
                pass
    lines.append("本地 WS 服务端收到过 %d 个客户端帧" % len(hits))
    srv.close()


# ---------- 实验本体：全部在探针扩展的 SW 里跑 ----------

EXPERIMENT = r"""
(async () => {
  const steps = [];
  const push = (k, v) => steps.push([k, typeof v === 'string' ? v : JSON.stringify(v)]);
  const GAME_URL = 'http://127.0.0.1:%d/';
  try {
    const tabs = await chrome.tabs.query({});
    push('1.tabs.query', tabs.map(t => t.id + ':' + String(t.url || '').slice(0, 34)));
    const page = tabs.find(t => String(t.url || '').startsWith(GAME_URL));
    if (!page) { push('结果', '没找到本地测试页 tab，实验作废'); return JSON.stringify(steps); }

    const brief = list => list.map(t => (t.type || '?') + ' tabId=' + t.tabId + ' attached=' + t.attached);
    push('2.getTargets 未 attach 前', brief(await chrome.debugger.getTargets()));

    globalThis.__ev = [];
    chrome.debugger.onEvent.addListener((s, m, p) => {
      globalThis.__ev.push(m + (p && p.type ? ':' + p.type : '') +
        (p && p.response && p.response.payloadData ? '(' + String(p.response.payloadData).slice(0, 14) + ')' : ''));
    });

    try { await chrome.debugger.attach({tabId: page.id}, '1.3'); push('3.attach 第一次', 'ok'); }
    catch (e) { push('3.attach 第一次', 'THROW ' + String((e && e.message) || e)); return JSON.stringify(steps); }

    push('4.getTargets attach 后', brief((await chrome.debugger.getTargets()).filter(t => t.tabId === page.id)));

    try { await chrome.debugger.sendCommand({tabId: page.id}, 'Network.enable', {}); push('5.Network.enable', 'ok'); }
    catch (e) { push('5.Network.enable', 'THROW ' + String((e && e.message) || e)); }

    await new Promise(r => setTimeout(r, 7000));
    const ev = globalThis.__ev;
    push('6.事件条数', ev.length);
    push('6.webSocketFrame 事件', ev.filter(x => /webSocket/i.test(x)).slice(0, 8));
    push('6.其它事件前 6 条', ev.filter(x => !/webSocket/i.test(x)).slice(0, 6));

    try { await chrome.debugger.attach({tabId: page.id}, '1.3'); push('7.重复 attach', 'ok（不报错）'); }
    catch (e) { push('7.重复 attach', 'THROW ' + String((e && e.message) || e)); }

    try { await chrome.debugger.sendCommand({tabId: page.id}, 'Network.enable', {}); push('8.重复 Network.enable', 'ok'); }
    catch (e) { push('8.重复 Network.enable', 'THROW ' + String((e && e.message) || e)); }

    await chrome.debugger.detach({tabId: page.id});
    push('9.detach', 'ok');
  } catch (e) {
    push('致命', 'THROW ' + String((e && e.message) || e));
  }
  return JSON.stringify(steps);
})()
""" % HTTP_PORT


def host_log_path() -> str:
    return os.path.join(PROFILE_DIR, "grancypher_host.log")


def read(path: str) -> str:
    if not os.path.exists(path):
        return ""
    with open(path, "rb") as handle:
        return handle.read().decode("utf-8", errors="replace")


def wait_for(pattern: str, path: str, timeout: float) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if re.search(pattern, read(path)):
            return True
        time.sleep(0.4)
    return False


def main() -> int:
    lines: list = []
    if not os.path.exists(EXE):
        print("没有 %s" % EXE)
        return 2

    os.makedirs(PROFILE_DIR, exist_ok=True)
    if os.path.exists(SETTINGS):
        shutil.copyfile(SETTINGS, BACKUP)
        with open(SETTINGS, encoding="utf-8") as handle:
            data = json.load(handle)
    else:
        # 全新探针配置：外壳对缺字段一律走默认值，所以空对象就够。
        data = {}
        log(lines, "Test 配置是新建的")
    data["HomeUrl"] = "http://127.0.0.1:%d/" % HTTP_PORT
    data["ChromeExtensionsEnabled"] = True
    data["ExtensionFolders"] = [EXT_DIR.replace("\\", "/")]
    data["LocalCacheEnabled"] = False
    with open(SETTINGS, "w", encoding="utf-8") as handle:
        json.dump(data, handle, ensure_ascii=False, indent=4)
    log(lines, "配置已改：主页=本地页，扩展=%s" % EXT_DIR)

    stop = threading.Event()
    threads = [
        threading.Thread(target=serve_http, args=(lines, stop), daemon=True),
        threading.Thread(target=serve_ws, args=(lines, stop), daemon=True),
    ]
    for t in threads:
        t.start()

    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_NO_CHANGELOG"] = "1"
    # 日志跟进程工作目录走，先清掉上一轮的，否则「主框架加载完成」会被旧内容秒命中。
    for stale in (host_log_path(), os.path.join(PROFILE_DIR, "cef_internal.log")):
        if os.path.exists(stale):
            os.remove(stale)
    proc = subprocess.Popen([EXE, "--profile", PROFILE], cwd=PROFILE_DIR, env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    log_path = host_log_path()
    try:
        if not wait_for(r"主框架加载完成", log_path, 90):
            log(lines, "主页没加载完（看日志尾部）")
            log(lines, read(log_path)[-1200:])
            return 3
        log(lines, "本地测试页已加载")
        wait_for(r"扩展加载结束", log_path, 60)
        time.sleep(2.0)
        port = int(re.findall(r"调试端口: (\d+)", read(log_path))[-1])
        log(lines, "调试端口: %d（这个实例是我自己起的）" % port)

        targets = CDP.list_targets(port)
        sw = next((t for t in targets
                   if t.get("type") == "service_worker"
                   and t.get("url", "").endswith("/sw.js")), None)
        if not sw:
            log(lines, "探针扩展的 SW 没起来，targets=%s" % [t.get("type") for t in targets])
            return 4
        log(lines, "SW target: %s" % sw.get("url"))
        with CDP(sw["webSocketDebuggerUrl"]) as cdp:
            res = cdp.send("Runtime.evaluate", {
                "expression": EXPERIMENT, "returnByValue": True,
                "awaitPromise": True}, timeout=60)
            raw = res.get("result", {}).get("value")
            if raw is None:
                log(lines, "实验没返回： %s" % json.dumps(res)[:400])
                return 5
            for label, value in json.loads(raw):
                log(lines, "  %-24s %s" % (label, str(value)[:300]))
        with open(OUT, "w", encoding="utf-8") as handle:
            handle.write("\n".join(lines) + "\n")
        return 0
    finally:
        stop.set()
        try:
            subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)],
                           capture_output=True, timeout=30)
        except Exception:  # noqa: BLE001
            pass
        if os.path.exists(BACKUP):
            shutil.copyfile(BACKUP, SETTINGS)
            os.remove(BACKUP)
            log(lines, "settings.json 已还原")


if __name__ == "__main__":
    raise SystemExit(main())
