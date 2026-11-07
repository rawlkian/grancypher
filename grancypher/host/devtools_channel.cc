// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/devtools_channel.h"

#include <utility>

#include "grancypher/host/host_log.h"
#include "include/cef_task.h"

namespace grancypher {

std::string CopyDevToolsPayload(const void* data, size_t size) {
  if (data == nullptr || size == 0) {
    return std::string();
  }
  return std::string(static_cast<const char*>(data), size);
}

bool DevToolsChannel::Attach(CefRefPtr<CefBrowser> browser,
                             std::string* error) {
  if (attached_) {
    return true;
  }
  if (!browser || !browser->GetHost()) {
    *error = "browser 为空或已销毁";
    return false;
  }
  if (!CefCurrentlyOn(TID_UI)) {
    // 不加锁、不投递任务，直接失败。跨线程调用是调用方的 bug，
    // 悄悄投递到 UI 线程只会把「为什么顺序不对」变成更难查的问题。
    *error = "DevToolsChannel::Attach 必须在 UI 线程调用";
    return false;
  }

  browser_ = browser;
  registration_ = browser->GetHost()->AddDevToolsMessageObserver(this);
  if (!registration_) {
    browser_ = nullptr;
    *error = "AddDevToolsMessageObserver 失败";
    return false;
  }

  attached_ = true;
  LogCdp("通道已挂载 browser id=" + std::to_string(browser->GetIdentifier()));
  return true;
}

int DevToolsChannel::Send(const std::string& method,
                          CefRefPtr<CefDictionaryValue> params,
                          ResultCallback callback) {
  if (!attached_ || !browser_) {
    return 0;
  }
  if (!CefCurrentlyOn(TID_UI)) {
    return 0;
  }

  // 自己分配 message id，不用 CEF 的自动分配（传 0 那种）。
  //
  // 原因是实测出来的：当方法名不存在时，ExecuteDevToolsMethod 会**同步**
  // 派发结果回调——在我们把 callback 塞进 pending_ 之前就回来了，
  // 于是回调永远等不到。先分配 id、先登记回调、再发送，就没有这个窗口。
  //
  // 起始值取 1000000 是为了和 CEF 内部自动分配的小整数错开；我们是这条
  // 通道上唯一的发送方，不会撞号。
  const int message_id = next_message_id_++;

  if (callback) {
    pending_[message_id] = std::move(callback);
  }
  if (browser_->GetHost()->ExecuteDevToolsMethod(message_id, method, params) ==
      0) {
    pending_.erase(message_id);
    LogCef("CDP 发送失败 " + method);
    return 0;
  }
  return message_id;
}

void DevToolsChannel::AddEventListener(const std::string& method,
                                       EventHandler handler) {
  if (!handler) {
    return;
  }
  listeners_[method].push_back(std::move(handler));
}

void DevToolsChannel::Detach() {
  if (!attached_) {
    return;
  }
  // 析构 registration_ 就会摘掉 observer。必须先摘，再丢 browser_——
  // 顺序反了的话，browser 关闭过程中的最后几个回调会打到已失效的 this 上。
  registration_ = nullptr;
  browser_ = nullptr;
  pending_.clear();
  listeners_.clear();
  attached_ = false;
  LogCdp("通道已卸载");
}

bool DevToolsChannel::OnDevToolsMessage(CefRefPtr<CefBrowser> browser,
                                       const void* message,
                                       size_t message_size) {
  // 不消费消息，交给 CEF 继续派发到下面两个回调。
  // 这里保持默认行为（返回 false），override 只为了将来要抓原始流时改。
  return false;
}

void DevToolsChannel::OnDevToolsMethodResult(CefRefPtr<CefBrowser> browser,
                                            int message_id,
                                            bool success,
                                            const void* result,
                                            size_t result_size) {
  const std::string payload = CopyDevToolsPayload(result, result_size);

  auto it = pending_.find(message_id);
  if (it == pending_.end()) {
    return;
  }
  // 先取出再调，回调里可能再发命令（同一个 map 会被改动）。
  ResultCallback callback = std::move(it->second);
  pending_.erase(it);

  if (!success) {
    LogCef("CDP 命令失败 id=" + std::to_string(message_id) + " " + payload);
  }
  if (callback) {
    callback(success, payload);
  }
}

void DevToolsChannel::OnDevToolsEvent(CefRefPtr<CefBrowser> browser,
                                      const CefString& method,
                                      const void* params,
                                      size_t params_size) {
  const std::string name = method.ToString();
  auto it = listeners_.find(name);
  if (it == listeners_.end()) {
    return;
  }
  const std::string payload = CopyDevToolsPayload(params, params_size);
  // 拷一份再遍历：处理函数里可能增删监听。
  const std::vector<EventHandler> handlers = it->second;
  for (const EventHandler& handler : handlers) {
    if (handler) {
      handler(payload);
    }
  }
}

void DevToolsChannel::OnDevToolsAgentAttached(CefRefPtr<CefBrowser> browser) {
  LogCdp("agent 已附着");
}

void DevToolsChannel::OnDevToolsAgentDetached(CefRefPtr<CefBrowser> browser) {
  LogCdp("agent 已分离");
}

}  // namespace grancypher
