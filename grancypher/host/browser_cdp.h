// Copyright 2026 Grancypher. All rights reserved.
//
// browser 级 CDP 客户端（WebSocket）。
//
// ===========================================================================
// 为什么除了 devtools_channel 还要这个
// ===========================================================================
//
// `DevToolsChannel` 走 `CefBrowserHost::ExecuteDevToolsMethod`，那是一条
// **page 级 session**。实测（2026-10-27，CEF 156）：
//
//     {"id":1,"error":{"code":-32000,"message":"Method not available."}}
//
// `Extensions.getExtensions` 和 `Extensions.loadUnpacked` 都是 **browser 域**
// 的命令，page session 下直接 `Method not available.`。
// `ExecuteDevToolsMethod` 没有 sessionId 参数，所以没法从 page session
// 跳到 browser session（`Target.attachToBrowserTarget` 返回的 sessionId
// 也无处可用）。
//
// 结论：扩展加载只能走 browser 端点。而 browser 端点只有 WebSocket。
// 于是这个文件存在——它是**唯一**为 `Extensions.*` 付的代价。
//
// 分工：
//   DevToolsChannel   page 级，进程内，无端口 —— 页面操作（reload / mute / DOM）
//   BrowserCdp        browser 级，WebSocket，要端口 —— 扩展加载 / Target 管理
//
// ===========================================================================
// 为什么手写 WebSocket 而不用 WinHTTP 的 WebSocket API
// ===========================================================================
//
//   * `WinHttpWebSocketConnect` 要 Windows 8+，且 API 形状（异步 + 回调）
//     比协议本身还复杂；
//   * 我们只需要「连 loopback、发小段文本、收小段文本」，没有分片、没有
//     扩展协商、没有 TLS。手写反而短、可控、好调试；
//   * 不引入新依赖（ws2_32 本来就链着）。
//
// 支持的帧：文本 / ping / pong / close，长度编码 7/16/64 位全支持。
// 不支持：分片（continuation）、扩展、二进制负载。CDP 用不到。

#ifndef GRANCYPHER_HOST_BROWSER_CDP_H_
#define GRANCYPHER_HOST_BROWSER_CDP_H_

#include <winsock2.h>

#include <deque>
#include <string>

namespace grancypher {

// 挑一个本地空闲端口。内核的 remote-debugging 端口用它，避免和
// 系统保留区间（本机实测 9323–9422）或别的进程撞车。
int PickFreePort();

// 给**当前线程**后续的 CDP 调用装一个打断事件（Win32 `HANDLE`；签名用
// `void*` 是不想让头文件替调用方决定 windows.h 的包含顺序）。
//
// 为什么需要它：browser 级 CDP 的每一步都要回 UI 线程应答。轮询线程在
// 工作线程上跑没问题，但 UI 线程一旦同步等它收尾（`Stop()`），请求就永远
// 没人应答，两边只能各自熬满超时——等待方看到的就是一次几秒的假死。
// 装上打断事件后，事件一置起，本线程所有 socket 等待 / 重试休眠都在
// 一个打断粒度（100ms）内返回，等待方因此只需要等几十毫秒。
//
// 线程局部：不设就是原来的行为，`ExtensionHost` / 角标轮询各自设自己的。
void SetCdpInterruptEvent(void* event_handle);

class BrowserCdp {
 public:
  BrowserCdp() = default;
  ~BrowserCdp();

  BrowserCdp(const BrowserCdp&) = delete;
  BrowserCdp& operator=(const BrowserCdp&) = delete;

  // 连到 `http://127.0.0.1:<port>` 暴露的 browser 端点。
  //
  // 端口由内核的 `--remote-debugging-port` 决定。连之前要确认内核已经
  // 起来了——太早会 ConnectionRefused，所以内部带重试。
  bool Connect(int port, std::string* error, int timeout_ms = 8000);

  // 连到指定的 page / worker 端点（`/devtools/page/<id>` 这种路径）。
  //
  // 扩展角标要用：内核把每个扩展的 service worker 也暴露成 target，
  // 只有 page 级 WS 能在它自己的上下文里执行 `chrome.action.getBadgeText`。
  bool ConnectPath(int port,
                   const std::string& path,
                   std::string* error,
                   int timeout_ms = 3000);

  void Close();
  bool connected() const { return socket_ != INVALID_SOCKET; }

  // 发一条命令并等结果（同步）。
  //
  // |session_id| 非空时，这条命令走那条 flattened session（`Target.setAutoAttach`
  // 之后给 service worker 下断点、注入代码都靠它）。
  //
  // 同步是刻意的：调用点都是启动期一次性动作（装扩展、列扩展），
  // 异步会把「装完了没有」变成状态机，收益为零。
  //
  // 在等响应的过程中读到的**事件**（没有 id 的那些）不会丢掉，全部攒进
  // 队列，等 `WaitForEvent` 来取。
  bool Call(const std::string& method,
            const std::string& params_json,
            std::string* result_json,
            std::string* error,
            int timeout_ms = 10000,
            const std::string* session_id = nullptr);

  // 等一条事件。|method| 传空串表示「任意事件」，非空时只等 method 相同的那条。
  // 返回的是整条事件的原始 JSON 文本（里面有 `method`、`params`，flattened
  // session 的事件还带顶层 `sessionId`），由调用方自己解析。
  //
  // 之前 Call 期间攒下来的事件先出队，所以「事件比响应先到」这种顺序不会丢消息。
  bool WaitForEvent(const std::string& method,
                    std::string* frame_json,
                    std::string* error,
                    int timeout_ms);

  // ---- 便捷封装 ----

  // 装一个解包扩展。成功时 |extension_id| 是内核分配的 32 位小写十六进制。
  bool LoadUnpacked(const std::string& directory,
                    std::string* extension_id,
                    std::string* error);

  // 卸载一个扩展。|extension_id| 是 loadUnpacked 返回的那个 id。
  bool Uninstall(const std::string& extension_id, std::string* error);

  // 列出已装扩展，返回原始 JSON（调用方自己解析）。
  bool GetExtensions(std::string* json, std::string* error);

  // 在 page / worker 端点上求值，返回字符串结果。
  //
  // 只做「表达式 → 字符串」这一种形状：角标查询返回的是
  // `JSON.stringify({t,c})`，外壳再解析。表达式内部自己 try/catch，
  // 这样扩展没有 action API 时也只是拿到空串，不是协议错误。
  bool EvaluateString(const std::string& expression,
                      std::string* value,
                      std::string* error,
                      int timeout_ms = 2000);

  // 用 HTTP 读 DevTools 的 JSON 端点（`/json/list`、`/json/version`）。
  //
  // 不复用 browser WS：每次轮询都要拿最新的 target 列表，HTTP 每次都
  // 是完整快照，省得处理 Target.targetCreated 事件流。
  static bool HttpGet(int port,
                      const std::string& path,
                      std::string* body,
                      std::string* error,
                      int timeout_ms = 1500);

 private:
  bool HttpGetBrowserPath(int port,
                          std::string* path,
                          std::string* error,
                          int timeout_ms);
  bool OpenSocket(int port, std::string* error, int timeout_ms);
  bool Handshake(const std::string& host,
                 const std::string& path,
                 std::string* error);
  bool SendText(const std::string& payload, std::string* error);
  // 读一条完整的文本消息。会自动回 pong。
  bool ReadText(std::string* payload, int timeout_ms, std::string* error);
  // 攒一条事件，超过上限丢最老的（见 events_）。
  void RememberEvent(const std::string& frame);

  SOCKET socket_ = INVALID_SOCKET;
  int next_id_ = 1;
  std::string inbox_;

  // Call() 期间读到、但没人认领的事件。上限只是防「挂着不断广播」把内存吃掉：
  // 丢的是最老的，而等事件的一方要的都是刚发生的那条（谁出生、谁停住）。
  // 真被丢了也只是等待超时，然后走调用方的兜底路径。
  std::deque<std::string> events_;
  static constexpr size_t kMaxBufferedEvents = 64;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_BROWSER_CDP_H_
