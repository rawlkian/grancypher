// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/page_bridge.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "include/cef_task.h"

#include "grancypher/host/host_log.h"
#include "grancypher/host/page_script.h"

namespace grancypher {
namespace {

// 消息前缀。顺序有讲究：`grancypher:game-fit-now:` 必须在
// `grancypher:game-` 之类的公共前缀之前判，否则会被先吃掉。
constexpr char kWidthPrefix[] = "grancypher:game-width:";
constexpr char kRefitPrefix[] = "grancypher:game-refit:";
constexpr char kFitNowPrefix[] = "grancypher:game-fit-now:";
constexpr char kSizeChanged[] = "grancypher:game-size-changed";
constexpr char kLayoutChanged[] = "grancypher:game-layout-changed";
// 焦点进出输入框（所有页面）。页面脚本只报变化，宿主按键处理据此让位。
constexpr char kEditableFocusPrefix[] = "grancypher:page-editable:";

// 游戏内容宽度的合法区间。旧版用的就是 160~1200：
//   * < 160 说明页面还没渲染出游戏画布（量到了广告位、加载条之类）；
//   * > 1200 说明量到的是整个视口而不是游戏画布，多半是 DOM 结构变了。
constexpr double kMinGameWidth = 160.0;
constexpr double kMaxGameWidth = 2000.0;

// 默认观察者：没有单独注册的窗口都发给它（单窗口时代注册的那一个）。
PageMessageObserver* g_observer = nullptr;

// 按外壳窗口注册的观察者。多窗口时每个窗口一个自适应控制器。
std::map<uint64_t, PageMessageObserver*> g_window_observers;

// 页面输入框焦点。每个窗口的每个窗格一份，由页面脚本上报
// （见 page_script.cc 第 0 节）。
std::map<std::pair<uint64_t, int>, bool> g_text_input_focus;

// 未知前缀只记前若干条，避免页面刷屏把日志写爆。
int g_unknown_message_logs = 0;

bool StartsWith(const std::string& text, const char* prefix) {
  const size_t length = std::strlen(prefix);
  return text.size() >= length && text.compare(0, length, prefix) == 0;
}

// 只接受游戏页发来的消息。
//
// 脚本本来就只注入游戏页主框架，这一层是冗余保险——万一哪天有别的注入点，
// 不能让任意页面通过 cefQuery 改窗口尺寸。
bool FromGamePage(CefRefPtr<CefFrame> frame) {
  if (!frame) {
    return false;
  }
  const std::string url = frame->GetURL().ToString();
  return url.find(kGameHost) != std::string::npos;
}

}  // namespace

bool ParsePair(const char* text, double* first, double* second) {
  if (text == nullptr || *text == '\0') {
    return false;
  }
  char* end = nullptr;
  const double a = std::strtod(text, &end);
  if (end == text || *end != ':') {
    return false;
  }
  const char* rest = end + 1;
  const double b = std::strtod(rest, &end);
  // 必须整段吃干净："123.4:567.8xyz" 不算合法。
  if (end == rest || *end != '\0') {
    return false;
  }
  if (!std::isfinite(a) || !std::isfinite(b)) {
    return false;
  }
  *first = a;
  *second = b;
  return true;
}

void SetPageMessageObserver(PageMessageObserver* observer) {
  g_observer = observer;
}

void SetShellWindowMessageObserver(uint64_t window,
                                   PageMessageObserver* observer) {
  if (window == 0) {
    g_observer = observer;
    return;
  }
  if (observer != nullptr) {
    g_window_observers[window] = observer;
  } else {
    g_window_observers.erase(window);
  }
}

PageMessageObserver* CurrentPageMessageObserver() {
  return g_observer;
}

void SetPageTextInputFocus(uint64_t window, int pane, bool focused) {
  if (pane < 0 || pane > 1) {
    return;
  }
  g_text_input_focus[{window, pane}] = focused;
}

bool PageTextInputFocus(uint64_t window, int pane) {
  if (pane < 0 || pane > 1) {
    return false;
  }
  const auto it = g_text_input_focus.find({window, pane});
  return it != g_text_input_focus.end() && it->second;
}

PageBridge::PageBridge(uint64_t window, int pane)
    : window_(window), pane_(pane) {}

bool PageBridge::Attach(CefRefPtr<CefBrowser> browser, std::string* error) {
  if (attached_) {
    return true;
  }
  if (!browser) {
    *error = "browser 为空";
    return false;
  }
  if (!CefCurrentlyOn(TID_UI)) {
    *error = "PageBridge::Attach 必须在 UI 线程调用";
    return false;
  }

  CefMessageRouterConfig config;
  // 默认值就是 "cefQuery" / "cefQueryCancel"，显式写出来是为了让渲染进程
  // 那一侧能一眼对上（见 cef_host.cc 的 RenderApp）。
  config.js_query_function = "cefQuery";
  config.js_cancel_function = "cefQueryCancel";

  router_ = CefMessageRouterBrowserSide::Create(config);
  if (!router_) {
    *error = "CefMessageRouterBrowserSide::Create 失败";
    return false;
  }
  if (!router_->AddHandler(this, /*first=*/false)) {
    *error = "AddHandler 失败";
    router_ = nullptr;
    return false;
  }

  browser_ = browser;
  attached_ = true;
  LogPage("消息通道已挂载（window.cefQuery → PageBridge::OnQuery）");
  return true;
}

void PageBridge::Detach() {
  if (!attached_) {
    return;
  }
  if (router_) {
    router_->RemoveHandler(this);
  }
  router_ = nullptr;
  browser_ = nullptr;
  attached_ = false;
  LogPage("消息通道已卸载");
}

void PageBridge::RequestFit(bool force, bool from_window_drag) {
  if (!attached_ || !browser_) {
    return;
  }
  if (!CefCurrentlyOn(TID_UI)) {
    return;
  }
  CefRefPtr<CefFrame> frame = browser_->GetMainFrame();
  if (!frame) {
    return;
  }
  frame->ExecuteJavaScript(BuildRefitScript(force, from_window_drag), frame->GetURL(), 0);
}

bool PageBridge::OnQuery(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         int64_t query_id,
                         const CefString& request,
                         bool persistent,
                         CefRefPtr<Callback> callback) {
  // 这里已经在 UI 线程（文档保证）。
  const std::string message = request.ToString();
  Dispatch(frame, message);

  // 不管认不认识这条消息都要回一句：非持久查询不回，JavaScript 侧的
  // 那个请求会一直挂着，直到导航把它取消。
  if (callback) {
    callback->Success(CefString());
  }
  return true;
}

void PageBridge::Dispatch(CefRefPtr<CefFrame> frame,
                          const std::string& message) {
  // 先按窗口找专用观察者，没有再回落到默认的那一个。
  PageMessageObserver* observer = g_observer;
  const auto window_observer = g_window_observers.find(window_);
  if (window_observer != g_window_observers.end() &&
      window_observer->second != nullptr) {
    observer = window_observer->second;
  }

  // 不校验来源页面：速达键会把浏览器带到任意站点，那些页面的
  // 输入框同样不能被快捷键抢键。消息只影响它自己所在窗格的按键拦截。
  if (StartsWith(message, kEditableFocusPrefix)) {
    const char* payload = message.c_str() + std::strlen(kEditableFocusPrefix);
    SetPageTextInputFocus(window_, pane_, payload[0] == '1');
    return;
  }

  if (StartsWith(message, kWidthPrefix) || StartsWith(message, kRefitPrefix) ||
      StartsWith(message, kFitNowPrefix)) {
    if (!FromGamePage(frame)) {
      return;
    }
    // 三个前缀里 game-fit-now 最长，必须最后判，否则会被 game-refit 之类
    // 的短前缀截错。这里逐条比长度更直观。
    const bool fit_now = StartsWith(message, kFitNowPrefix);
    const char* payload = nullptr;
    if (fit_now) {
      payload = message.c_str() + std::strlen(kFitNowPrefix);
    } else if (StartsWith(message, kRefitPrefix)) {
      payload = message.c_str() + std::strlen(kRefitPrefix);
    } else {
      payload = message.c_str() + std::strlen(kWidthPrefix);
    }

    double content = 0.0;
    double viewport = 0.0;
    if (!ParsePair(payload, &content, &viewport)) {
      LogPage("忽略格式错误的尺寸上报: " + message.substr(0, 120));
      return;
    }
    if (content < kMinGameWidth || content > kMaxGameWidth || viewport <= 0.0) {
      LogPage("忽略越界的尺寸上报: " + message.substr(0, 120));
      return;
    }
    if (observer != nullptr) {
      observer->OnGameMeasured(pane_, content, viewport, fit_now);
    }
    return;
  }

  constexpr char kPopupFit[] = "grancypher:popup-fit:";
  if (StartsWith(message, kPopupFit)) {
    if (!FromGamePage(frame) || !observer) return;
    const size_t split = message.rfind(':');
    if (split < sizeof(kPopupFit)) return;
    const std::string pair = message.substr(sizeof(kPopupFit) - 1,
                                            split - sizeof(kPopupFit) + 1);
    double width = 0, viewport = 0;
    if (!ParsePair(pair.c_str(), &width, &viewport) ||
        width < kMinGameWidth || width > kMaxGameWidth || viewport <= 0) return;
    const char* height_text = message.c_str() + split + 1;
    char* end = nullptr;
    const double height = std::strtod(height_text, &end);
    if (end == height_text || *end || !std::isfinite(height) ||
        height < 0 || height > 1500) return;
    observer->OnPopupGameMeasured(pane_, width, viewport, height);
    return;
  }

  if (message == "grancypher:popup-layout-changed") {
    if (FromGamePage(frame) && observer) observer->OnPopupLayoutChanged(pane_);
    return;
  }

  if (message == kSizeChanged) {
    if (!FromGamePage(frame)) {
      return;
    }
    LogPage("页面报告 Size 档位变化");
    if (observer != nullptr) {
      observer->OnGameLayoutChanged(pane_, /*force_fit=*/true);
    }
    return;
  }

  if (message == kLayoutChanged) {
    if (!FromGamePage(frame)) {
      return;
    }
    LogPage("页面报告布局变化");
    if (observer != nullptr) {
      observer->OnGameLayoutChanged(pane_, /*force_fit=*/false);
    }
    return;
  }

  if (g_unknown_message_logs < 20) {
    ++g_unknown_message_logs;
    LogPage("未处理的消息: " + message.substr(0, 160));
  }
}

}  // namespace grancypher
