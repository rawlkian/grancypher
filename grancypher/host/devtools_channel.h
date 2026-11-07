// Copyright 2026 Grancypher. All rights reserved.
//
// 进程内 CDP 通道。
//
// ===========================================================================
// 为什么需要它
// ===========================================================================
//
// CEF 156 已经把 CEF 层的扩展 API 整个删掉了（`CefRequestContext::LoadExtension`、
// `cef_extension.h`、`CefExtension` 全都不存在），Chromium 又移除了
// `--load-extension` 命令行开关（137 起失效，142+ 连 feature 绕过也没了）。
// 装解包扩展只剩 CDP 的 `Extensions.loadUnpacked` 一条路。
//
// 走外部 WebSocket 客户端能做（harness/tools/cdp.py 就是），但没必要：
// `CefBrowserHost` 自带一个进程内通道——
//
//   ExecuteDevToolsMethod()      发命令
//   AddDevToolsMessageObserver() 收结果与事件
//
// 官方文档明确说这条路**不需要**激活的 DevTools 前端或 remote-debugging 会话：
//
//   Usage of the SendDevToolsMessage, ExecuteDevToolsMethod and
//   AddDevToolsMessageObserver methods does not require an active DevTools
//   front-end or remote-debugging session.
//
// 于是省掉了：开调试端口（还占端口）、手写 RFC6455、序列化/反序列化信封、
// 以及「连不上就重试」那一坨。
//
// ===========================================================================
// 能做什么 / 不能做什么
// ===========================================================================
//
// 通道挂在**一个 browser** 上，等价于一条 page 级 session。所以：
//   ✅ Page.*（reload / navigate / captureScreenshot）
//   ✅ Emulation.setUserAgentOverride
//   ✅ Runtime.evaluate
//   ✅ DOM / Input / Network（Network.enable 之后的事件）
//   ⚠️ Extensions.* 属于 browser 域，page session 下可能被拒
//
// `Extensions.loadUnpacked` 能不能走这里**必须实测**，不能凭猜。实测结果记在
// docs/09-extension-loading.md。如果被拒，退路是开 `--remote-debugging-port`
// 走 harness/tools/cdp.py 那套 WebSocket，代价是多一个端口和 400 行代码。
//
// ===========================================================================
// 线程
// ===========================================================================
//
// 全部在 UI 线程。`ExecuteDevToolsMethod` 的文档写明「called on the UI thread
// 才返回 message id」，回调也都在 UI 线程。跨线程调用会直接失败，所以这里
// 不做加锁——加了反而掩盖调用错误。

#ifndef GRANCYPHER_HOST_DEVTOOLS_CHANNEL_H_
#define GRANCYPHER_HOST_DEVTOOLS_CHANNEL_H_

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "include/cef_base.h"
#include "include/cef_browser.h"
#include "include/cef_devtools_message_observer.h"
#include "include/cef_values.h"

namespace grancypher {

class DevToolsChannel : public CefDevToolsMessageObserver {
 public:
  // 命令结果。|json| 是 result 或 error 的 JSON 文本（可能为空）。
  using ResultCallback = std::function<void(bool ok, const std::string& json)>;
  // 事件处理。|json| 是 params 的 JSON 文本（可能为空）。
  using EventHandler = std::function<void(const std::string& json)>;

  DevToolsChannel() = default;

  // 挂到 browser 上。必须在 UI 线程、且 browser 还活着的时候调用。
  bool Attach(CefRefPtr<CefBrowser> browser, std::string* error);

  // 发一条命令。返回 message id，0 表示没发出去（不在 UI 线程 / 未挂载）。
  //
  // |callback| 可以为空（只发不关心结果）。|params| 可以为空（无参命令）。
  int Send(const std::string& method,
           CefRefPtr<CefDictionaryValue> params,
           ResultCallback callback);

  // 监听一条 CDP 事件。同一个方法可以挂多个处理函数。
  //
  // 注意：事件要先 enable 才会来。比如想收 Page.loadEventFired，
  // 得先发一次 Page.enable。
  void AddEventListener(const std::string& method, EventHandler handler);

  // 卸载。browser 关闭前必须调，否则回调会打到已经销毁的对象上。
  void Detach();

  bool attached() const { return attached_; }

 private:
  // CefDevToolsMessageObserver
  //
  // OnDevToolsMessage 返回 false 让消息继续走下面两个回调。
  // 返回 true 会「吃掉」消息，结果和事件就都收不到了。
  bool OnDevToolsMessage(CefRefPtr<CefBrowser> browser,
                         const void* message,
                         size_t message_size) override;
  void OnDevToolsMethodResult(CefRefPtr<CefBrowser> browser,
                              int message_id,
                              bool success,
                              const void* result,
                              size_t result_size) override;
  void OnDevToolsEvent(CefRefPtr<CefBrowser> browser,
                       const CefString& method,
                       const void* params,
                       size_t params_size) override;
  void OnDevToolsAgentAttached(CefRefPtr<CefBrowser> browser) override;
  void OnDevToolsAgentDetached(CefRefPtr<CefBrowser> browser) override;

  CefRefPtr<CefBrowser> browser_;
  CefRefPtr<CefRegistration> registration_;
  std::map<int, ResultCallback> pending_;
  std::map<std::string, std::vector<EventHandler>> listeners_;
  int next_message_id_ = 1000000;
  bool attached_ = false;

  IMPLEMENT_REFCOUNTING(DevToolsChannel);
  DISALLOW_COPY_AND_ASSIGN(DevToolsChannel);
};

// 把裸的 JSON 文本（const void* + size）转成 std::string。
// CEF 传进来的缓冲区只在回调作用域内有效，必须拷贝。
std::string CopyDevToolsPayload(const void* data, size_t size);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_DEVTOOLS_CHANNEL_H_
