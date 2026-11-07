// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/browser_cdp.h"

#include <ws2tcpip.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <string>

#include "grancypher/host/host_log.h"

namespace grancypher {
namespace {

// Winsock 只需要初始化一次。用函数内静态变量做懒初始化，顺便拿到
// 失败状态——WSAStartup 失败的话后面所有 socket 调用都会返回
// WSANOTINITIALISED，不如在这里一次性说清楚。
bool EnsureWinsock(std::string* error) {
  static bool ready = false;
  static std::string failure;
  if (ready) {
    return true;
  }
  if (!failure.empty()) {
    *error = failure;
    return false;
  }
  WSADATA data = {};
  const int rc = ::WSAStartup(MAKEWORD(2, 2), &data);
  if (rc != 0) {
    failure = "WSAStartup 失败 rc=" + std::to_string(rc);
    *error = failure;
    return false;
  }
  ready = true;
  return true;
}

std::string SocketErrorText(const char* what) {
  return std::string(what) + " 失败 code=" + std::to_string(::WSAGetLastError());
}

// ---- base64（只为 Sec-WebSocket-Key 服务）----
std::string Base64(const unsigned char* data, size_t size) {
  static const char kAlphabet[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((size + 2) / 3 * 4);
  size_t i = 0;
  while (i + 2 < size) {
    const unsigned int triple =
        (static_cast<unsigned int>(data[i]) << 16) |
        (static_cast<unsigned int>(data[i + 1]) << 8) |
        static_cast<unsigned int>(data[i + 2]);
    out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
    out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
    out.push_back(kAlphabet[(triple >> 6) & 0x3F]);
    out.push_back(kAlphabet[triple & 0x3F]);
    i += 3;
  }
  const size_t rest = size - i;
  if (rest == 1) {
    const unsigned int triple = static_cast<unsigned int>(data[i]) << 16;
    out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
    out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
    out += "==";
  } else if (rest == 2) {
    const unsigned int triple =
        (static_cast<unsigned int>(data[i]) << 16) |
        (static_cast<unsigned int>(data[i + 1]) << 8);
    out.push_back(kAlphabet[(triple >> 18) & 0x3F]);
    out.push_back(kAlphabet[(triple >> 12) & 0x3F]);
    out.push_back(kAlphabet[(triple >> 6) & 0x3F]);
    out.push_back('=');
  }
  return out;
}

// Sec-WebSocket-Key 只需要 16 个「看起来随机」的字节，不承担安全职责
// （这是 loopback 上的明文 WS，本来就无鉴权）。用时间戳打散足够，
// 不值得为它引入 BCryptGenRandom。
std::string MakeWebSocketKey() {
  unsigned char bytes[16] = {};
  LARGE_INTEGER counter = {};
  ::QueryPerformanceCounter(&counter);
  unsigned long long seed = static_cast<unsigned long long>(counter.QuadPart);
  seed ^= static_cast<unsigned long long>(::GetTickCount64()) << 17;
  seed ^= reinterpret_cast<uintptr_t>(&counter);
  for (int i = 0; i < 16; ++i) {
    seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
    bytes[i] = static_cast<unsigned char>((seed >> 33) & 0xFF);
  }
  return Base64(bytes, sizeof(bytes));
}

// ---- 极简 JSON 辅助 ----
//
// 只处理我们自己发的/收的这几种形状，不做通用解析器。真需要通用解析时
// 用 CefParseJSON（CEF 自带），但那要走 CefValue，对这里几十字节的
// 负载属于杀鸡用牛刀。
std::string EscapeJsonString(const std::string& text) {
  std::string out;
  out.reserve(text.size() + 8);
  for (const char ch : text) {
    switch (ch) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (static_cast<unsigned char>(ch) < 0x20) {
          char buffer[8] = {};
          ::snprintf(buffer, sizeof(buffer), "\\u%04x", ch & 0xFF);
          out += buffer;
        } else {
          out.push_back(ch);
        }
    }
  }
  return out;
}

// 找到 "key" 后面那个值开始的位置（已经跳过冒号和空白）。
//
// 必须容忍空白：CDP 的方法结果是紧凑 JSON（`"id":"abc"`），但
// `/json/version` 和 `/json/list` 是**美化输出**（`"webSocketDebuggerUrl": "ws://..."`，
// 冒号后面有空格）。一开始只认紧凑格式，结果就是「响应 200 但找不到字段」。
size_t FindValueStart(const std::string& json, const std::string& key) {
  const std::string needle = "\"" + key + "\"";
  size_t pos = json.find(needle);
  while (pos != std::string::npos) {
    size_t cursor = pos + needle.size();
    while (cursor < json.size() &&
           (json[cursor] == ' ' || json[cursor] == '\t' ||
            json[cursor] == '\r' || json[cursor] == '\n')) {
      ++cursor;
    }
    if (cursor < json.size() && json[cursor] == ':') {
      ++cursor;
      while (cursor < json.size() &&
             (json[cursor] == ' ' || json[cursor] == '\t' ||
              json[cursor] == '\r' || json[cursor] == '\n')) {
        ++cursor;
      }
      return cursor;
    }
    pos = json.find(needle, pos + 1);
  }
  return std::string::npos;
}

// 在 |json| 里找 "key":"value"，返回反转义后的 value。
bool FindJsonString(const std::string& json,
                    const std::string& key,
                    std::string* value) {
  size_t pos = FindValueStart(json, key);
  if (pos == std::string::npos || pos >= json.size() || json[pos] != '"') {
    return false;
  }
  ++pos;
  std::string out;
  while (pos < json.size()) {
    const char ch = json[pos++];
    if (ch == '"') {
      *value = out;
      return true;
    }
    if (ch == '\\' && pos < json.size()) {
      const char escaped = json[pos++];
      switch (escaped) {
        case 'n':
          out.push_back('\n');
          break;
        case 'r':
          out.push_back('\r');
          break;
        case 't':
          out.push_back('\t');
          break;
        case 'u': {
          // 只做「跳过 4 个十六进制」——扩展 ID 和错误文本里基本不会出现
          // 需要还原的 \u 转义，还原错了也只是日志不好看。
          if (pos + 4 <= json.size()) {
            pos += 4;
          }
          break;
        }
        default:
          out.push_back(escaped);
      }
      continue;
    }
    out.push_back(ch);
  }
  return false;
}

// 找 "key":<int>
bool FindJsonInt(const std::string& json, const std::string& key, int* value) {
  const size_t pos = FindValueStart(json, key);
  if (pos == std::string::npos) {
    return false;
  }
  char* end = nullptr;
  const long parsed = std::strtol(json.c_str() + pos, &end, 10);
  if (end == json.c_str() + pos) {
    return false;
  }
  *value = static_cast<int>(parsed);
  return true;
}

bool HasJsonKey(const std::string& json, const std::string& key) {
  return FindValueStart(json, key) != std::string::npos;
}

// 这一帧**第一个**顶层键叫什么。
//
// 为什么不能直接 find("id")：CDP 的响应是 `{"id":1,"result":…}`，事件是
// `{"method":"…","params":…}`（flattened session 还会在最前面塞
// `sessionId`）。而事件的 params 里也可能有个叫 id 的字段（`TargetInfo`
// 之外的一些域就有），所以「文本里有没有 "id"」不能用来分诊——分错一次
// 就是把事件丢掉、或把响应当事件攒起来。只看第一个键，两边都稳。
std::string FirstTopLevelKey(const std::string& json) {
  size_t pos = json.find('{');
  if (pos == std::string::npos) {
    return std::string();
  }
  ++pos;
  while (pos < json.size() && ::isspace(static_cast<unsigned char>(json[pos]))) {
    ++pos;
  }
  if (pos >= json.size() || json[pos] != '"') {
    return std::string();  // `{}` 或畸形帧
  }
  ++pos;
  std::string key;
  while (pos < json.size() && json[pos] != '"') {
    if (json[pos] == '\\' && pos + 1 < json.size()) {
      ++pos;  // 转义：跳过被转义的那个字符
    }
    key.push_back(json[pos]);
    ++pos;
  }
  return key;
}

// ---- 打断事件 ----
//
// 见 browser_cdp.h 的 SetCdpInterruptEvent 说明。线程局部，只有轮询 /
// 装载扩展的工作线程会设；没设的线程保持原来的整段超时行为。
thread_local HANDLE g_cdp_interrupt = nullptr;

bool InterruptRequested() {
  return g_cdp_interrupt != nullptr &&
         ::WaitForSingleObject(g_cdp_interrupt, 0) == WAIT_OBJECT_0;
}

// 打断粒度。等待被切成这么多毫秒一段，所以调用方最多晚这么多毫秒发现
// 「已经不用再等了」。
constexpr int kInterruptSliceMs = 100;

void InterruptibleSleep(int ms) {
  if (g_cdp_interrupt == nullptr) {
    ::Sleep(static_cast<DWORD>(ms));
    return;
  }
  ::WaitForSingleObject(g_cdp_interrupt, static_cast<DWORD>(ms));
}

// select() 等可读。带打断：分片等待，事件一置起就当作「没等到」返回，
// 让上层的中断检查立刻收场。
bool WaitReadable(SOCKET socket, int timeout_ms) {
  if (g_cdp_interrupt == nullptr) {
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(socket, &read_set);
    timeval timeout = {};
    timeout.tv_sec = timeout_ms / 1000;
    timeout.tv_usec = (timeout_ms % 1000) * 1000;
    return ::select(0, &read_set, nullptr, nullptr, &timeout) > 0;
  }

  int remaining = timeout_ms;
  while (remaining > 0) {
    if (InterruptRequested()) {
      return false;
    }
    const int slice =
        remaining < kInterruptSliceMs ? remaining : kInterruptSliceMs;
    fd_set read_set;
    FD_ZERO(&read_set);
    FD_SET(socket, &read_set);
    timeval timeout = {};
    timeout.tv_sec = slice / 1000;
    timeout.tv_usec = (slice % 1000) * 1000;
    const int rc = ::select(0, &read_set, nullptr, nullptr, &timeout);
    if (rc != 0) {
      return rc > 0;  // 可读（>0）或出错（<0），都不用再等下一片
    }
    remaining -= slice;
  }
  return false;
}

bool SendAll(SOCKET socket, const char* data, size_t size) {
  size_t sent = 0;
  while (sent < size) {
    const int chunk = ::send(socket, data + sent,
                             static_cast<int>(size - sent), 0);
    if (chunk <= 0) {
      return false;
    }
    sent += static_cast<size_t>(chunk);
  }
  return true;
}

}  // namespace

void SetCdpInterruptEvent(void* event_handle) {
  g_cdp_interrupt = static_cast<HANDLE>(event_handle);
}

int PickFreePort() {
  std::string error;
  if (!EnsureWinsock(&error)) {
    return 0;
  }
  SOCKET probe = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (probe == INVALID_SOCKET) {
    return 0;
  }
  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
  address.sin_port = 0;  // 让系统挑
  int port = 0;
  if (::bind(probe, reinterpret_cast<sockaddr*>(&address), sizeof(address)) ==
      0) {
    sockaddr_in bound = {};
    int length = sizeof(bound);
    if (::getsockname(probe, reinterpret_cast<sockaddr*>(&bound), &length) ==
        0) {
      port = ::ntohs(bound.sin_port);
    }
  }
  ::closesocket(probe);
  return port;
}

BrowserCdp::~BrowserCdp() {
  Close();
}

void BrowserCdp::Close() {
  if (socket_ != INVALID_SOCKET) {
    // 先发 close 帧（opcode 0x8，状态码 1000 正常关闭）。发不出去也无所谓，
    // 内核那边会把它当异常断开处理，不影响什么。
    const char close_frame[] = {static_cast<char>(0x88), 0x02, 0x03,
                                static_cast<char>(0xE8)};
    ::send(socket_, close_frame, sizeof(close_frame), 0);
    ::closesocket(socket_);
    socket_ = INVALID_SOCKET;
  }
  inbox_.clear();
  events_.clear();
}

bool BrowserCdp::Connect(int port, std::string* error, int timeout_ms) {
  if (port <= 0) {
    *error = "调试端口无效";
    return false;
  }
  if (!EnsureWinsock(error)) {
    return false;
  }

  std::string path;
  if (!HttpGetBrowserPath(port, &path, error, timeout_ms)) {
    return false;
  }
  if (!OpenSocket(port, error, timeout_ms)) {
    return false;
  }
  if (!Handshake("127.0.0.1", path, error)) {
    Close();
    return false;
  }
  LogCdp("browser 级 CDP 已连接 " + path);
  return true;
}

bool BrowserCdp::HttpGetBrowserPath(int port,
                                    std::string* path,
                                    std::string* error,
                                    int timeout_ms) {
  // 内核可能还没起好，带重试。
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  std::string last_error = "未知错误";
  while (::GetTickCount64() < deadline && !InterruptRequested()) {
    SOCKET probe = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (probe == INVALID_SOCKET) {
      *error = SocketErrorText("socket");
      return false;
    }
    sockaddr_in address = {};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
    address.sin_port = ::htons(static_cast<unsigned short>(port));
    if (::connect(probe, reinterpret_cast<sockaddr*>(&address),
                  sizeof(address)) != 0) {
      last_error = SocketErrorText("connect");
      ::closesocket(probe);
      InterruptibleSleep(120);
      continue;
    }

    // 必须 HTTP/1.1。实测内核的 DevTools 服务器对 HTTP/1.0 的请求回一个
    // 空响应（连接直接关掉），什么都不给——一开始就是这么被坑的。
    const std::string request =
        "GET /json/version HTTP/1.1\r\n"
        "Host: 127.0.0.1:" +
        std::to_string(port) + "\r\n" +
        "Accept: */*\r\n" + "Connection: close\r\n\r\n";
    if (!SendAll(probe, request.data(), request.size())) {
      last_error = SocketErrorText("send");
      ::closesocket(probe);
      InterruptibleSleep(120);
      continue;
    }

    std::string response;
    char buffer[2048] = {};
    bool read_ok = false;
    while (true) {
      // 必须用 select 兜住：内核的 DevTools 服务器在「刚 bind 上但还没
      // 起好」的瞬间会 accept 连接却不回数据，裸 recv 会一直阻塞。
      if (!WaitReadable(probe, 500)) {
        break;  // 这次没等到，交给外层重试
      }
      const int got = ::recv(probe, buffer, sizeof(buffer), 0);
      if (got < 0) {
        break;
      }
      if (got == 0) {
        read_ok = true;  // 对端正常关闭
        break;
      }
      response.append(buffer, static_cast<size_t>(got));
      if (response.size() > 64 * 1024) {
        read_ok = true;
        break;
      }
      // 已经收全（有 Content-Length 或已经看到空行结尾）就不用再等。
      if (response.find("\r\n\r\n") != std::string::npos &&
          response.find("\"webSocketDebuggerUrl\"") != std::string::npos) {
        read_ok = true;
        break;
      }
    }
    ::closesocket(probe);

    if (!read_ok && response.empty()) {
      last_error = "调试端点无响应（请求已发出，500ms 内没收到任何字节）";
      InterruptibleSleep(120);
      continue;
    }

    // 从 webSocketDebuggerUrl 里切出 /devtools/browser/<guid>。
    std::string url;
    if (FindJsonString(response, "webSocketDebuggerUrl", &url)) {
      const size_t scheme = url.find("://");
      if (scheme != std::string::npos) {
        const size_t slash = url.find('/', scheme + 3);
        if (slash != std::string::npos) {
          *path = url.substr(slash);
          return true;
        }
      }
      last_error = "webSocketDebuggerUrl 里没有路径: " + url;
    } else {
      // 把响应头带上，否则「为什么没有这个字段」只能靠猜。
      const size_t head_end = response.find("\r\n\r\n");
      last_error = "响应里没有 webSocketDebuggerUrl，响应头: " +
                   response.substr(0, head_end == std::string::npos
                                          ? 160
                                          : head_end);
    }
    InterruptibleSleep(120);
  }

  *error = "连不上内核调试端点（端口 " + std::to_string(port) + "）：" +           last_error;
  return false;
}

bool BrowserCdp::OpenSocket(int port, std::string* error, int timeout_ms) {
  socket_ = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (socket_ == INVALID_SOCKET) {
    *error = SocketErrorText("socket");
    return false;
  }
  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
  address.sin_port = ::htons(static_cast<unsigned short>(port));
  if (::connect(socket_, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) != 0) {
    *error = SocketErrorText("connect");
    ::closesocket(socket_);
    socket_ = INVALID_SOCKET;
    return false;
  }
  return true;
}

bool BrowserCdp::Handshake(const std::string& host,
                           const std::string& path,
                           std::string* error) {
  const std::string request =
      "GET " + path + " HTTP/1.1\r\n" + "Host: " + host + "\r\n" +
      "Upgrade: websocket\r\n" + "Connection: Upgrade\r\n" +
      "Sec-WebSocket-Key: " + MakeWebSocketKey() + "\r\n" +
      "Sec-WebSocket-Version: 13\r\n\r\n";
  if (!SendAll(socket_, request.data(), request.size())) {
    *error = SocketErrorText("握手发送");
    return false;
  }

  std::string response;
  char buffer[1024] = {};
  const ULONGLONG deadline = ::GetTickCount64() + 5000;
  while (response.find("\r\n\r\n") == std::string::npos) {
    if (InterruptRequested()) {
      *error = "握手等待被打断";
      return false;
    }
    if (::GetTickCount64() > deadline) {
      *error = "握手响应超时";
      return false;
    }
    if (!WaitReadable(socket_, 1000)) {
      continue;
    }
    const int got = ::recv(socket_, buffer, sizeof(buffer), 0);
    if (got <= 0) {
      *error = SocketErrorText("握手接收");
      return false;
    }
    response.append(buffer, static_cast<size_t>(got));
  }

  if (response.find("101") == std::string::npos) {
    const size_t line_end = response.find("\r\n");
    *error = "握手被拒: " + response.substr(0, line_end);
    return false;
  }
  // 握手响应后面可能已经跟着第一帧的数据，留在 inbox_ 里。
  const size_t header_end = response.find("\r\n\r\n") + 4;
  if (header_end < response.size()) {
    inbox_ = response.substr(header_end);
  }
  return true;
}

bool BrowserCdp::SendText(const std::string& payload, std::string* error) {
  std::string frame;
  frame.push_back(static_cast<char>(0x81));  // FIN + text

  const size_t size = payload.size();
  if (size < 126) {
    frame.push_back(static_cast<char>(0x80 | size));
  } else if (size <= 0xFFFF) {
    frame.push_back(static_cast<char>(0x80 | 126));
    frame.push_back(static_cast<char>((size >> 8) & 0xFF));
    frame.push_back(static_cast<char>(size & 0xFF));
  } else {
    frame.push_back(static_cast<char>(0x80 | 127));
    for (int shift = 56; shift >= 0; shift -= 8) {
      frame.push_back(static_cast<char>((static_cast<unsigned long long>(size) >>
                                         shift) &
                                        0xFF));
    }
  }

  // 客户端 → 服务端必须掩码。用递增的简单掩码键即可（明文 loopback）。
  unsigned char mask[4] = {};
  const unsigned int seed =
      static_cast<unsigned int>(::GetTickCount()) ^
      static_cast<unsigned int>(size * 2654435761u);
  mask[0] = static_cast<unsigned char>(seed & 0xFF);
  mask[1] = static_cast<unsigned char>((seed >> 8) & 0xFF);
  mask[2] = static_cast<unsigned char>((seed >> 16) & 0xFF);
  mask[3] = static_cast<unsigned char>((seed >> 24) & 0xFF);
  for (const unsigned char byte : mask) {
    frame.push_back(static_cast<char>(byte));
  }
  for (size_t i = 0; i < size; ++i) {
    frame.push_back(
        static_cast<char>(static_cast<unsigned char>(payload[i]) ^ mask[i % 4]));
  }

  if (!SendAll(socket_, frame.data(), frame.size())) {
    *error = SocketErrorText("发送帧");
    return false;
  }
  return true;
}

bool BrowserCdp::ReadText(std::string* payload,
                          int timeout_ms,
                          std::string* error) {
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;

  while (true) {
    // 先看看 inbox_ 里有没有完整的帧。
    while (inbox_.size() >= 2) {
      const unsigned char first = static_cast<unsigned char>(inbox_[0]);
      const unsigned char second = static_cast<unsigned char>(inbox_[1]);
      const bool masked = (second & 0x80) != 0;
      unsigned long long length = second & 0x7F;
      size_t offset = 2;
      if (length == 126) {
        if (inbox_.size() < offset + 2) {
          break;
        }
        length = (static_cast<unsigned char>(inbox_[offset]) << 8) |
                 static_cast<unsigned char>(inbox_[offset + 1]);
        offset += 2;
      } else if (length == 127) {
        if (inbox_.size() < offset + 8) {
          break;
        }
        length = 0;
        for (int i = 0; i < 8; ++i) {
          length = (length << 8) | static_cast<unsigned char>(inbox_[offset + i]);
        }
        offset += 8;
      }
      unsigned char mask[4] = {};
      if (masked) {
        if (inbox_.size() < offset + 4) {
          break;
        }
        for (int i = 0; i < 4; ++i) {
          mask[i] = static_cast<unsigned char>(inbox_[offset + i]);
        }
        offset += 4;
      }
      if (inbox_.size() < offset + length) {
        break;  // 帧还没收全
      }

      std::string body = inbox_.substr(offset, static_cast<size_t>(length));
      inbox_.erase(0, offset + static_cast<size_t>(length));
      if (masked) {
        for (size_t i = 0; i < body.size(); ++i) {
          body[i] = static_cast<char>(static_cast<unsigned char>(body[i]) ^
                                      mask[i % 4]);
        }
      }

      const int opcode = first & 0x0F;
      if (opcode == 0x1) {  // text
        *payload = std::move(body);
        return true;
      }
      if (opcode == 0x8) {  // close
        *error = "对端关闭了 WebSocket";
        return false;
      }
      if (opcode == 0x9) {  // ping → 回 pong
        std::string pong;
        pong.push_back(static_cast<char>(0x8A));
        if (body.size() < 126) {
          pong.push_back(static_cast<char>(0x80 | body.size()));
        } else {
          pong.push_back(static_cast<char>(0x80 | 126));
          pong.push_back(static_cast<char>((body.size() >> 8) & 0xFF));
          pong.push_back(static_cast<char>(body.size() & 0xFF));
        }
        const unsigned char pong_mask[4] = {0x11, 0x22, 0x33, 0x44};
        for (const unsigned char byte : pong_mask) {
          pong.push_back(static_cast<char>(byte));
        }
        for (size_t i = 0; i < body.size(); ++i) {
          pong.push_back(static_cast<char>(
              static_cast<unsigned char>(body[i]) ^ pong_mask[i % 4]));
        }
        ::send(socket_, pong.data(), static_cast<int>(pong.size()), 0);
      }
      // 其余 opcode（pong / binary / continuation）忽略。
    }

    if (InterruptRequested()) {
      *error = "等待 CDP 响应被打断";
      return false;
    }
    if (::GetTickCount64() > deadline) {
      *error = "等待 CDP 响应超时";
      return false;
    }
    if (!WaitReadable(socket_, 200)) {
      continue;
    }
    char buffer[8192] = {};
    const int got = ::recv(socket_, buffer, sizeof(buffer), 0);
    if (got <= 0) {
      *error = SocketErrorText("接收");
      return false;
    }
    inbox_.append(buffer, static_cast<size_t>(got));
  }
}

bool BrowserCdp::Call(const std::string& method,
                      const std::string& params_json,
                      std::string* result_json,
                      std::string* error,
                      int timeout_ms,
                      const std::string* session_id) {
  if (!connected()) {
    *error = "WebSocket 未连接";
    return false;
  }

  const int id = next_id_++;
  const std::string params =
      params_json.empty() ? std::string("{}") : params_json;
  // sessionId 放在 id 后面：flattened session 的命令靠它路由到那个 target，
  // 不带就是发给 browser 自己。
  const std::string session_field =
      (session_id != nullptr && !session_id->empty())
          ? ",\"sessionId\":\"" + EscapeJsonString(*session_id) + "\""
          : std::string();
  const std::string message = "{\"id\":" + std::to_string(id) + session_field +
                              ",\"method\":\"" + EscapeJsonString(method) +
                              "\",\"params\":" + params + "}";
  if (!SendText(message, error)) {
    return false;
  }

  // 等到 id 匹配的那条为止。中间读到的都是事件（第一个键是 method），
  // 一条都不丢——给 service worker 下断点、等 Debugger.paused 全靠它们。
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  while (::GetTickCount64() < deadline && !InterruptRequested()) {
    std::string frame;
    if (!ReadText(&frame, timeout_ms, error)) {
      return false;
    }
    int frame_id = 0;
    if (FirstTopLevelKey(frame) != "id" ||
        !FindJsonInt(frame, "id", &frame_id) || frame_id != id) {
      RememberEvent(frame);
      continue;
    }
    if (HasJsonKey(frame, "error")) {
      std::string message_text;
      if (!FindJsonString(frame, "message", &message_text)) {
        message_text = frame;
      }
      *error = method + " 失败: " + message_text;
      return false;
    }
    if (result_json != nullptr) {
      *result_json = frame;
    }
    return true;
  }
  *error =
      method + (InterruptRequested() ? " 等待响应被打断" : " 等待响应超时");
  return false;
}

void BrowserCdp::RememberEvent(const std::string& frame) {
  // 上限只防「挂了很久、内核一直在广播」把内存吃掉。丢的是最老的，
  // 而调用方等的都是刚发生的那条（谁出生、谁停住），所以丢旧的不影响正确性；
  // 真要等的那条被丢了，等待只会超时，然后走事后补装的兜底。
  if (events_.size() >= kMaxBufferedEvents) {
    events_.pop_front();
  }
  events_.push_back(frame);
}

bool BrowserCdp::WaitForEvent(const std::string& method,
                              std::string* frame_json,
                              std::string* error,
                              int timeout_ms) {
  if (!connected()) {
    *error = "WebSocket 未连接";
    return false;
  }
  const std::string label = method.empty() ? "CDP 事件" : method;
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  int read_failures = 0;
  for (;;) {
    // 先把攒下来的看完：事件常常比触发它的响应更早到达（比如
    // Target.attachedToTarget 在 Extensions.loadUnpacked 返回之前就来），
    // 所以「先 Call 再等事件」的顺序不能假定队列是空的。
    for (auto it = events_.begin(); it != events_.end(); ++it) {
      std::string name;
      if (FirstTopLevelKey(*it) != "method" ||
          !FindJsonString(*it, "method", &name)) {
        continue;  // 攒下来的杂帧（别的 id 的响应），不是事件
      }
      if (!method.empty() && name != method) {
        continue;
      }
      *frame_json = std::move(*it);
      events_.erase(it);
      return true;
    }
    if (InterruptRequested()) {
      *error = "等待 " + label + " 被打断";
      return false;
    }
    if (::GetTickCount64() >= deadline) {
      *error = "等待 " + label + " 超时";
      return false;
    }
    // 切片式等：可读才去读，读不动就回到上面的「先看队列 + 查有没有被叫停」。
    if (!WaitReadable(socket_, 100)) {
      continue;
    }
    std::string frame;
    std::string read_error;
    if (!ReadText(&frame, 500, &read_error)) {
      // 「可读但一条完整帧都没凑出来」和「对端关了」在这里长得一样，所以不
      // 认错误文本，只数次数：socket 断开时 recv 立刻失败，连着三次就收（几毫秒）；
      // 偶发的慢帧还有两次机会，等不到也只是走调用方的兜底路径。
      if (++read_failures >= 3) {
        *error = "读取 " + label + " 失败: " + read_error;
        return false;
      }
      continue;
    }
    read_failures = 0;
    if (FirstTopLevelKey(frame) == "id") {
      continue;  // 响应，不是事件
    }
    events_.push_back(std::move(frame));
    if (events_.size() > kMaxBufferedEvents) {
      events_.pop_front();
    }
  }
}

bool BrowserCdp::ConnectPath(int port,
                             const std::string& path,
                             std::string* error,
                             int timeout_ms) {
  if (port <= 0) {
    *error = "调试端口无效";
    return false;
  }
  if (!EnsureWinsock(error)) {
    return false;
  }
  if (!OpenSocket(port, error, timeout_ms)) {
    return false;
  }
  if (!Handshake("127.0.0.1", path, error)) {
    Close();
    return false;
  }
  return true;
}

bool BrowserCdp::HttpGet(int port,
                         const std::string& path,
                         std::string* body,
                         std::string* error,
                         int timeout_ms) {
  if (!EnsureWinsock(error)) {
    return false;
  }
  SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  if (socket == INVALID_SOCKET) {
    *error = SocketErrorText("socket");
    return false;
  }
  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
  address.sin_port = ::htons(static_cast<unsigned short>(port));
  if (::connect(socket, reinterpret_cast<sockaddr*>(&address),
                sizeof(address)) != 0) {
    *error = SocketErrorText("connect");
    ::closesocket(socket);
    return false;
  }

  // 内核只认 HTTP/1.1（见 HttpGetBrowserPath 的注释）。
  const std::string request =
      "GET " + path + " HTTP/1.1\r\n" + "Host: 127.0.0.1:" +
      std::to_string(port) + "\r\n" + "Accept: */*\r\n" +
      "Connection: close\r\n\r\n";
  if (!SendAll(socket, request.data(), request.size())) {
    *error = SocketErrorText("send");
    ::closesocket(socket);
    return false;
  }

  std::string response;
  const ULONGLONG deadline = ::GetTickCount64() + timeout_ms;
  char buffer[4096] = {};
  while (::GetTickCount64() < deadline && !InterruptRequested()) {
    if (!WaitReadable(socket, 200)) {
      continue;
    }
    const int got = ::recv(socket, buffer, sizeof(buffer), 0);
    if (got < 0) {
      *error = SocketErrorText("接收");
      ::closesocket(socket);
      return false;
    }
    if (got == 0) {
      break;
    }
    response.append(buffer, static_cast<size_t>(got));
    if (response.size() > 4 * 1024 * 1024) {
      break;
    }
  }
  ::closesocket(socket);

  // 被打断时宁可什么都不给：半截 JSON 只会让调用方以为「这个 target 没了」。
  if (InterruptRequested()) {
    *error = "DevTools HTTP 读取被打断";
    return false;
  }
  const size_t line_end = response.find("\r\n");
  if (response.empty() || line_end == std::string::npos) {
    *error = "DevTools HTTP 端点无响应";
    return false;
  }
  if (response.find(" 200 ") == std::string::npos) {
    *error = "DevTools HTTP 状态异常: " + response.substr(0, line_end);
    return false;
  }
  const size_t header_end = response.find("\r\n\r\n");
  if (header_end == std::string::npos) {
    *error = "DevTools HTTP 响应头不完整";
    return false;
  }
  *body = response.substr(header_end + 4);
  return true;
}

bool BrowserCdp::EvaluateString(const std::string& expression,
                                std::string* value,
                                std::string* error,
                                int timeout_ms) {
  const std::string params =
      "{\"expression\":\"" + EscapeJsonString(expression) +
      "\",\"awaitPromise\":true,\"returnByValue\":true}";
  std::string response;
  if (!Call("Runtime.evaluate", params, &response, error, timeout_ms)) {
    return false;
  }
  if (HasJsonKey(response, "exceptionDetails")) {
    std::string description;
    if (!FindJsonString(response, "description", &description)) {
      description = response;
    }
    *error = "表达式抛出异常: " + description;
    return false;
  }
  // 响应形如 {"id":N,"result":{"result":{"type":"string","value":"..."}}}。
  // value 里的引号是转义的，FindJsonString 会还原。
  if (!FindJsonString(response, "value", value)) {
    *error = "Runtime.evaluate 没有返回字符串结果: " + response;
    return false;
  }
  return true;
}

bool BrowserCdp::LoadUnpacked(const std::string& directory,
                              std::string* extension_id,
                              std::string* error) {
  const std::string params = "{\"path\":\"" + EscapeJsonString(directory) +
                             "\"}";
  std::string response;
  if (!Call("Extensions.loadUnpacked", params, &response, error)) {
    return false;
  }
  if (extension_id != nullptr) {
    // 响应形如 {"id":1,"result":{"id":"abcdef..."}}，取里层 id。
    std::string inner;
    // 先跳过外层的 "id":N，再从剩余部分找 "id":"..."
    const size_t first = response.find("\"id\":");
    const size_t search_from =
        first == std::string::npos ? 0 : first + 5;
    const std::string tail = response.substr(search_from);
    if (!FindJsonString(tail, "id", &inner)) {
      inner.clear();
    }
    *extension_id = inner;
  }
  return true;
}

bool BrowserCdp::GetExtensions(std::string* json, std::string* error) {
  return Call("Extensions.getExtensions", "{}", json, error);
}

bool BrowserCdp::Uninstall(const std::string& extension_id,
                           std::string* error) {
  const std::string params =
      "{\"id\":\"" + EscapeJsonString(extension_id) + "\"}";
  return Call("Extensions.uninstall", params, nullptr, error);
}

}  // namespace grancypher
