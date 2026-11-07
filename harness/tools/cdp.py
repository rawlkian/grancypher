"""极简 CDP 客户端（纯标准库，自带 WebSocket 实现）。

为什么要自己写：环境里没有 websocket 库，而 pip 装包在这个工程里没必要。
RFC 6455 的客户端一侧只需要：握手 + 掩码文本帧 + 收帧，够用了。

用法：
    from cdp import CDP
    with CDP.connect_browser() as cdp:
        print(cdp.send("Extensions.getExtensions"))
"""

from __future__ import annotations

import base64
import json
import os
import socket
import struct
import urllib.request


def _http_get(path: str, port: int = 9222):
    opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
    url = "http://127.0.0.1:{}{}".format(port, path)
    with opener.open(url, timeout=10) as resp:
        return json.load(resp)


class CDP:
    def __init__(self, ws_url: str):
        # ws://127.0.0.1:9222/devtools/browser/<id>
        assert ws_url.startswith("ws://"), ws_url
        rest = ws_url[len("ws://"):]
        host_port, _, path = rest.partition("/")
        host, _, port_text = host_port.partition(":")
        self.host = host or "127.0.0.1"
        self.port = int(port_text or 80)
        self.path = "/" + path
        self._next_id = 0
        self._buffer = b""
        self._sock = socket.create_connection((self.host, self.port), timeout=15)
        self._handshake()

    # ---- WebSocket 底层 ----

    def _handshake(self) -> None:
        key = base64.b64encode(os.urandom(16)).decode()
        request = (
            "GET {} HTTP/1.1\r\n"
            "Host: {}:{}\r\n"
            "Upgrade: websocket\r\n"
            "Connection: Upgrade\r\n"
            "Sec-WebSocket-Key: {}\r\n"
            "Sec-WebSocket-Version: 13\r\n\r\n"
        ).format(self.path, self.host, self.port, key)
        self._sock.sendall(request.encode())

        data = b""
        while b"\r\n\r\n" not in data:
            chunk = self._sock.recv(4096)
            if not chunk:
                raise RuntimeError("WebSocket 握手被断开")
            data += chunk
        head, _, rest = data.partition(b"\r\n\r\n")
        if b"101" not in head.split(b"\r\n")[0]:
            raise RuntimeError("WebSocket 握手失败: " + head.decode(errors="replace"))
        self._buffer = rest

    def _send_text(self, text: str) -> None:
        payload = text.encode()
        header = bytearray([0x81])  # FIN + text
        length = len(payload)
        if length < 126:
            header.append(0x80 | length)
        elif length < 65536:
            header.append(0x80 | 126)
            header += struct.pack(">H", length)
        else:
            header.append(0x80 | 127)
            header += struct.pack(">Q", length)
        mask = os.urandom(4)
        header += mask
        masked = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))
        self._sock.sendall(bytes(header) + masked)

    def _read_exact(self, count: int) -> bytes:
        while len(self._buffer) < count:
            chunk = self._sock.recv(65536)
            if not chunk:
                raise RuntimeError("WebSocket 连接已关闭")
            self._buffer += chunk
        out, self._buffer = self._buffer[:count], self._buffer[count:]
        return out

    def _recv_text(self) -> str:
        chunks = []
        while True:
            first, second = self._read_exact(2)
            fin = first & 0x80
            opcode = first & 0x0F
            masked = second & 0x80
            length = second & 0x7F
            if length == 126:
                length = struct.unpack(">H", self._read_exact(2))[0]
            elif length == 127:
                length = struct.unpack(">Q", self._read_exact(8))[0]
            mask = self._read_exact(4) if masked else None
            payload = self._read_exact(length)
            if mask:
                payload = bytes(b ^ mask[i % 4] for i, b in enumerate(payload))

            if opcode == 0x8:  # close
                raise RuntimeError("服务端关闭了 WebSocket")
            if opcode == 0x9:  # ping -> pong
                self._sock.sendall(bytes([0x8A, 0x80]) + os.urandom(4))
                continue
            if opcode == 0xA:  # pong
                continue
            chunks.append(payload)
            if fin:
                return b"".join(chunks).decode("utf-8", errors="replace")

    # ---- CDP 层 ----

    def send(self, method: str, params: dict | None = None,
             timeout: float = 30.0, session_id: str | None = None) -> dict:
        self._next_id += 1
        message_id = self._next_id
        message = {"id": message_id, "method": method, "params": params or {}}
        if session_id:
            message["sessionId"] = session_id
        self._send_text(json.dumps(message))
        self._sock.settimeout(timeout)
        while True:
            incoming = json.loads(self._recv_text())
            if incoming.get("id") != message_id:
                continue  # 事件，忽略
            if "error" in incoming:
                raise RuntimeError("{} 失败: {}".format(method, incoming["error"]))
            return incoming.get("result", {})

    def close(self) -> None:
        try:
            self._sock.close()
        except OSError:
            pass

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()
        return False

    @classmethod
    def connect_browser(cls, port: int = 9222) -> "CDP":
        version = _http_get("/json/version", port)
        return cls(version["webSocketDebuggerUrl"])

    @staticmethod
    def list_targets(port: int = 9222):
        return _http_get("/json/list", port)
