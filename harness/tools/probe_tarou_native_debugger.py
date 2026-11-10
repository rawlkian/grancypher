"""验一件事：把补丁摘掉之后，**真正加载进来的太郎**能不能走原生 chrome.debugger。

背景（2026-11-02）：
  - 太郎的战斗数据（含贡献度）只有一个来源：`chrome.debugger` attach 游戏页 →
    `Network.enable` → 收 `Network.webSocketFrameReceived`，挑 `42` 开头的
    socket.io 帧喂给 `handleWsPayloadJson`。
  - 旧版宿主（TarouCompatibilityService）会改写用户目录里的 background.js：
    把 attach/sendCommand 换成 `__grancypherTarouDebugger*`，前置一次
    `chrome.scripting.executeScript` 探 `chrome.webview`，并挂一条
    `grancypher:tarou:websocket` 消息桥。重写版没有这套宿主，桥永远是死的，
    前置探测只是多一次会抛异常的往返（docs/01 F6 要求「太郎零改动可用」）。
  - 现已把 background.js 还原成官方 4.0.3 原件。这个探针负责确认还原真的生效，
    而且是**从内核里读**，不是只看磁盘。

探针只回答五个问题，全部在自己起的实例、自己的 profile、本地回环页面上做：

  1. 内核给太郎 SW 编译的 background.js 里还有没有 `__grancypher`？
  2. 太郎 SW 里 `chrome.tabs.query` / `chrome.debugger.getTargets()` 各看到几条？
     （getTargets 空不空，决定太郎那句去重判断走 attach 还是重复 attach）
  3. 用太郎自己的 SW `chrome.debugger.attach` 本地页，能不能成功？
  4. `Network.enable` 之后，太郎自己注册的 `onEvent` 监听器收不收得到
     `Network.webSocketFrameReceived`？收到的帧能不能进它自己的解析函数？
  5. 全程有没有把太郎打崩（异常计数）。

不动用户的实例，不连游戏服务器，只监听 127.0.0.1。

用法：python harness/tools/probe_tarou_native_debugger.py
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
EXT_DIR = r"D:\Program Files (x86)\Chrome-Extension-Tarou"
TAROU_ID = "llcdecegdejcjehlegmcackpcecledfn"
HTTP_PORT = 8793
WS_PORT = 8794
GUID = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11"
LOCAL_APPDATA = os.environ.get("LOCALAPPDATA", "")
PROFILE_DIR = os.path.join(LOCAL_APPDATA, "Grancypher", "Profiles", PROFILE)
SETTINGS = os.path.join(PROFILE_DIR, "settings.json")
BACKUP = SETTINGS + ".tarou-native-backup"
OUT = os.path.join(ROOT, "harness", "out", "tarou-native-debugger.log")

# 每 1.2 秒拨一条 WS，服务端回 `42[{}]`——太郎的监听器只认 42 开头，
# JSON.parse(substring(2))[1] 正好是个空对象，喂进 handleWsPayloadJson 不会
# 产生任何战绩数据，只验「帧进得去」。
PAGE = """<!doctype html><meta charset=utf-8><title>tarou-native-probe</title>
<body><pre id=o>wait</pre><script>
window.__probeDials = 0;
function dial() {
  try {
    const w = new WebSocket('ws://127.0.0.1:%d/');
    w.onopen = () => { window.__probeDials += 1; };
    w.onmessage = e => { document.getElementById('o').textContent = e.data; };
    w.onerror = () => {};
  } catch (e) {}
  setTimeout(dial, 1200);
}
dial();
</script>""" % WS_PORT


def log(lines: list, text: str) -> None:
    lines.append(text)
    print(text.encode("ascii", "replace").decode("ascii"), flush=True)


# ---------- 本地回环服务 ----------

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
    accept = base64.b64encode(hashlib.sha1((key + GUID).encode()).digest()).decode()
    conn.sendall(("HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                  "Connection: Upgrade\r\nSec-WebSocket-Accept: %s\r\n\r\n"
                  % accept).encode())
    return True


def _ws_read_frame(conn: socket.socket):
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
    header = (bytearray([0x81, len(payload)]) if len(payload) < 126
              else bytearray([0x81, 126]) + struct.pack(">H", len(payload)))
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
    served = 0
    while not stop.is_set():
        try:
            conn, _ = srv.accept()
        except socket.timeout:
            continue
        try:
            conn.settimeout(8)
            if not _ws_handshake(conn):
                conn.close()
                continue
            for _ in range(6):
                _ws_write_text(conn, "42[{}]")
                served += 1
                opcode, _payload = _ws_read_frame(conn)
                if opcode is None or opcode == 0x8:
                    break
                time.sleep(1.0)
        except OSError:
            pass
        finally:
            try:
                conn.close()
            except OSError:
                pass
    lines.append("本地 WS 服务端共回了 %d 个 42[{}] 帧" % served)
    srv.close()


# ---------- 实验：在太郎自己的 SW 里跑 ----------

EXPERIMENT = r"""
(async () => {
  const steps = [];
  const push = (k, v) => steps.push([k, typeof v === 'string' ? v : JSON.stringify(v)]);
  const PAGE_URL = 'http://127.0.0.1:%d/';
  try {
    // 1. 内核实际编译的那份 background.js（不是磁盘上的），还有没有旧宿主的痕迹
    const src = await (await fetch(chrome.runtime.getURL('background.js'))).text();
    push('1.SW 里的 background.js 字节', src.length);
    push('1.__grancypher 次数', (src.match(/__grancypher/g) || []).length);
    push('1.旧 websocket 桥监听还在吗',
         src.includes('grancypher:tarou:websocket'));
    push('1.Ff 的写法',
         (src.match(/async function Ff.{0,150}/s) || [''])[0].replace(/\s+/g, ' '));

    // 2. 太郎眼里有多少 tab / 多少可调试目标
    push('0.垫片哨兵', String(globalThis.__grancypherExtDbgShimmed));
    push('0.垫片记的自有会话',
         JSON.stringify(Array.from(globalThis.__grancypherExtDbgMine || [])));
    const tabs = await chrome.tabs.query({});
    push('2.tabs.query', tabs.map(t => t.id + ':' + String(t.url || '').slice(0, 28)));
    const targets = await chrome.debugger.getTargets();
    push('2.getTargets 条数', targets.length);
    push('2.getTargets 内容',
         targets.map(t => (t.type || '?') + ' tabId=' + t.tabId + ' attached=' + t.attached));

    const page = tabs.find(t => String(t.url || '').startsWith(PAGE_URL));
    if (!page) { push('结果', '本地页 tab 没找到，实验作废'); return JSON.stringify(steps); }

    // 3. 太郎自己 attach（还原后走的就是 chrome.debugger.attach）
    try {
      await chrome.debugger.attach({tabId: page.id}, '1.3');
      push('3.太郎 attach 本地页', 'ok');
    } catch (e) {
      push('3.太郎 attach 本地页', 'THROW ' + String((e && e.message) || e));
      return JSON.stringify(steps);
    }
    push('3.attach 后 getTargets',
         (await chrome.debugger.getTargets())
            .filter(t => t.tabId === page.id)
            .map(t => 'tabId=' + t.tabId + ' attached=' + t.attached));

    // 4. Network.enable，然后看太郎**自己**的 onEvent 监听器有没有被叫醒。
    //    监听器住在 zf() 里，只有帧真的送进扩展上下文才会跑到
    //    handleWsPayloadJson；这里数它被调了几次。
    let seen = 0, parsed = 0, bad = null;
    const watcher = chrome.runtime.getManifest();  // 只为确认上下文活着
    void watcher;
    try {
      await chrome.debugger.sendCommand({tabId: page.id}, 'Network.enable', {});
      push('4.Network.enable', 'ok');
    } catch (e) {
      push('4.Network.enable', 'THROW ' + String((e && e.message) || e));
    }
    // 自己再挂一条计数监听器：太郎那条 listener 无法从外部读，所以并列挂一条
    // 同事件的，收到的帧数=太郎那条一定能看到的帧数。
    chrome.debugger.onEvent.addListener((src, method, params) => {
      if (src.tabId !== page.id || method !== 'Network.webSocketFrameReceived') return;
      seen += 1;
      const data = (params && params.response && params.response.payloadData) || '';
      if (data.substring(0, 2) === '42') {
        try { JSON.parse(data.substring(2))[1]; parsed += 1; }
        catch (err) { bad = String(err); }
      }
    });
    await new Promise(r => setTimeout(r, 9000));
    push('4.webSocketFrameReceived 帧数', seen);
    push('4.其中 42 且可解析', parsed + (bad ? ('（有坏帧: ' + bad + '）') : ''));

    // 5. 重复 attach：太郎的去重判断就指望 getTargets，这里量清楚报什么
    try {
      await chrome.debugger.attach({tabId: page.id}, '1.3');
      push('5.重复 attach', 'ok（不报错）');
    } catch (e) {
      push('5.重复 attach', 'THROW ' + String((e && e.message) || e));
    }
    await chrome.debugger.detach({tabId: page.id});
    push('5.detach', 'ok');
    push('5.detach 后 getTargets',
         (await chrome.debugger.getTargets())
            .filter(t => t.tabId === page.id)
            .map(t => 'attached=' + t.attached));

    // 6. 太郎的去重判断只看 getTargets 的 attached。上面量到「刚 detach 完还
    //    attached=true」，那太郎下一次进战斗就会跳过 attach、直接 sendCommand。
    //    这句量的就是那条路能不能走通：没自己 attach 过的目标上 sendCommand。
    try {
      await chrome.debugger.sendCommand({tabId: page.id}, 'Network.enable', {});
      push('6.未 attach 直接 sendCommand', 'ok');
    } catch (e) {
      push('6.未 attach 直接 sendCommand', 'THROW ' + String((e && e.message) || e));
    }

    // 7. 逐字复现还原后的 Ff（一模一样），看它在「attached 被别人点亮」的
    //    真实局面下到底做了什么：跳过 attach？报错？帧还来不来？
    const seen2 = [];
    chrome.debugger.onEvent.addListener((src, method, params) => {
      if (src.tabId !== page.id || method !== 'Network.webSocketFrameReceived') return;
      const d = (params && params.response && params.response.payloadData) || '';
      if (d.substring(0, 2) === '42') seen2.push(d);
    });
    const before = globalThis.__probeDials || 0;
    void before;
    async function Ff(e) {
      let t = {tabId: e};
      (await chrome.debugger.getTargets()).some(x => x.tabId === e && x.attached)
        || await chrome.debugger.attach(t, '1.3');
      await chrome.debugger.sendCommand(t, 'Network.enable');
    }
    let skippedAttach = null;
    try {
      await Ff(page.id);
      push('7.Ff 逐字复现', 'ok');
    } catch (e) {
      push('7.Ff 逐字复现', 'THROW ' + String((e && e.message) || e));
    }
    push('7.Ff 之后 垫片自有会话',
         JSON.stringify(Array.from(globalThis.__grancypherExtDbgMine || [])));
    await new Promise(r => setTimeout(r, 9000));
    push('7.Ff 之后 8 秒内收到 42 帧', seen2.length);
    // 现在到底是不是「自己 attach 过」：能 detach 成功才算太郎真的挂着
    try {
      await chrome.debugger.detach({tabId: page.id});
      push('7.Ff 之后 detach', 'ok（说明 Ff 确实自己 attach 了）');
    } catch (e) {
      push('7.Ff 之后 detach', 'THROW ' + String((e && e.message) || e));
    }
    skippedAttach = 'see detach';
    void skippedAttach;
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
    if not os.path.isdir(EXT_DIR):
        print("没有太郎目录 %s" % EXT_DIR)
        return 2

    os.makedirs(PROFILE_DIR, exist_ok=True)
    if os.path.exists(SETTINGS):
        shutil.copyfile(SETTINGS, BACKUP)
        with open(SETTINGS, encoding="utf-8") as handle:
            data = json.load(handle)
    else:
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
    for t in (threading.Thread(target=serve_http, args=(lines, stop), daemon=True),
              threading.Thread(target=serve_ws, args=(lines, stop), daemon=True)):
        t.start()

    env = dict(os.environ)
    env["GRANCYPHER_DISABLE_GPU"] = "1"
    env["GRANCYPHER_NO_CHANGELOG"] = "1"
    for stale in (host_log_path(), os.path.join(PROFILE_DIR, "cef_internal.log")):
        if os.path.exists(stale):
            os.remove(stale)
    proc = subprocess.Popen([EXE, "--profile", PROFILE], cwd=PROFILE_DIR, env=env,
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    log_path = host_log_path()
    try:
        if not wait_for(r"主框架加载完成", log_path, 90):
            log(lines, "主页没加载完，日志尾部：")
            log(lines, read(log_path)[-1200:])
            return 3
        wait_for(r"扩展加载结束", log_path, 60)
        time.sleep(2.0)
        port = int(re.findall(r"调试端口: (\d+)", read(log_path))[-1])
        log(lines, "调试端口: %d（这个实例是我自己起的）" % port)

        text = read(log_path)
        for line in text.splitlines():
            if "扩展" in line:
                log(lines, "  [外壳日志] " + line.strip()[:200])

        targets = CDP.list_targets(port)
        sw = next((t for t in targets
                   if t.get("type") == "service_worker" and TAROU_ID in t.get("url", "")),
                  None)
        if not sw:
            log(lines, "太郎 SW 没起来，targets=%s" % [(t.get("type"), t.get("url"))
                                                      for t in targets][:8])
            return 4
        log(lines, "太郎 SW target: %s" % sw.get("url"))
        with CDP(sw["webSocketDebuggerUrl"]) as cdp:
            res = cdp.send("Runtime.evaluate",
                           {"expression": EXPERIMENT, "returnByValue": True,
                            "awaitPromise": True}, timeout=90)
            raw = res.get("result", {}).get("value")
            if raw is None:
                log(lines, "实验没返回：%s" % json.dumps(res)[:500])
                return 5
            for label, value in json.loads(raw):
                log(lines, "  %-26s %s" % (label, str(value)[:320]))
        with open(OUT, "w", encoding="utf-8") as handle:
            handle.write("\n".join(lines) + "\n")
        log(lines, "写入 %s" % OUT)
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
