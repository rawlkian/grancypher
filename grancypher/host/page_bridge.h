// Copyright 2026 Grancypher. All rights reserved.
//
// 页面 → 宿主的消息通道。
//
// ===========================================================================
// 为什么是 CefMessageRouter
// ===========================================================================
//
// 旧版用 `chrome.webview.postMessage(string)` 单向发消息，宿主在
// `WebMessageReceived` 里按前缀分发。CEF 的等价物是 `CefMessageRouter`：
//
//   渲染进程：CefMessageRouterRendererSide 在每个 V8 上下文里注入
//             `window.cefQuery({request})` / `window.cefQueryCancel(id)`
//   浏览器进程：CefMessageRouterBrowserSide 收消息，交给 Handler::OnQuery
//
// 两侧的 `CefMessageRouterConfig` 必须完全一致（默认 js_query_function
// 就是 "cefQuery"），否则浏览器进程永远收不到。
//
// ===========================================================================
// 消息格式
// ===========================================================================
//
// 沿用旧版的前缀 + 冒号分隔格式，这样两边的行为能逐条对照：
//
//   grancypher:game-width:<内容宽>:<视口宽>    页面自己量的（自动裁切）
//   grancypher:game-refit:<内容宽>:<视口宽>    宿主要求重量，非强制
//   grancypher:game-fit-now:<内容宽>:<视口宽>  宿主要求重量，强制适配
//   grancypher:game-size-changed               用户点了 Size 档位
//   grancypher:game-layout-changed             页面自己觉得布局变了
//
// 尺寸单位都是 **CSS px**。宿主那边再按 DPI 换算成物理像素。
//
// 后面的模块（快捷键 D1、页面光标）会往这张表里加前缀，
// 分发结构已经按「前缀 → 处理器」写好了。

#ifndef GRANCYPHER_HOST_PAGE_BRIDGE_H_
#define GRANCYPHER_HOST_PAGE_BRIDGE_H_

#include <string>
#include <vector>

#include "include/cef_browser.h"
#include "include/wrapper/cef_message_router.h"

namespace grancypher {

// 页面消息的接收方。全部回调都在 **UI 线程**。
//
// 用纯虚接口而不是 std::function，是为了让宿主把状态放在自己身上，
// 不用为了接回调再造一个对象。
class PageMessageObserver {
 public:
  virtual ~PageMessageObserver() = default;

  // 页面量到了游戏内容宽度。
  //
  // |pane| 是窗格号：0 主窗格，1 副窗格（A12）。双视图下两栏各自回报，宿主
  // 必须按同一时刻的两份测量一起算，不能拿一个窗格的新值去配另一个的旧值。
  //
  // |content| 是游戏画布宽度，|viewport| 是 window.innerWidth，单位都是 CSS px。
  // |force_fit| = true 表示这次必须适配：忽略「页面加载自动裁切」开关，
  // 也忽略宿主侧防止抖动的死区。
  virtual void OnGameMeasured(int pane,
                              double content,
                              double viewport,
                              bool force_fit) {}

  // 页面布局变了，宿主应该重新量一次再决定要不要适配。
  //
  // |pane| 同 OnGameMeasured。|force_fit| = true 表示用户明确点了 Size 档位
  // ——这时候即使「自动裁切」是关的也要适配，因为点档位本身就是一次显式的
  // 适配请求。
  virtual void OnGameLayoutChanged(int pane, bool force_fit) {}
  virtual void OnPopupLayoutChanged(int pane) {
    OnGameLayoutChanged(pane, true);
  }

  virtual void OnPopupGameMeasured(int pane, double width, double viewport,
                                   double initial_height) {
    OnGameMeasured(pane, width, viewport, true);
  }
};

// 进程内消息通道。生命周期由 cef_host 管，调用方只借指针用，不要存。
//
// 注意继承顺序：CefMessageRouterBrowserSide::Handler 是**普通类**（不带
// 引用计数），所以这里显式再继承一个 CefBaseRefCounted 才能用
// IMPLEMENT_REFCOUNTING——路由器只持有 Handler 的裸指针，谁建谁负责活到
// 路由器销毁之后。
class PageBridge : public CefMessageRouterBrowserSide::Handler,
                   public CefBaseRefCounted {
 public:
  // |window|：这个桥属于哪个外壳窗口；|pane|：窗口里的哪个窗格，
  // 0 主窗格，1 副窗格（A12 分屏）。旧版单窗口时 window 为 0。
  //
  // 两个窗格都要把尺寸上报转给观察者：旧版双视图的窗口宽度是「两栏差值
  // 之和」，只测主窗格会让副窗格越来越偏。观察者靠这个窗格号区分测量值，
  // 保证同一轮里两栏量的是同一个宿主尺寸。多窗口时观察者还按窗口区分，
  // 否则后台窗口的测量会改到前台窗口的宽度。
  explicit PageBridge(uint64_t window = 0, int pane = 0);

  // 建路由器并挂到 browser 上。必须在 UI 线程、browser 建好之后调用。
  bool Attach(CefRefPtr<CefBrowser> browser, std::string* error);

  // 卸载。browser 关闭前必须调。
  void Detach();

  // 让页面重新量一次游戏内容宽度并回报。
  //
  // |force| = true 走 `game-fit-now`（强制适配），false 走 `game-refit`。
  // 页面没装脚本 / 不是游戏页时什么也不发生。
  void RequestFit(bool force, bool from_window_drag = false);

  CefRefPtr<CefMessageRouterBrowserSide> router() const { return router_; }

  uint64_t window() const { return window_; }
  int pane() const { return pane_; }

  // CefMessageRouterBrowserSide::Handler
  bool OnQuery(CefRefPtr<CefBrowser> browser,
               CefRefPtr<CefFrame> frame,
               int64_t query_id,
               const CefString& request,
               bool persistent,
               CefRefPtr<Callback> callback) override;

 private:
  void Dispatch(CefRefPtr<CefFrame> frame, const std::string& message);

  CefRefPtr<CefMessageRouterBrowserSide> router_;
  CefRefPtr<CefBrowser> browser_;
  bool attached_ = false;
  uint64_t window_ = 0;
  int pane_ = 0;

  IMPLEMENT_REFCOUNTING(PageBridge);
  DISALLOW_COPY_AND_ASSIGN(PageBridge);
};

// 设置/清除默认消息接收方。传 nullptr 清除。
//
// 默认观察者接收**没有单独注册**的窗口的消息。单窗口时代注册的回调走
// 这一条；多窗口时每个窗口有自己的控制器，用 SetShellWindowMessageObserver
// 单独注册。
void SetPageMessageObserver(PageMessageObserver* observer);

// 某个外壳窗口专用的观察者。传 nullptr 撤销，回落到默认观察者。
// |window| = 0 等价于 SetPageMessageObserver。
void SetShellWindowMessageObserver(uint64_t window, PageMessageObserver* observer);

// 当前注册的默认观察者。cef_host 内部用。
PageMessageObserver* CurrentPageMessageObserver();

// ---- 页面文本输入焦点 ----
//
// 页面注入脚本在焦点进出输入框时上报 `grancypher:page-editable:1/0`
// （见 page_script.cc 的第 0 节）。键盘快捷键处理读这个状态：光标在
// 输入框里时按键属于输入框，不能被单键绑定之类的快捷键拦走。
//
// 每个窗口的每个窗格一份。新文档开始时由 cef_host 调 SetPageTextInputFocus
// 清零，页面脚本随后会按实际焦点重新上报。
void SetPageTextInputFocus(uint64_t window, int pane, bool focused);
bool PageTextInputFocus(uint64_t window, int pane);

// 解析 "a:b" 里的两个 double。成功返回 true。
//
// 不用 std::stod：它会抛异常，而且受 locale 影响。这里用 strtod 并显式
// 检查「整段都吃掉了」，避免 "123abc" 这种半截数字被当成合法值。
bool ParsePair(const char* text, double* first, double* second);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_PAGE_BRIDGE_H_
