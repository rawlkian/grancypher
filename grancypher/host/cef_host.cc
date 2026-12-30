// Copyright 2026 Grancypher. All rights reserved.

// browser_cdp.h 要用 winsock2，而 Windows 要求它先于 windows.h。
#include <winsock2.h>

#include "grancypher/host/cef_host.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "include/base/cef_callback.h"
#include "include/cef_app.h"
#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/cef_command_line.h"
#include "include/cef_display_handler.h"
#include "include/cef_focus_handler.h"
#include "include/cef_frame.h"
#include "include/cef_life_span_handler.h"
#include "include/cef_load_handler.h"
#include "include/cef_process_message.h"
#include "include/cef_render_process_handler.h"
#include "include/cef_request_handler.h"
#include "include/cef_resource_request_handler.h"
#include "include/cef_resource_handler.h"
#include "grancypher/core/url_check.h"
#include "include/cef_task.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/cef_v8.h"
#include "include/wrapper/cef_message_router.h"

#include "grancypher/host/browser_cdp.h"
#include "grancypher/host/devtools_channel.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/gpu_adapters.h"
#include "grancypher/host/managed_cache.h"
#include "grancypher/host/page_bridge.h"
#include "grancypher/host/page_script.h"
#include "include/cef_crash_util.h"

namespace grancypher {
namespace {

bool ChildBoundsMatch(HWND child, const RECT& bounds) {
  RECT current{};
  if (!::GetWindowRect(child, &current)) return false;
  ::MapWindowPoints(nullptr, ::GetParent(child), reinterpret_cast<POINT*>(&current), 2);
  return ::EqualRect(&current, &bounds) != FALSE;
}

// ===========================================================================
// 进程级状态（所有外壳窗口共用）
// ===========================================================================

// 内核的 remote-debugging 端口。browser 级 CDP 要用它。
int g_debug_port = 0;
// 滚动条可见性。宿主设置进来的，每次主框架加载完成重新应用。
bool g_hide_scrollbars = false;
bool g_dark_scrollbars = false;
// 元素拖动开关。宿主设置进来的，页面脚本按它决定是否拦掉浏览器原生拖动。
bool g_element_dragging = false;
// 右键菜单拦截。宿主设置进来的，页面脚本按它决定是否 preventDefault。
bool g_context_menus_disabled = true;
GameFitMode g_game_fit_mode = GameFitMode::kAutomatic;

void ApplyGameFitMode(const CefRefPtr<CefFrame>& frame);
bool IsShellPageFrame(CefRefPtr<CefFrame> frame);
void ApplyBrowserPageFlag(CefRefPtr<CefBrowser> browser,
                          const char* message_name, bool enabled,
                          const std::string& script);
void ApplyBrowserScrollbars(CefRefPtr<CefBrowser> browser,
                            CefRefPtr<DevToolsChannel> channel, bool hidden);

// 游戏窗口静音（A14）。browser 还没建时先记期望值，OnAfterCreated 里补。
bool g_audio_muted = false;
// 主框架加载完成回调。目前只有扩展加载在用。
std::function<void()> g_main_frame_loaded;
// 快捷键回调。参数是 "Ctrl+R" 这种手势字符串。落到哪个窗口由处理按键时的
// 活动窗口决定（cef_host 在按键回调里先把该窗口设为活动）。
std::function<bool(const std::string&)> g_keyboard_shortcut;

// ===========================================================================
// 按外壳窗口隔离的状态
// ===========================================================================
//
// 下面这一组 g_browser / g_secondary_* 是**当前装载进全局的那一个窗口**的
// 副本。cef_host 的绝大部分逻辑是单窗口时代写的，直接读这些变量；多窗口
// 靠按需换入换出来隔离：
//
//   * 每个窗口在 g_windows 里存一份同样的字段；
//   * 进入某个 browser 的回调前，WindowScope 把它那份换进全局；离开作用域
//     换回原来那一个（嵌套回调也安全）；
//   * 所有 CEF 回调都在 UI 线程，换入换出没有并发问题。
//
// 这样两千多行里的每处引用都不用改成 w.xxx，后台窗口的回调也不会动到前台
// 窗口的状态。
struct WindowState {
  ShellWindowId id = 0;
  // managed_cache 用的窗格槽位基数：slot * 2 + pane。
  int slot = 0;

  CefRefPtr<CefBrowser> browser;
  CefRefPtr<DevToolsChannel> channel;
  CefRefPtr<PageBridge> bridge;
  HWND window = nullptr;
  HWND parent = nullptr;
  RECT bounds = {0, 0, 0, 0};

  CefRefPtr<CefBrowser> secondary_browser;
  CefRefPtr<DevToolsChannel> secondary_channel;
  CefRefPtr<PageBridge> secondary_bridge;
  HWND secondary_window = nullptr;
  HWND secondary_parent = nullptr;
  RECT secondary_bounds = {0, 0, 0, 0};

  // 活动窗格：最后拿到焦点 / 最后收到键盘事件的窗格。
  int active_pane = 0;
  // 「关闭左窗口」时在旧主窗格的 OnBeforeClose 里把副窗格提升为主窗格。
  bool promote_secondary_on_primary_close = false;
  // FedCM 账户确认弹窗。每个窗格各记一份：分屏时两侧页面都可能各弹一个，
  // 只关掉一个不能收窗口。
  bool identity_dialog_visible[2] = {false, false};

  // 外壳要求关闭整个窗口。先关副窗格，等它的 OnBeforeClose 回来再关主窗格。
  bool close_requested = false;
  // primary_closed 只回调一次（主窗格可能比副窗格先销毁）。
  bool primary_notified = false;

  std::function<void(const BrowserState&)> browser_state;
  std::function<void(const BrowserState&)> secondary_browser_state;
  std::function<void()> secondary_closed;
  std::function<void()> primary_closed;
  std::function<void(int, bool)> identity_dialog_changed;
  std::function<void(int)> game_focus;
};

// 最多同时开多少个外壳窗口（每个窗口占 2 个缓存窗格槽位，见
// managed_cache 的 kPaneSlots）。
constexpr int kMaxShellWindows = 16;

std::map<ShellWindowId, WindowState> g_windows;
ShellWindowId g_next_window_id = 1;
// 活动窗口：外壳激活 / 用户输入落在这里。不带窗口参数的 API 指向它。
ShellWindowId g_active_window = 0;
// 已经换进全局变量的窗口；0 表示全局里没有窗口状态。
ShellWindowId g_installed_window = 0;

// ---- 当前装载进全局的窗口状态（说明见 WindowState）----
CefRefPtr<CefBrowser> g_browser;
CefRefPtr<DevToolsChannel> g_channel;
CefRefPtr<PageBridge> g_page_bridge;
// ---- 双视图（A12）----
CefRefPtr<CefBrowser> g_secondary_browser;
CefRefPtr<DevToolsChannel> g_secondary_channel;
CefRefPtr<PageBridge> g_secondary_bridge;
HWND g_secondary_window = nullptr;
HWND g_secondary_parent = nullptr;
RECT g_secondary_bounds = {0, 0, 0, 0};
int g_active_pane = 0;
bool g_promote_secondary_on_primary_close = false;
std::function<void()> g_secondary_closed;
std::function<void()> g_primary_closed;
bool g_identity_dialog_visible[2] = {false, false};
std::function<void(int, bool)> g_identity_dialog_changed;
std::function<void(int)> g_game_focus;

// 地址栏用的状态回调。cef_host 内部在几个 handler 里触发。
std::function<void(const BrowserState&)> g_browser_state;
std::function<void(const BrowserState&)> g_secondary_browser_state;

// 第一个窗口建出来之前注册的回调。qt_main 在 CreateCefBrowser 之前就已经
// 把地址栏 / 自适应接好了，那时还没有窗口可以挂，只能先记在这里，建窗口
// 时复制进新的 WindowState。窗口已经存在时，旧版 setter 只改活动窗口，
// 不去碰这里——否则新开的窗口会把事件发给第一个窗口的控件。
std::function<void(const BrowserState&)> g_default_browser_state;
std::function<void(const BrowserState&)> g_default_secondary_browser_state;
std::function<void()> g_default_secondary_closed;
std::function<void()> g_default_primary_closed;
std::function<void(int, bool)> g_default_identity_dialog_changed;
std::function<void(int)> g_default_game_focus;

// 主窗格的几何与内核状态。几何和窗口绑定，随 WindowScope 换入换出。
HWND g_browser_window = nullptr;
HWND g_parent = nullptr;
RECT g_browser_bounds = {0, 0, 0, 0};
bool g_initialized = false;
bool g_closing = false;

void ClearInstalledGlobals() {
  g_browser = nullptr;
  g_channel = nullptr;
  g_page_bridge = nullptr;
  g_browser_window = nullptr;
  g_parent = nullptr;
  g_browser_bounds = {0, 0, 0, 0};
  g_secondary_browser = nullptr;
  g_secondary_channel = nullptr;
  g_secondary_bridge = nullptr;
  g_secondary_window = nullptr;
  g_secondary_parent = nullptr;
  g_secondary_bounds = {0, 0, 0, 0};
  g_active_pane = 0;
  g_promote_secondary_on_primary_close = false;
  g_secondary_closed = nullptr;
  g_primary_closed = nullptr;
  g_browser_state = nullptr;
  g_secondary_browser_state = nullptr;
  g_identity_dialog_visible[0] = false;
  g_identity_dialog_visible[1] = false;
  g_identity_dialog_changed = nullptr;
  g_game_focus = nullptr;
}

void SaveInstalledWindow() {
  if (g_installed_window == 0) {
    return;
  }
  const auto it = g_windows.find(g_installed_window);
  if (it != g_windows.end()) {
    WindowState& state = it->second;
    state.browser = g_browser;
    state.channel = g_channel;
    state.bridge = g_page_bridge;
    state.window = g_browser_window;
    state.parent = g_parent;
    state.bounds = g_browser_bounds;
    state.secondary_browser = g_secondary_browser;
    state.secondary_channel = g_secondary_channel;
    state.secondary_bridge = g_secondary_bridge;
    state.secondary_window = g_secondary_window;
    state.secondary_parent = g_secondary_parent;
    state.secondary_bounds = g_secondary_bounds;
    state.active_pane = g_active_pane;
    state.promote_secondary_on_primary_close =
        g_promote_secondary_on_primary_close;
    state.identity_dialog_visible[0] = g_identity_dialog_visible[0];
    state.identity_dialog_visible[1] = g_identity_dialog_visible[1];
    state.browser_state = g_browser_state;
    state.secondary_browser_state = g_secondary_browser_state;
    state.secondary_closed = g_secondary_closed;
    state.primary_closed = g_primary_closed;
    state.identity_dialog_changed = g_identity_dialog_changed;
    state.game_focus = g_game_focus;
  }
  ClearInstalledGlobals();
  g_installed_window = 0;
}

void LoadWindow(const WindowState& state) {
  g_browser = state.browser;
  g_channel = state.channel;
  g_page_bridge = state.bridge;
  g_browser_window = state.window;
  g_parent = state.parent;
  g_browser_bounds = state.bounds;
  g_secondary_browser = state.secondary_browser;
  g_secondary_channel = state.secondary_channel;
  g_secondary_bridge = state.secondary_bridge;
  g_secondary_window = state.secondary_window;
  g_secondary_parent = state.secondary_parent;
  g_secondary_bounds = state.secondary_bounds;
  g_active_pane = state.active_pane;
  g_promote_secondary_on_primary_close = state.promote_secondary_on_primary_close;
  g_identity_dialog_visible[0] = state.identity_dialog_visible[0];
  g_identity_dialog_visible[1] = state.identity_dialog_visible[1];
  g_browser_state = state.browser_state;
  g_secondary_browser_state = state.secondary_browser_state;
  g_secondary_closed = state.secondary_closed;
  g_primary_closed = state.primary_closed;
  g_identity_dialog_changed = state.identity_dialog_changed;
  g_game_focus = state.game_focus;
}

// 换入一个窗口（0 = 活动窗口）。析构时把原来那个换回去，嵌套调用安全。
class WindowScope {
 public:
  explicit WindowScope(ShellWindowId window) {
    const ShellWindowId target = window != 0 ? window : g_active_window;
    if (target == 0 || target == g_installed_window) {
      return;
    }
    const auto it = g_windows.find(target);
    if (it == g_windows.end()) {
      return;
    }
    previous_ = g_installed_window;
    SaveInstalledWindow();
    g_installed_window = target;
    LoadWindow(it->second);
    switched_ = true;
  }

  ~WindowScope() {
    if (!switched_) {
      return;
    }
    SaveInstalledWindow();
    if (const auto it = g_windows.find(previous_); it != g_windows.end()) {
      g_installed_window = previous_;
      LoadWindow(it->second);
    }
  }

  WindowScope(const WindowScope&) = delete;
  WindowScope& operator=(const WindowScope&) = delete;

 private:
  ShellWindowId previous_ = 0;
  bool switched_ = false;
};

// 把「没给窗口 id」的调用落到活动窗口上。
ShellWindowId ResolveWindow(ShellWindowId window) {
  if (window != 0 && g_windows.find(window) != g_windows.end()) {
    return window;
  }
  if (g_active_window != 0 && g_windows.find(g_active_window) != g_windows.end()) {
    return g_active_window;
  }
  return g_windows.empty() ? 0 : g_windows.begin()->first;
}

// managed_cache 的窗格槽位：每个窗口占两格。
int ManagedPaneSlot(ShellWindowId window, int pane) {
  const auto it = g_windows.find(window);
  if (it == g_windows.end()) {
    return pane == 1 ? 1 : 0;
  }
  return it->second.slot * 2 + (pane == 1 ? 1 : 0);
}

bool WindowCloseRequested(ShellWindowId window) {
  const auto it = g_windows.find(window);
  return it != g_windows.end() && it->second.close_requested;
}

// 窗口的所有 browser 都已销毁：回调一次 primary_closed，然后把窗口从注册表
// 摘掉。先摘再回调——回调里外壳可能立刻开新窗口或查询窗口状态。
void FinishWindowRemoval(ShellWindowId window) {
  const auto it = g_windows.find(window);
  if (it == g_windows.end()) {
    return;
  }
  std::function<void()> notify;
  if (!it->second.primary_notified) {
    it->second.primary_notified = true;
    notify = it->second.primary_closed;
  }
  g_windows.erase(it);
  if (g_active_window == window) {
    g_active_window = g_windows.empty() ? 0 : g_windows.begin()->first;
  }
  if (g_installed_window == window) {
    ClearInstalledGlobals();
    g_installed_window = 0;
  }
  if (notify) {
    notify();
  }
  if (g_windows.empty()) {
    CefQuitMessageLoop();
  }
}

// 事件属于哪个窗格由通道指针现算，而不是在注册监听时写死：主窗格关闭后
// 副窗格的通道会被提升成 g_channel，写死 1 会让后续事件报错窗格，窗口
// 也就收不回去。必须在目标窗口已经换入全局时调用。
int IdentityPaneForChannel(const DevToolsChannel* channel) {
  return channel != nullptr && channel == g_secondary_channel.get() ? 1 : 0;
}

void ReportIdentityDialog(ShellWindowId window, DevToolsChannel* channel,
                          bool visible, const std::string& params);

// 在新挂上来的通道上订阅 FedCM 事件并启用域。通道销毁时监听随之清空，
// 所以只在这里挂一次即可。
void StartIdentityDialogTracking(ShellWindowId window, DevToolsChannel* channel) {
  if (channel == nullptr) {
    return;
  }
  {
    WindowScope scope(window);
    g_identity_dialog_visible[IdentityPaneForChannel(channel)] = false;
  }
  channel->AddEventListener("FedCm.dialogShown",
                            [window, channel](const std::string& json) {
                              ReportIdentityDialog(window, channel, true, json);
                            });
  channel->AddEventListener("FedCm.dialogClosed",
                            [window, channel](const std::string& json) {
                              ReportIdentityDialog(window, channel, false, json);
                            });
  channel->Send("FedCm.enable", CefDictionaryValue::Create(),
                [](bool ok, const std::string& json) {
                  if (!ok) {
                    // 不当作错误弹窗：这个域在部分内核构建里可能不可用，
                    // 记一条日志即可，不影响登录本身。
                    LogCef("FedCm.enable 失败: " + json);
                  } else {
                    LogCdp("FedCm 域已启用");
                  }
                });
}

void ReportIdentityDialog(ShellWindowId window, DevToolsChannel* channel,
                          bool visible, const std::string& params) {
  WindowScope scope(window);
  const int pane = IdentityPaneForChannel(channel);
  LogCdp(std::string("FedCm 事件 ") +
         (visible ? "dialogShown" : "dialogClosed") + " pane=" +
         std::to_string(pane) + " " + params);
  if (g_identity_dialog_visible[pane] == visible) {
    return;
  }
  g_identity_dialog_visible[pane] = visible;
  LogApp(std::string("账户确认弹窗") + (visible ? "出现" : "关闭") + "（窗格 " +
         std::to_string(pane) + "）");
  if (g_identity_dialog_changed) {
    g_identity_dialog_changed(pane, visible);
  }
}

// 页面重建（导航 / 刷新）后守卫对象是新装的，active 是 false。弹窗还开着
// 的话要重新压一次，否则这次撑宽会让页面重排。
void ReapplyIdentityDialogGuardIfVisible(ShellWindowId window) {
  WindowScope scope(window);
  if (!g_identity_dialog_visible[0] && !g_identity_dialog_visible[1]) {
    return;
  }
  ApplyShellWindowIdentityDialogGuard(window, true, nullptr);
}

// 把 browser 的状态摊成快照并通知宿主。|secondary| 决定走哪一路回调。
//
// 只在主/副游戏 browser 上触发：弹窗（CefBrowserHost::IsPopup）有自己的地址，
// 混进来会让地址栏在游戏页和弹窗之间来回跳。
void NotifyBrowserState(CefRefPtr<CefBrowser> browser, bool secondary) {
  std::function<void(const BrowserState&)>& callback =
      secondary ? g_secondary_browser_state : g_browser_state;
  if (!callback || !browser) {
    return;
  }
  BrowserState state;
  if (CefRefPtr<CefFrame> frame = browser->GetMainFrame()) {
    state.url = frame->GetURL().ToString();
  }
  if (browser->IsLoading()) {
    state.loading = true;
  }
  // CanGoBack / CanGoForward 在 CefBrowser 上，不在 CefBrowserHost 上
  // （host 那边只有 GoBack / GoForward）。
  state.can_go_back = browser->CanGoBack();
  state.can_go_forward = browser->CanGoForward();
  callback(state);
}

// 把 CEF 的按键事件转成手势字符串。
//
// 格式必须与 Qt 的 QKeySequence::toString() 完全一致——设置界面里存的就是
// ElaKeyBinder 给的字符串，两边对不上就永远匹配不到。
// 已知差异：Qt 用 "Esc" 而不是 "Escape"、"Del" 而不是 "Delete"。
std::string GestureFromKeyEvent(const CefKeyEvent& event) {
  std::string text;
  if (event.modifiers & EVENTFLAG_CONTROL_DOWN) {
    text += "Ctrl+";
  }
  if (event.modifiers & EVENTFLAG_ALT_DOWN) {
    text += "Alt+";
  }
  if (event.modifiers & EVENTFLAG_SHIFT_DOWN) {
    text += "Shift+";
  }
  const int code = event.windows_key_code;
  if (code >= 'A' && code <= 'Z') {
    text += static_cast<char>(code);
    return text;
  }
  if (code >= '0' && code <= '9') {
    text += static_cast<char>(code);
    return text;
  }
  if (code >= VK_F1 && code <= VK_F24) {
    return text + "F" + std::to_string(code - VK_F1 + 1);
  }
  switch (code) {
    case VK_OEM_3:
      return text + "`";
    case VK_SPACE:
      return text + "Space";
    case VK_ESCAPE:
      return text + "Esc";
    case VK_TAB:
      return text + "Tab";
    case VK_RETURN:
      return text + "Return";
    case VK_BACK:
      return text + "Backspace";
    case VK_DELETE:
      return text + "Del";
    case VK_INSERT:
      return text + "Ins";
    case VK_HOME:
      return text + "Home";
    case VK_END:
      return text + "End";
    case VK_PRIOR:
      return text + "PgUp";
    case VK_NEXT:
      return text + "PgDown";
    case VK_LEFT:
      return text + "Left";
    case VK_RIGHT:
      return text + "Right";
    case VK_UP:
      return text + "Up";
    case VK_DOWN:
      return text + "Down";
    case VK_SNAPSHOT:
      return text + "Print";
    case VK_PAUSE:
      return text + "Pause";
    case VK_CAPITAL:
      return text + "CapsLock";
    default:
      return std::string();
  }
}

// 外壳日志统一走 host_log.h，这里只做一层别名，避免每处都写 LogCef。

// 只保留最后 max_lines 行。text 是从文件尾部截出来的，第一行多半是半截，
// 正好在行数够的时候丢掉。
std::string TailLines(const std::string& text, size_t max_lines) {
  std::vector<size_t> starts;
  starts.push_back(0);
  for (size_t index = 0; index < text.size(); ++index) {
    if (text[index] == '\n' && index + 1 < text.size()) {
      starts.push_back(index + 1);
    }
  }
  const size_t first = starts.size() > max_lines ? starts.size() - max_lines : 0;
  return text.substr(starts[first]);
}

// CefInitialize 只返回 bool，真正原因在内核自己写的那份日志里。
// 尾部读几千字节就够：失败原因总是最后几行。
std::string ReadLogTail(const std::wstring& path, size_t max_bytes,
                        size_t max_lines) {
  HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return std::string();
  }
  LARGE_INTEGER size = {};
  std::string text;
  if (::GetFileSizeEx(file, &size) && size.QuadPart > 0) {
    LARGE_INTEGER start = {};
    start.QuadPart = size.QuadPart > static_cast<LONGLONG>(max_bytes)
                         ? size.QuadPart - static_cast<LONGLONG>(max_bytes)
                         : 0;
    if (::SetFilePointerEx(file, start, nullptr, FILE_BEGIN)) {
      std::vector<char> buffer(
          static_cast<size_t>(size.QuadPart - start.QuadPart));
      DWORD read = 0;
      if (::ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()),
                     &read, nullptr)) {
        text.assign(buffer.data(), read);
      }
    }
  }
  ::CloseHandle(file);
  return text.empty() ? text : TailLines(text, max_lines);
}

// 一次性探针：验证 `Extensions.*` 能不能走进程内 CDP 通道。
//
// 这个问题必须先答，因为它决定扩展加载的实现路径：
//   * 能走 → 400 行以内搞定，不开调试端口
//   * 不能 → 得开 --remote-debugging-port 并自己写 WebSocket 客户端
//
// 由 GRANCYPHER_PROBE_CDP=<扩展目录> 触发，正常启动不会走到。
void ProbeExtensionsIfRequested();

// 窗口 DPI 缩放（96 DPI = 1.0）。GetDpiForWindow 需要 Win10 1607+，
// 取不到按 96 处理——宁可小一点也不要算出负数。
float WindowScale(HWND window) {
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
  if (user32 != nullptr) {
    auto fn = reinterpret_cast<GetDpiForWindowFn>(
        reinterpret_cast<void*>(::GetProcAddress(user32, "GetDpiForWindow")));
    if (fn != nullptr) {
      const UINT dpi = fn(window);
      if (dpi != 0) {
        return static_cast<float>(dpi) / 96.0f;
      }
    }
  }
  return 1.0f;
}

// 嵌入模式。
//
// 实测结论（详见 docs/06-cef-runtime-choice.md）：
//
//   * CHROME + SetAsChild —— **当前默认**。内核窗口是真正的
//     Chrome_WidgetWin_1 子窗口，内容区 inset = 0，不需要「顶出去 +
//     容器裁剪」。一次 CreateBrowser 只出 1 个 page target、0 个多余
//     顶层窗口。
//
//     注意：早先观察到「CHROME 模式会多弹一个带标签栏的 Chromium
//     窗口」，一度被归因为「chrome runtime 必须有 Views 窗口」。**那个
//     归因是错的**。真正原因是 profile 里的会话恢复：进程被强杀后
//     Preferences.profile.exit_type 停在 "Crashed"，下次启动 Chromium
//     就把上次的标签当独立窗口恢复出来，而这些恢复出来的 browser 不走
//     我们的 CefClient，所以 OnAfterCreated 一次都不触发。清掉
//     Sessions/ 后同样的配置 0 个多余窗口。见 PurgeSessionRestoreState。
//
//   * CHROME + 外壳自己收养顶层窗口 —— 没必要。SetAsChild 已经能拿到
//     干净的子窗口，收养反而要处理隐藏/改样式/重算非客户区，多一堆坑。
//     保留这个分支只为诊断对比。
//
//   * ALLOY + SetAsChild —— 也干净，但 chrome.* 的覆盖面比 chrome
//     runtime 窄（旧版靠 monkey-patch 绕过的 chrome.debugger /
//     chrome.sidePanel 在这里还得继续绕）。既然 chrome 风格能嵌，就没
//     理由选它。保留这个分支只为诊断对比。
enum class EmbedMode {
  kChild,     // CHROME + SetAsChild（默认）
  kReparent,  // CHROME + 外壳收养顶层窗口（诊断用）
  kAlloy,     // ALLOY + SetAsChild（诊断用）
};

EmbedMode ReadEmbedMode() {
  wchar_t value[16] = {};
  const DWORD length =
      ::GetEnvironmentVariableW(L"GRANCYPHER_CEF_EMBED", value, 16);
  if (length == 0) {
    return EmbedMode::kChild;
  }
  if (::wcscmp(value, L"reparent") == 0) {
    return EmbedMode::kReparent;
  }
  if (::wcscmp(value, L"alloy") == 0) {
    return EmbedMode::kAlloy;
  }
  return EmbedMode::kChild;
}

EmbedMode g_embed_mode = EmbedMode::kChild;

// 清掉会话恢复状态。
//
// 为什么必须做：
//
//   Chromium 把「上次是怎么退出的」记在 Preferences.profile.exit_type。
//   只要不是正常退出（崩溃、任务管理器结束进程、断电——对我们来说还有
//   「开发时 taskkill」），下次启动 SessionService 就会把上次的标签
//   恢复出来。在 Chrome 里这是好事；在自绘外壳里是灾难：
//
//     * 恢复出来的 browser 是 CEF 内部创建的，**不带我们的 CefClient**，
//       OnAfterCreated / OnLoadEnd 都不触发，外壳完全不知道它存在；
//     * 每个恢复的标签都是一个独立的 chrome 风格顶层窗口，带标签栏，
//       标题「<页面标题> - Chromium」，直接盖在自绘外壳上面；
//     * 而且数量会累积——每次强杀多一个，越跑越多。
//
//   实测（2026-10-27）：同一个 profile、同样的 CHROME+SetAsChild 配置，
//   保留 Sessions/ 时 1 个多余窗口 / 2 个 page target；清掉之后
//   0 个多余窗口 / 1 个 page target。
//
// 所以：外壳不做标签恢复（它本来就是单页应用容器），启动前把会话文件
// 清干净。只删文件不删目录——目录留着，Chromium 自己会往里写。
void PurgeSessionRestoreState(const std::wstring& profile_directory) {
  // 防御：这条路径来自配置，一旦被误设成盘符根（"C:\" 只有 3 个字符）就会
  // 去删 C:\Sessions。正常路径是
  //   <LocalAppData>\Grancypher\Profiles\Default
  // 长度远超 16。宁可少删，不可错删。
  if (profile_directory.size() < 16) {
    LogCef("会话恢复清理已跳过：profile 路径过短，疑似配置错误");
    return;
  }

  // CEF 把用户数据放在 <root_cache_path>/<profile name>，profile name
  // 默认是 "Default"。我们又把 cache_path 指到了同一个目录，所以实际
  // 落点是 <cache>/Default。两个候选都扫一遍，避免布局调整后失效。
  const std::wstring candidates[] = {
      profile_directory + L"\\Default",
      profile_directory,
  };

  int removed = 0;
  for (const std::wstring& base : candidates) {
    for (const wchar_t* name : {L"\\Sessions", L"\\Sessions_Encrypted"}) {
      const std::wstring pattern = base + name + L"\\*";
      WIN32_FIND_DATAW data = {};
      HANDLE find = ::FindFirstFileW(pattern.c_str(), &data);
      if (find == INVALID_HANDLE_VALUE) {
        continue;
      }
      do {
        if ((data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
          continue;  // 会话目录里不会有子目录，跳过 . / ..
        }
        const std::wstring file = base + name + L"\\" + data.cFileName;
        if (::DeleteFileW(file.c_str()) != 0) {
          ++removed;
        }
      } while (::FindNextFileW(find, &data) != 0);
      ::FindClose(find);
    }
  }

  if (removed > 0) {
    char line[128] = {};
    ::snprintf(line, sizeof(line),
               "已清掉 %d 个会话恢复文件（防止上次强杀后被恢复成独立窗口）",
               removed);
    LogCef(line);
  }
}

// 弹窗策略。
//
// CEF 文档（CefLifeSpanHandler::OnBeforePopup）：
//   A default popup window is created if this method returns false without
//   setting a parent window handle via CefWindowInfo ...
//   - Native-hosted Chrome style parent: Creates a Chrome UI popup window
//     by default
//
// 注意别把「默认弹窗」和「会话恢复」搞混：启动时多出来的窗口来自
// SessionService（已在 CefInitialize 前清掉），不是这里。
//
// GBF 的 Mobage 登录确认用 window.open 开
//   https://connect.mobage.jp/connect/1.0/services/authorize?...，
//   窗口名 authorize_consent_window，请求 480x600。旧版（WebView2）把它交给
//   宿主的 BrowserPopupWindow——独立顶层窗口。新版默认同样由外壳建窗口
//   （kWindow），不再塞进游戏区。
enum class PopupMode {
  kWindow,   // 外壳自绘的独立顶层窗口（默认）
  kChild,    // 收成游戏区里的子窗口（旧默认，留作对照）
  kDefault,  // 交给 CEF 默认行为（chrome 风格下是独立 Chrome UI 窗口）
  kCancel,   // 直接拦掉
};

PopupMode g_popup_mode = PopupMode::kWindow;

PopupMode ReadPopupMode() {
  wchar_t value[16] = {};
  const DWORD length =
      ::GetEnvironmentVariableW(L"GRANCYPHER_CEF_POPUP", value, 16);
  if (length == 0) {
    return PopupMode::kWindow;
  }
  if (::wcscmp(value, L"cancel") == 0) {
    return PopupMode::kCancel;
  }
  if (::wcscmp(value, L"default") == 0) {
    return PopupMode::kDefault;
  }
  if (::wcscmp(value, L"child") == 0) {
    return PopupMode::kChild;
  }
  return PopupMode::kWindow;
}

// 宿主自绘弹窗的窗口回调，由 qt_main 装配（见 SetPopupWindowHost）。
PopupWindowHost g_popup_window_host;

// 宿主窗口句柄 → 已建好的弹窗 browser，给 ClosePopupBrowserWindow /
// ResizePopupBrowser 用。
std::map<HWND, CefRefPtr<CefBrowser>>& PopupBrowserWindows() {
  static std::map<HWND, CefRefPtr<CefBrowser>> browsers;
  return browsers;
}

// 所有存活弹窗 browser，包括没有宿主窗口的 kChild / kDefault 诊断模式。
// 退出时按这里逐个关闭——CefShutdown 要求一个 browser 都不剩。
std::vector<CefRefPtr<CefBrowser>>& PopupBrowsers() {
  static std::vector<CefRefPtr<CefBrowser>> browsers;
  return browsers;
}

// 弹窗 browser id → 发起它的外壳窗口。关掉某个外壳窗口时按这里连带关掉
// 它的登录弹窗（弹窗是独立 browser，不会跟着 opener 一起销毁）。
std::map<int, ShellWindowId>& PopupWindowOwners() {
  static std::map<int, ShellWindowId> owners;
  return owners;
}

// 关掉某个外壳窗口发起的网页弹窗。
void ClosePopupsForWindow(ShellWindowId window) {
  if (window == 0) {
    return;
  }
  std::vector<CefRefPtr<CefBrowser>> targets;
  for (const auto& entry : PopupWindowOwners()) {
    if (entry.second != window) {
      continue;
    }
    for (const auto& browser : PopupBrowsers()) {
      if (browser && browser->GetIdentifier() == entry.first) {
        targets.push_back(browser);
        break;
      }
    }
  }
  for (const auto& browser : targets) {
    LogCef("关闭外壳窗口的网页弹窗 id=" +
            std::to_string(browser->GetIdentifier()));
    browser->GetHost()->CloseBrowser(true);
  }
}

// OnBeforePopup 已经建好宿主窗口、但弹窗 browser 还没创建。
// key = {opener browser id, popup_id}：popup_id 只在单个 opener 内唯一。
using PendingPopupKey = std::pair<int, int>;
std::map<PendingPopupKey, HWND> g_pending_popup_windows;

void CloseRemainingBrowsers();

void DestroyPopupHostWindow(HWND host_window) {
  if (host_window != nullptr && g_popup_window_host.destroy) {
    g_popup_window_host.destroy(host_window);
  }
}

void AbortPendingPopup(int opener_id, int popup_id) {
  const auto it = g_pending_popup_windows.find({opener_id, popup_id});
  if (it == g_pending_popup_windows.end()) {
    return;
  }
  const HWND host_window = it->second;
  g_pending_popup_windows.erase(it);
  LogCef("弹窗创建被中止，销毁宿主窗口");
  DestroyPopupHostWindow(host_window);
}

void AbortPendingPopupsForOpener(int opener_id) {
  for (auto it = g_pending_popup_windows.begin();
       it != g_pending_popup_windows.end();) {
    if (it->first.first != opener_id) {
      ++it;
      continue;
    }
    const HWND host_window = it->second;
    it = g_pending_popup_windows.erase(it);
    DestroyPopupHostWindow(host_window);
  }
}

// 按 window.open 的 features 建宿主窗口。没有装配宿主回调时返回 nullptr。
HWND CreateHostPopupWindow(ShellWindowId window, int pane,
                           const CefString& target_url,
                           const CefString& target_frame_name,
                           const CefPopupFeatures& popup_features) {
  if (!g_popup_window_host.create) {
    return nullptr;
  }
  PopupWindowRequest request;
  request.window = window;
  request.pane = pane;
  request.width = popup_features.width > 0 ? popup_features.width : 800;
  request.height = popup_features.height > 0 ? popup_features.height : 600;
  request.name = target_frame_name.ToString();
  request.url = target_url.ToString();
  return g_popup_window_host.create(request);
}

// 网页弹窗自己的 CefClient。
//
// 不复用 HostClient：它的 OnAfterCreated 会接管 g_browser / CDP / 页面桥，
// 这些都属于游戏窗格；弹窗接进去会把主 browser 的全局状态盖掉（Mobage
// 登录窗口关闭后主窗格失联，就是这条路径）。这里只做四件事：登记弹窗、
// 转发标题、销毁时通知宿主、把登录页再开的窗口继续交给宿主。
// Synthetic 307 keeps POST bodies, cookies and the original popup/opener.
class MobageRedirectResource : public CefResourceHandler {
 public:
  explicit MobageRedirectResource(std::string url) : url_(std::move(url)) {}
  bool Open(CefRefPtr<CefRequest>, bool& handle,
            CefRefPtr<CefCallback>) override { handle = true; return true; }
  void GetResponseHeaders(CefRefPtr<CefResponse> response, int64_t& length,
                          CefString&) override {
    response->SetStatus(307);
    response->SetStatusText("Temporary Redirect");
    response->SetHeaderByName("Location", url_, true);
    response->SetHeaderByName("Cache-Control", "no-store", true);
    length = 0;
  }
  bool Read(void*, int, int& read, CefRefPtr<CefResourceReadCallback>) override {
    read = 0; return false;
  }
  void Cancel() override {}
 private:
  std::string url_;
  IMPLEMENT_REFCOUNTING(MobageRedirectResource);
};

class MobageNavigationHandler : public CefResourceRequestHandler {
 public:
  CefRefPtr<CefResourceHandler> GetResourceHandler(
      CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
      CefRefPtr<CefRequest> request) override {
    const auto secure = SecureMobageNavigationUrl(request->GetURL().ToString());
    if (secure.empty()) return nullptr;
    return new MobageRedirectResource(secure);
  }
  void OnResourceRedirect(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>,
                          CefRefPtr<CefRequest>, CefRefPtr<CefResponse>,
                          CefString& new_url) override {
    const auto secure = SecureMobageNavigationUrl(new_url.ToString());
    if (!secure.empty()) new_url = secure;
  }
 private:
  IMPLEMENT_REFCOUNTING(MobageNavigationHandler);
};

class PopupClient : public CefClient,
                    public CefLifeSpanHandler,
                    public CefDisplayHandler,
                    public CefLoadHandler,
                    public CefRequestHandler {
 public:
  PopupClient(int opener_id, int popup_id, HWND host_window,
              ShellWindowId window = 0)
      : opener_id_(opener_id), popup_id_(popup_id), host_window_(host_window),
        window_(window) {}

  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      CefRefPtr<CefBrowser>, CefRefPtr<CefFrame>, CefRefPtr<CefRequest>,
      bool is_navigation, bool is_download, const CefString&, bool&) override {
    if (is_navigation && !is_download) return new MobageNavigationHandler();
    return nullptr;
  }

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }

  void OnLoadEnd(CefRefPtr<CefBrowser>, CefRefPtr<CefFrame> frame,
                 int) override {
    if (frame && frame->IsMain() && host_window_ && g_popup_window_host.loaded)
      g_popup_window_host.loaded(host_window_);
    if (!frame || !frame->IsMain() ||
        frame->GetURL().ToString().rfind("chrome-extension://", 0) != 0) return;
    if (host_window_ && g_popup_window_host.extension_style_script) {
      const std::string script =
          g_popup_window_host.extension_style_script(frame->GetURL().ToString());
      if (!script.empty()) frame->ExecuteJavaScript(script, frame->GetURL(), 0);
    }
    // Match the extension's declared color scheme when its canvas is transparent.
    // Low specificity lets authored root/body backgrounds take precedence.
    frame->ExecuteJavaScript(R"js((() => {
      if (document.getElementById('grancypher-extension-canvas')) return;
      const style = document.createElement('style');
      style.id = 'grancypher-extension-canvas';
      style.textContent = ':where(html){background-color:light-dark(#fff,#121212)}';
      document.head.appendChild(style);
    })();)js", frame->GetURL(), 0);
  }

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    g_pending_popup_windows.erase({opener_id_, popup_id_});
    PopupBrowsers().push_back(browser);
    if (window_ != 0) {
      PopupWindowOwners()[browser->GetIdentifier()] = window_;
    }
    if (host_window_ != nullptr) {
      PopupBrowserWindows()[host_window_] = browser;
      if (show_on_create_) {
        RevealHost(browser->GetIdentifier());
      }
      // 宿主窗口显示后把键盘焦点直接交给页面：登录表单要能直接输入。
      browser->GetHost()->SetFocus(true);
    }
    LogCef("网页弹窗已创建 id=" + std::to_string(browser->GetIdentifier()) +
            (host_window_ != nullptr ? "（宿主窗口）" : ""));
  }

  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
    // 不能按 CefRefPtr 相等去 remove：CEF 在 OnAfterCreated / OnBeforeClose
    // 里给的 wrapper 指针可能不是同一个（实测同一个 id 的两个 wrapper
    // 比较为不等），只能按 browser id 认。
    std::vector<CefRefPtr<CefBrowser>>& popups = PopupBrowsers();
    const int popup_browser_id = browser->GetIdentifier();
    for (auto it = popups.begin(); it != popups.end(); ++it) {
      if (*it && (*it)->GetIdentifier() == popup_browser_id) {
        popups.erase(it);
        break;
      }
    }
    PopupWindowOwners().erase(popup_browser_id);
    if (host_window_ != nullptr) {
      PopupBrowserWindows().erase(host_window_);
      const HWND host_window = host_window_;
      host_window_ = nullptr;
      LogCef("网页弹窗已关闭，销毁宿主窗口");
      DestroyPopupHostWindow(host_window);
    } else {
      LogCef("网页弹窗已关闭");
    }
    // 退出流程里弹窗先关；关完继续关副窗格 / 主窗格。
    if (g_closing) {
      CloseRemainingBrowsers();
    }
  }

  void OnTitleChange(CefRefPtr<CefBrowser> browser,
                     const CefString& title) override {
    if (host_window_ != nullptr && g_popup_window_host.set_title) {
      g_popup_window_host.set_title(host_window_, title.ToString());
    }
  }

  // 登录页自己再开窗口（外链之类）：继续交给宿主窗口。拿不到宿主窗口时
  // 退回 CEF 默认弹窗，不拦。
  bool OnBeforePopup(CefRefPtr<CefBrowser> browser,
                     CefRefPtr<CefFrame> frame,
                     int popup_id,
                     const CefString& target_url,
                     const CefString& target_frame_name,
                     CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                     bool user_gesture,
                     const CefPopupFeatures& popup_features,
                     CefWindowInfo& window_info,
                     CefRefPtr<CefClient>& client,
                     CefBrowserSettings& settings,
                     CefRefPtr<CefDictionaryValue>& extra_info,
                     bool* no_javascript_access) override {
    (void)frame;
    (void)target_disposition;
    (void)user_gesture;
    (void)settings;
    (void)extra_info;
    (void)no_javascript_access;
    const int width = popup_features.width > 0 ? popup_features.width : 800;
    const int height = popup_features.height > 0 ? popup_features.height : 600;
    HWND host_window = nullptr;
    if (g_popup_mode == PopupMode::kWindow) {
      host_window = CreateHostPopupWindow(window_, 0, target_url,
                                          target_frame_name, popup_features);
    }
    if (host_window != nullptr) {
      g_pending_popup_windows[{browser->GetIdentifier(), popup_id}] = host_window;
      window_info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
      window_info.SetAsChild(host_window, CefRect(0, 0, width, height));
      LogCef("嵌套弹窗已交给宿主窗口 " + std::to_string(width) + "x" +
              std::to_string(height));
    }
    client = new PopupClient(browser->GetIdentifier(), popup_id, host_window,
                             window_);
    return false;
  }

  void OnBeforePopupAborted(CefRefPtr<CefBrowser> browser,
                            int popup_id) override {
    AbortPendingPopup(browser->GetIdentifier(), popup_id);
  }

 protected:
  // 宿主窗口的显示时机。普通弹窗建好就显示；收养来的页面先挂 about:blank
  // 占位，等真正要导航时再显示（见 AdoptedPageClient）。
  bool show_on_create_ = true;

  bool RevealHost(int browser_id) {
    if (host_window_ == nullptr || !g_popup_window_host.show) {
      return false;
    }
    g_popup_window_host.show(host_window_, browser_id);
    return true;
  }

 private:
  int opener_id_ = 0;
  int popup_id_ = 0;
  HWND host_window_ = nullptr;
  ShellWindowId window_ = 0;
  IMPLEMENT_REFCOUNTING(PopupClient);
};

// 把一个顶层窗口变成 parent 的子窗口，并摆到 bounds（物理像素）。
//
// 顺序有讲究：先隐藏（否则会闪一下独立窗口），再改父，再改样式，
// 最后带 SWP_FRAMECHANGED 定位一次——改了 GWL_STYLE 必须重算非客户区，
// 不然窗口还按旧的标题栏/边框算客户区，画面会错位。
void ReparentIntoShell(HWND child, HWND parent, const RECT& bounds) {
  if (child == nullptr || parent == nullptr) {
    return;
  }
  ::ShowWindow(child, SW_HIDE);

  LONG_PTR style = ::GetWindowLongPtrW(child, GWL_STYLE);
  style &= ~(WS_POPUP | WS_CAPTION | WS_THICKFRAME | WS_SYSMENU |
             WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_MAXIMIZE);
  style |= WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS | WS_VISIBLE;
  ::SetWindowLongPtrW(child, GWL_STYLE, style);

  ::SetParent(child, parent);
  ::SetWindowPos(child, nullptr, bounds.left, bounds.top,
                 bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED |
                     SWP_SHOWWINDOW);
}

// 托管静态资源缓存（I1-I8）的 CEF 桥。
//
// 命中走 GetResourceHandler 直接回本地文件，未命中走 GetResourceResponseFilter
// 在网络响应流经时顺手落盘。两个工厂自己会再校验启用状态与 URL 准入，
// 所以这里不预先筛，避免维护两份规则。
class ManagedCacheRequestHandler : public CefResourceRequestHandler {
 public:
  CefRefPtr<CefResourceHandler> GetResourceHandler(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefFrame> frame,
      CefRefPtr<CefRequest> request) override {
    (void)browser;
    (void)frame;
    return CreateManagedCacheResourceHandler(request);
  }

  CefRefPtr<CefResponseFilter> GetResourceResponseFilter(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefFrame> frame,
      CefRefPtr<CefRequest> request,
      CefRefPtr<CefResponse> response) override {
    (void)browser;
    (void)frame;
    return CreateManagedCacheResponseFilter(request, response);
  }

  void OnResourceLoadComplete(CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefFrame> frame,
                              CefRefPtr<CefRequest> request,
                              CefRefPtr<CefResponse> response,
                              URLRequestStatus status,
                              int64_t received_content_length) override {
    (void)browser;
    (void)frame;
    (void)response;
    // 采集的第二个定稿信号：过滤器只看得见正文，跑没跑完只有这里知道。
    NoteManagedCacheLoadComplete(request, status, received_content_length);
  }

  IMPLEMENT_REFCOUNTING(ManagedCacheRequestHandler);
};

class HostClient : public CefClient,
                   public CefLifeSpanHandler,
                   public CefLoadHandler,
                   public CefKeyboardHandler,
                   public CefDisplayHandler,
                   public CefFocusHandler,
                   public CefRequestHandler {
 public:
  // |window| 是所属外壳窗口；|secondary| = true 表示这是 A12 的副窗格。
  // 两者共用同一套 handler，靠窗口标记和 secondary 把「全局只属于主窗格」
  // 的行为（CDP、页面桥的尺寸上报、关闭即退出消息循环）分出去。
  //
  // 每个回调入口都用 WindowScope 把本窗口的状态换进全局：同一个进程里的
  // 多个窗口各有一套 g_browser / g_secondary_*，换入换出保证后台窗口的
  // 回调不会动到前台窗口。
  HostClient(ShellWindowId window, bool secondary = false, const std::string& initial_url = {})
      : window_(window), secondary_(secondary) {
    std::string scheme, host;
    dark_startup_ = ParseSchemeAndHost(initial_url, &scheme, &host) &&
        (host == "game.granbluefantasy.jp" || host == "gbf.game.mbga.jp");
  }

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefKeyboardHandler> GetKeyboardHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }
  CefRefPtr<CefFocusHandler> GetFocusHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }

  CefRefPtr<CefResourceRequestHandler> GetResourceRequestHandler(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefFrame> frame,
      CefRefPtr<CefRequest> request,
      bool is_navigation,
      bool is_download,
      const CefString& request_initiator,
      bool& disable_default_handling) override {
    (void)frame;
    if (is_navigation && !is_download) return new MobageNavigationHandler();
    (void)request_initiator;
    (void)disable_default_handling;
    // 用户主动下载的文件不缓存也不从中命中：它们不是页面引用的静态资源。
    if (is_download) {
      return nullptr;
    }
    // 扩展 popup / 内部页面不参与缓存：它们不是游戏静态资源，缓存下来只会
    // 白白占用 profile，而且登录窗口的响应本来就不该落盘。
    if (browser == nullptr || browser->IsPopup()) {
      return nullptr;
    }
    if (!managed_cache_handler_) {
      managed_cache_handler_ = new ManagedCacheRequestHandler();
    }
    return managed_cache_handler_;
  }

  // 游戏浏览器拿到焦点 = 用户点进了这个窗格（Qt 看不到那里的事件）。
  //
  // 子浏览器（扩展 popup / 侧栏）走的是 AuxClient，不会到这里；
  // IsPopup 只是防将来游戏 browser 被当成 window.open 的宿主。
  void OnGotFocus(CefRefPtr<CefBrowser> browser) override {
    if (browser->IsPopup()) {
      return;
    }
    WindowScope scope(window_);
    // 焦点落在哪个窗口，哪个窗口就是活动窗口：地址栏、快捷键、竖栏导航
    // 都跟着它走。
    g_active_window = window_;
    const int pane = secondary_ ? 1 : 0;
    g_active_pane = pane;
    // 排查用：GRANCYPHER_LOG_FOCUS=1 时记录每次游戏浏览器拿到焦点。
    static const bool log_focus = [] {
      wchar_t flag[4] = {};
      return ::GetEnvironmentVariableW(L"GRANCYPHER_LOG_FOCUS", flag, 4) > 0;
    }();
    if (log_focus) {
      LogCef(pane == 0 ? "主窗格获得焦点" : "副窗格获得焦点");
    }
    if (g_game_focus) {
      g_game_focus(pane);
    }
    // 页面感知跟着活动窗格走：预取只统计用户真正在看的那一侧。
    SetManagedCachePaneActive(ManagedPaneSlot(window_, pane), true);
    SetManagedCachePaneActive(ManagedPaneSlot(window_, 1 - pane), false);
  }

  // ---- 地址栏 ----
  //
  // OnAddressChange 是**每个 frame** 都会调（包括 iframe）。只认主框架，
  // 否则地址栏会被广告 iframe 的 URL 抢走。
  void OnAddressChange(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame,
                       const CefString& url) override {
    if (!frame || !frame->IsMain() || browser->IsPopup()) {
      return;
    }
    WindowScope scope(window_);
    ObserveManagedCacheAddress(ManagedPaneSlot(window_, secondary_ ? 1 : 0),
                               url.ToString());
    NotifyBrowserState(browser, secondary_);
  }

  void OnTitleChange(CefRefPtr<CefBrowser> browser,
                     const CefString& title) override {
    if (browser->IsPopup()) {
      return;
    }
    WindowScope scope(window_);
    NotifyBrowserState(browser, secondary_);
  }

  void OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                            bool isLoading,
                            bool canGoBack,
                            bool canGoForward) override {
    if (browser->IsPopup()) {
      return;
    }
    WindowScope scope(window_);
    NotifyBrowserState(browser, secondary_);
  }

  // 页面内的快捷键。
  //
  // 游戏区是 CEF 的原生子窗口，键盘事件直接进渲染进程，Qt 的 QShortcut
  // 完全收不到。所以快捷键必须在这里拦：OnPreKeyEvent 在事件送进页面之前
  // 触发，返回 true 就把它吃掉。
  //
  // 只处理 KEYEVENT_RAWKEYDOWN：Windows 上 CEF 会先发 RAWKEYDOWN 再发
  // KEYDOWN（有字符时），两个都处理会让一次按键触发两遍。
  bool OnPreKeyEvent(CefRefPtr<CefBrowser> browser,
                     const CefKeyEvent& event,
                     CefEventHandle os_event,
                     bool* is_keyboard_shortcut) override {
    (void)browser;
    (void)os_event;
    WindowScope scope(window_);
    // 键盘事件落在哪个窗口 / 窗格，哪个就是活动目标——地址栏和快捷键
    // 动作都跟着它走（旧版 ActiveBrowser 也是这样更新的）。
    g_active_window = window_;
    if (!secondary_) {
      g_active_pane = 0;
    } else if (g_secondary_browser) {
      g_active_pane = 1;
    }
    if (!g_keyboard_shortcut || event.type != KEYEVENT_RAWKEYDOWN) {
      return false;
    }
    const std::string gesture = GestureFromKeyEvent(event);
    if (gesture.empty()) {
      return false;
    }
    // 排查用：GRANCYPHER_LOG_KEYS=1 时把每次按键的手势打进日志。
    static const bool log_keys = [] {
      wchar_t flag[4] = {};
      return ::GetEnvironmentVariableW(L"GRANCYPHER_LOG_KEYS", flag, 4) > 0;
    }();
    // 光标在页面输入框里时，按键属于输入框（打字、退格、组合键），不能
    // 被快捷键拦走。状态由注入脚本上报，见 page_bridge.cc。
    //
    // F12 是唯一例外：Chrome 里 F12 在输入框聚焦时照样开 DevTools，旧版
    // （WebView2，AreDevToolsEnabled=true）也是这个行为。这个键在文本框里
    // 打不出任何字符，拦下来不会吃掉用户的输入。
    if (PageTextInputFocus(window_, secondary_ ? 1 : 0) && gesture != "F12") {
      if (log_keys) {
        LogCef("按键 " + gesture + " → 输入框内，交给页面");
      }
      return false;
    }
    const bool handled = g_keyboard_shortcut(gesture);
    if (log_keys || handled) {
      LogCef("按键 " + gesture + (handled ? " → 已处理" : " → 未绑定"));
    }
    if (!handled) {
      return false;
    }
    if (is_keyboard_shortcut != nullptr) {
      *is_keyboard_shortcut = true;
    }
    return true;
  }

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    // 网页弹窗走 PopupClient；真走到这里说明 client 没换上，绝不能让它
    // 覆盖游戏窗格的全局状态（g_browser / CDP / 页面桥）。
    if (browser->IsPopup()) {
      LogCef("忽略误入 HostClient 的弹窗 browser");
      return;
    }
    WindowScope scope(window_);
    BeginStartupBackground(browser);
    if (secondary_) {
      g_secondary_browser = browser;
      g_secondary_channel = new DevToolsChannel();
      std::string channel_error;
      if (!g_secondary_channel->Attach(browser, &channel_error)) {
        LogCef("副窗格 CDP 通道挂载失败: " + channel_error);
        g_secondary_channel = nullptr;
      } else {
        StartIdentityDialogTracking(window_, g_secondary_channel.get());
      }
      const CefWindowHandle handle = browser->GetHost()->GetWindowHandle();
      g_secondary_window = handle;
      // 新建的副窗格继承游戏窗口的静音设置。
      browser->GetHost()->SetAudioMuted(g_audio_muted);
      // 副窗格也要 window.cefQuery，页面输入框焦点等消息靠它传递；尺寸
      // 上报同样转给观察者，由观察者按窗格号配对（A12）。
      if (!g_secondary_bridge) {
        g_secondary_bridge = new PageBridge(window_, /*pane=*/1);
        std::string bridge_error;
        if (!g_secondary_bridge->Attach(browser, &bridge_error)) {
          LogCef("副窗格消息通道挂载失败: " + bridge_error);
          g_secondary_bridge = nullptr;
        }
      }
      if (handle != nullptr) {
        ::SetWindowPos(handle, nullptr, g_secondary_bounds.left,
                       g_secondary_bounds.top,
                       g_secondary_bounds.right - g_secondary_bounds.left,
                       g_secondary_bounds.bottom - g_secondary_bounds.top,
                       SWP_NOZORDER | SWP_NOACTIVATE);
      }
      LogCef("副游戏浏览器已创建 id=" +
              std::to_string(browser->GetIdentifier()));
      ApplyBrowserScrollbars(browser, g_secondary_channel, g_hide_scrollbars);
      return;
    }

    g_browser = browser;

    // 新建的游戏窗格继承静音设置，扩展弹窗保留自己的音频。
    if (!browser->IsPopup()) {
      browser->GetHost()->SetAudioMuted(g_audio_muted);
      LogCef(std::string("游戏窗口静音已应用：") +
              (g_audio_muted ? "开" : "关") + "（IsAudioMuted=" +
              (browser->GetHost()->IsAudioMuted() ? "1" : "0") + "）");
    }

    const CefWindowHandle handle = browser->GetHost()->GetWindowHandle();
    g_browser_window = handle;

    // 诊断：确认一次 CreateBrowser 到底造出几个 browser、各自挂在谁下面。
    static int created_count = 0;
    ++created_count;
    const HWND parent_of_handle = handle ? ::GetParent(handle) : nullptr;
    const LONG_PTR style = handle ? ::GetWindowLongPtrW(handle, GWL_STYLE) : 0;
    const cef_runtime_style_t runtime_style =
        browser->GetHost()->GetRuntimeStyle();
    char line[512] = {};
    CefRefPtr<CefFrame> main_frame = browser->GetMainFrame();
    const std::string frame_url =
        main_frame ? main_frame->GetURL().ToString() : "(no-frame)";
    ::snprintf(line, sizeof(line),
               "OnAfterCreated #%d id=%d style=%d mode=%d popup=%d opener=0x%llX "
               "hwnd=0x%llX parent=0x%llX shell=0x%llX wstyle=0x%08lX url=%s",
               created_count, browser->GetIdentifier(),
               static_cast<int>(runtime_style),
               static_cast<int>(g_embed_mode),
               static_cast<int>(browser->IsPopup()),
               static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(
                   browser->GetHost()->GetOpenerWindowHandle())),
               static_cast<unsigned long long>(
                   reinterpret_cast<uintptr_t>(handle)),
               static_cast<unsigned long long>(
                   reinterpret_cast<uintptr_t>(parent_of_handle)),
               static_cast<unsigned long long>(
                   reinterpret_cast<uintptr_t>(g_parent)),
               static_cast<unsigned long>(style), frame_url.c_str());
    LogCef(line);

    // 主 browser 才挂 CDP 通道。弹窗是独立 browser，它的 CDP 由弹窗自己的
    // 生命周期管，混在一起会让 message id 对不上（每个 browser 一套 id 空间）。
    if (!browser->IsPopup() && !g_channel) {
      g_channel = new DevToolsChannel();
      std::string channel_error;
      if (!g_channel->Attach(browser, &channel_error)) {
        LogCef("CDP 通道挂载失败: " + channel_error);
        g_channel = nullptr;
      } else {
        StartIdentityDialogTracking(window_, g_channel.get());
      }
    }

    ApplyBrowserScrollbars(browser, g_channel, g_hide_scrollbars);

    // 页面消息通道同理，只挂主 browser。
    //
    // 注意它必须在这里挂：OnAfterCreated 是主 browser 唯一一次「刚建好、
    // 还没开始加载」的时机，而脚本在 OnContextCreated 里就会尝试上报，
    // 晚一步挂上就会丢掉第一帧的测量结果。
    if (!browser->IsPopup() && !g_page_bridge) {
      g_page_bridge = new PageBridge(window_, /*pane=*/0);
      std::string bridge_error;
      if (!g_page_bridge->Attach(browser, &bridge_error)) {
        LogCef("页面消息通道挂载失败: " + bridge_error);
        g_page_bridge = nullptr;
      }
    }

    if (g_embed_mode == EmbedMode::kReparent) {
      ReparentIntoShell(handle, g_parent, g_browser_bounds);
      LogCef("已把顶层内核窗口收养为外壳子窗口");
      return;
    }

    // CreateBrowser 给的 bounds 是 DIP，CEF 会按 DPI 放大；这里再按
    // 外壳算好的物理像素矩形对齐一次，保证两边像素级一致。
    if (handle != nullptr) {
      ::SetWindowPos(handle, nullptr, g_browser_bounds.left,
                     g_browser_bounds.top,
                     g_browser_bounds.right - g_browser_bounds.left,
                     g_browser_bounds.bottom - g_browser_bounds.top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
      LogCef("内核窗口已对齐到游戏区");
    }
  }

  bool OnBeforePopup(CefRefPtr<CefBrowser> browser,
                     CefRefPtr<CefFrame> frame,
                     int popup_id,
                     const CefString& target_url,
                     const CefString& target_frame_name,
                     CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                     bool user_gesture,
                     const CefPopupFeatures& popup_features,
                     CefWindowInfo& window_info,
                     CefRefPtr<CefClient>& client,
                     CefBrowserSettings& settings,
                     CefRefPtr<CefDictionaryValue>& extra_info,
                     bool* no_javascript_access) override {
    WindowScope scope(window_);
    char line[512] = {};
    ::snprintf(line, sizeof(line),
               "OnBeforePopup url=%s name=%s gesture=%d disposition=%d mode=%d",
               target_url.ToString().c_str(), target_frame_name.ToString().c_str(),
               static_cast<int>(user_gesture),
               static_cast<int>(target_disposition),
               static_cast<int>(g_popup_mode));
    LogCef(line);

    // GBF 的 Mobage 登录会 window.open 一个授权确认窗口。默认由外壳建
    // 独立顶层窗口承载（kWindow）；kChild / kDefault 留作诊断对照。
    if (g_popup_mode == PopupMode::kCancel) {
      // 直接不让开。
      return true;
    }

    if (g_popup_mode == PopupMode::kWindow ||
        g_popup_mode == PopupMode::kChild) {
      HWND host_window = nullptr;
      if (g_popup_mode == PopupMode::kWindow) {
        host_window = CreateHostPopupWindow(window_, secondary_ ? 1 : 0,
                                            target_url, target_frame_name,
                                            popup_features);
        if (host_window != nullptr) {
          const int width = popup_features.width > 0 ? popup_features.width : 800;
          const int height =
              popup_features.height > 0 ? popup_features.height : 600;
          g_pending_popup_windows[{browser->GetIdentifier(), popup_id}] =
              host_window;
          window_info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
          window_info.SetAsChild(host_window, CefRect(0, 0, width, height));
          client = new PopupClient(browser->GetIdentifier(), popup_id,
                                   host_window, window_);
          LogCef("弹窗已交给宿主窗口 " + std::to_string(width) + "x" +
                  std::to_string(height));
          return false;
        }
        LogCef("宿主未接受弹窗，退回游戏区子窗口");
      }

      // kChild（以及 kWindow 宿主不可用时的回落）：变成外壳的子窗口，
      // 定位在**发起请求的那个窗格**中央偏上。分屏时不能一律用主窗格的
      // 矩形，否则副窗格里的登录弹窗会跳到左半边去。
      const HWND pane_parent = secondary_ ? g_secondary_parent : g_parent;
      const RECT pane_bounds =
          secondary_ ? g_secondary_bounds : g_browser_bounds;
      const int width = popup_features.width > 0 ? popup_features.width : 800;
      const int height = popup_features.height > 0 ? popup_features.height : 600;
      const int game_w = pane_bounds.right - pane_bounds.left;
      const int game_h = pane_bounds.bottom - pane_bounds.top;
      const int w = width < game_w ? width : game_w;
      const int h = height < game_h ? height : game_h;
      const int x = pane_bounds.left + (game_w - w) / 2;
      const int y = pane_bounds.top + (game_h - h) / 3;
      window_info.SetAsChild(pane_parent, CefRect(x, y, w, h));
      client = new PopupClient(browser->GetIdentifier(), popup_id, nullptr,
                               window_);
      LogCef("弹窗已收为外壳子窗口 " + std::to_string(w) + "x" +
              std::to_string(h));
      return false;
    }

    // kDefault：保留 CEF 默认行为（Chrome 风格下 = Chrome UI popup）。
    // client 仍然换成 PopupClient，避免弹窗回调污染游戏窗格状态。
    client = new PopupClient(browser->GetIdentifier(), popup_id, nullptr,
                             window_);
    return false;
  }

  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
    EndStartupBackground();
    // 网页弹窗由 PopupClient 收尾；这里绝不能清 g_browser。
    if (browser->IsPopup()) {
      return;
    }
    // 窗口在本轮拆除中已经被摘掉（例如主窗格先销毁、副窗格随后才回来）：
    // 不能再往全局状态里写，否则会改到别的窗口。
    if (g_windows.find(window_) == g_windows.end()) {
      LogCef(secondary_ ? "副游戏浏览器已关闭（窗口已移除）"
                         : "主游戏浏览器已关闭（窗口已移除）");
      return;
    }
    WindowScope scope(window_);
    if (secondary_) {
      AbortPendingPopupsForOpener(browser->GetIdentifier());
      // 副窗格带着一个还没关的确认弹窗没了：通知外壳收回窗口。
      // （通道即将卸载，dialogClosed 不会再来。）
      if (g_identity_dialog_visible[1]) {
        g_identity_dialog_visible[1] = false;
        if (!g_identity_dialog_visible[0] && g_identity_dialog_changed) {
          g_identity_dialog_changed(1, false);
        }
      }
      SetManagedCachePaneActive(ManagedPaneSlot(window_, 1), false);
      ObserveManagedCacheAddress(ManagedPaneSlot(window_, 1), std::string());
      if (g_secondary_channel) {
        g_secondary_channel->Detach();
        g_secondary_channel = nullptr;
      }
      if (g_secondary_bridge) {
        if (g_secondary_bridge->router()) {
          g_secondary_bridge->router()->OnBeforeClose(browser);
        }
        g_secondary_bridge->Detach();
        g_secondary_bridge = nullptr;
      }
      g_secondary_browser = nullptr;
      g_secondary_window = nullptr;
      if (g_active_pane == 1) {
        g_active_pane = 0;
      }
      LogCef("副游戏浏览器已关闭");
      if (g_secondary_closed) {
        // 回调常驻：关掉再开分屏还要用它清理控件。外壳的 lambda 在主函数
        // 作用域内，生命周期覆盖整个 CEF 运行期。
        g_secondary_closed();
      }
      const bool closing = g_closing;
      if (closing) {
        // 退出流程：继续按「弹窗 → 所有副窗格 → 所有主窗格」的顺序关。
        CloseRemainingBrowsers();
        return;
      }
      if (WindowCloseRequested(window_)) {
        if (g_browser) {
          LogCef("请求关闭窗口（副窗格已关闭，继续关主窗格）");
          g_browser->GetHost()->CloseBrowser(true);
        } else {
          // 主窗格先没了：整个窗口到此为止。
          FinishWindowRemoval(window_);
        }
      }
      return;
    }
    AbortPendingPopupsForOpener(browser->GetIdentifier());
    if (g_channel) {
      // 必须先 Detach：browser 销毁过程中还会有几个 CDP 回调，
      // 通道留着的化会打到已经失效的对象上。
      g_channel->Detach();
      g_channel = nullptr;
    }
    if (g_page_bridge) {
      // 路由器要求从这里通知一次，否则它内部还挂着这个 browser 的上下文表。
      if (g_page_bridge->router()) {
        g_page_bridge->router()->OnBeforeClose(browser);
      }
      g_page_bridge->Detach();
      g_page_bridge = nullptr;
    }
    g_browser = nullptr;
    g_browser_window = nullptr;

    // 「关闭左窗口」：旧主窗格销毁后，把副窗格提升为主窗格。必须在
    // g_browser 清空之后做，否则新主窗格的全局变量会被覆盖。
    if (g_promote_secondary_on_primary_close && g_secondary_browser) {
      g_promote_secondary_on_primary_close = false;
      g_browser = g_secondary_browser;
      // 提升后 handler 也必须改角色，否则后续导航/关闭仍写副窗格状态。
      CefRefPtr<CefClient> promoted_client = g_browser->GetHost()->GetClient();
      static_cast<HostClient*>(promoted_client.get())->secondary_ = false;
      g_browser_window = g_secondary_window;
      g_parent = g_secondary_parent;
      g_browser_bounds = g_secondary_bounds;
      g_secondary_browser = nullptr;
      g_secondary_window = nullptr;
      g_active_pane = 0;

      // observer 与 browser 一起转移，保留该窗格自己的 CDP 会话。
      g_channel = g_secondary_channel;
      g_secondary_channel = nullptr;
      // 确认弹窗状态跟着通道走：通道现在是 pane 0，可见标志也要挪过去，
      // 否则 dialogClosed 会更新 pane 0、pane 1 永远留着 true。
      g_identity_dialog_visible[0] = g_identity_dialog_visible[1];
      g_identity_dialog_visible[1] = false;

      // 先把副窗格的非尺寸桥卸掉，再挂主桥：同一个 browser 上不能同时有
      // 两个 CefMessageRouter，否则 query 会被其中一个随机吃掉。
      if (g_secondary_bridge) {
        g_secondary_bridge->Detach();
        g_secondary_bridge = nullptr;
      }
      if (!g_channel) {
        g_channel = new DevToolsChannel();
        std::string channel_error;
        if (!g_channel->Attach(g_browser, &channel_error)) {
          LogCef("提升后 CDP 通道挂载失败: " + channel_error);
          g_channel = nullptr;
        }
      }
      if (!g_page_bridge) {
        g_page_bridge = new PageBridge(window_, /*pane=*/0);
        std::string bridge_error;
        if (!g_page_bridge->Attach(g_browser, &bridge_error)) {
          LogCef("提升后消息通道挂载失败: " + bridge_error);
          g_page_bridge = nullptr;
        }
      }
      LogCef("副窗格已提升为主窗格 id=" +
              std::to_string(g_browser->GetIdentifier()));
      // 旧主窗格没了，缓存页面感知跟着换到提升后的这一侧（现在它是 pane 0）。
      SetManagedCachePaneActive(ManagedPaneSlot(window_, 1), false);
      SetManagedCachePaneActive(ManagedPaneSlot(window_, 0), true);
      if (g_main_frame_loaded) {
        g_main_frame_loaded();
      }
      if (g_primary_closed) {
        g_primary_closed();
      }
      return;
    }

    // 主窗格销毁完成。副窗格还活着（主窗格意外先关）时先把它也关掉，
    // 等它回来再摘窗口——否则注册表里会留下一个没人关的 browser。
    const bool closing = g_closing;
    const auto window_it = g_windows.find(window_);
    if (window_it != g_windows.end() && !window_it->second.primary_notified) {
      window_it->second.primary_notified = true;
      if (g_primary_closed) {
        g_primary_closed();
      }
    }
    if (g_secondary_browser) {
      LogCef("主窗格已关闭，顺带关闭副窗格");
      g_secondary_browser->GetHost()->CloseBrowser(true);
      return;
    }
    if (closing) {
      CloseRemainingBrowsers();
      return;
    }
    FinishWindowRemoval(window_);
  }

  bool OnProcessMessageReceived(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefFrame> frame,
      CefProcessId source_process,
      CefRefPtr<CefProcessMessage> message) override {
    // 渲染进程发来的消息全部交给**该窗格自己的**消息路由器。它返回 false
    // 表示这条消息不是它的（不是 cefQuery 的请求/响应）。
    WindowScope scope(window_);
    if (secondary_) {
      return g_secondary_bridge && g_secondary_bridge->router() &&
             g_secondary_bridge->router()->OnProcessMessageReceived(
                 browser, frame, source_process, message);
    }
    if (g_page_bridge && g_page_bridge->router()) {
      return g_page_bridge->router()->OnProcessMessageReceived(
          browser, frame, source_process, message);
    }
    return false;
  }

  void OnLoadStart(CefRefPtr<CefBrowser> browser,
                   CefRefPtr<CefFrame> frame,
                   TransitionType /*transition_type*/) override {
    if (g_audio_muted && frame && frame->IsMain() && !browser->IsPopup()) {
      // Chrome reapplies the site's sound setting when the primary page
      // changes. Restore the shell's mute after the new document commits.
      browser->GetHost()->SetAudioMuted(true);
    }
  }

  void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                 CefRefPtr<CefFrame> frame,
                 int http_status_code) override {
    if (frame != nullptr && frame->IsMain()) {
      WindowScope scope(window_);
      EndStartupBackground();
      // A replacement renderer starts with the browser's original extra_info.
      // Refresh both its cached flags and the current document after navigation.
      // Navigation refreshes only this browser. Broadcasting emulation/style
      // changes here also touches resized games in other shell windows.
      ApplyBrowserPageFlag(browser, "Grancypher.ElementDragging", g_element_dragging,
                           BuildElementDraggingScript(g_element_dragging));
      ApplyBrowserPageFlag(browser, "Grancypher.ContextMenus", g_context_menus_disabled,
                           BuildContextMenuScript(g_context_menus_disabled));
      ApplyGameFitMode(frame);
      // Emulation state may be lost across navigation; restore this pane only.
      ApplyBrowserScrollbars(browser, secondary_ ? g_secondary_channel : g_channel,
                             g_hide_scrollbars);
      if (IsShellPageFrame(frame)) {
        frame->ExecuteJavaScript(BuildScrollbarStyleScript(g_dark_scrollbars),
                                 frame->GetURL(), 0);
      }
      LogCef(std::string(secondary_ ? "副窗格" : "主窗格") +
              "主框架加载完成 status=" + std::to_string(http_status_code));
      if (secondary_) {
        ObserveManagedCacheAddress(ManagedPaneSlot(window_, 1),
                                   frame->GetURL().ToString());
        NoteManagedCacheNavigation(ManagedPaneSlot(window_, 1), false);
        NotifyBrowserState(browser, /*secondary=*/true);
        // 确认弹窗还开着时导航，新文档里的守卫是全新的，需要重新激活。
        ReapplyIdentityDialogGuardIfVisible(window_);
        return;
      }
      // 扩展加载挂在第一次加载完成上：那时 CDP 端点一定已经起来了。
      // 回调自己负责幂等（只装一次），这里每次都调。
      if (g_main_frame_loaded) {
        g_main_frame_loaded();
      }
      ProbeExtensionsIfRequested();
      ObserveManagedCacheAddress(ManagedPaneSlot(window_, 0),
                                 frame->GetURL().ToString());
      NoteManagedCacheNavigation(ManagedPaneSlot(window_, 0), false);
      // 加载结束后前进/后退的可用性才算最终确定（导航过程中
      // CanGoBack 还可能返回 false）。
      NotifyBrowserState(browser, /*secondary=*/false);
      ReapplyIdentityDialogGuardIfVisible(window_);
    }
  }

  void OnLoadError(CefRefPtr<CefBrowser> browser,
                   CefRefPtr<CefFrame> frame,
                   ErrorCode error_code,
                   const CefString& error_text,
                   const CefString& failed_url) override {
    if (frame != nullptr && frame->IsMain()) {
      WindowScope scope(window_);
      EndStartupBackground();
      LogCef("主框架加载失败 code=" + std::to_string(error_code) + " " +
              error_text.ToString());
    }
  }

 private:
  static void RemoveStartupSurface(HWND surface, int expected) {
    if (::IsWindow(surface) && reinterpret_cast<INT_PTR>(::GetPropW(surface, L"GrancypherStartupBrowser")) == expected)
      ::DestroyWindow(surface);
  }
  void BeginStartupBackground(CefRefPtr<CefBrowser> browser) {
    if (!dark_startup_) return;
    static const ATOM surface_class = [] {
      WNDCLASSW cls = {};
      cls.hInstance = ::GetModuleHandleW(nullptr);
      cls.lpszClassName = L"GrancypherStartupSurface";
      cls.hbrBackground = ::CreateSolidBrush(RGB(14, 15, 17));
      cls.lpfnWndProc = [](HWND hwnd, UINT message, WPARAM wp, LPARAM lp) -> LRESULT {
        if (message == WM_NCHITTEST) return HTTRANSPARENT;
        return ::DefWindowProcW(hwnd, message, wp, lp);
      };
      return ::RegisterClassW(&cls);
    }();
    if (!surface_class) return;
    const HWND parent = secondary_ ? g_secondary_parent : g_parent;
    RECT bounds = {};
    if (!parent || !::GetClientRect(parent, &bounds)) return;
    // A small opaque sibling covers Chrome's empty white WebContents, without
    // changing browser visibility, page colors, focus, timers or rendering.
    startup_window_ = ::CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_LAYERED, L"GrancypherStartupSurface",
        L"", WS_CHILD | WS_VISIBLE, 0, 0, bounds.right, bounds.bottom,
        parent, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    if (!startup_window_) return;
    // Chrome uses DirectComposition; a layered child participates above that
    // surface instead of having its GDI background covered by Chromium.
    ::SetLayeredWindowAttributes(startup_window_, 0, 255, LWA_ALPHA);
    startup_browser_id_ = browser->GetIdentifier();
    ::SetPropW(startup_window_, L"GrancypherStartupBrowser",
               reinterpret_cast<HANDLE>(static_cast<INT_PTR>(startup_browser_id_)));
    startup_background_active_ = true;
    ::SetWindowPos(startup_window_, HWND_TOP, 0, 0, bounds.right, bounds.bottom,
                   SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ::RedrawWindow(startup_window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW);
    CefPostTask(TID_UI, base::BindOnce([](HWND surface, int expected) {
      if (::IsWindow(surface) && reinterpret_cast<INT_PTR>(::GetPropW(surface, L"GrancypherStartupBrowser")) == expected)
        ::SetWindowPos(surface, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }, startup_window_, startup_browser_id_));
    // A stalled page must not remain covered. Only this exact surface can be
    // removed by the delayed task, even if Windows later reuses the HWND.
    CefPostDelayedTask(TID_UI, base::BindOnce(&HostClient::RemoveStartupSurface,
                       startup_window_, startup_browser_id_), 2500);
  }
  void EndStartupBackground() {
    if (!startup_background_active_) return;
    RemoveStartupSurface(startup_window_, startup_browser_id_);
    startup_window_ = nullptr;
    startup_background_active_ = false;
  }
  HWND startup_window_ = nullptr;
  int startup_browser_id_ = 0;
  bool dark_startup_ = false;
  bool startup_background_active_ = false;
  ShellWindowId window_ = 0;
  bool secondary_ = false;
  CefRefPtr<ManagedCacheRequestHandler> managed_cache_handler_;
  IMPLEMENT_REFCOUNTING(HostClient);
};

// Default Chrome frames can be shown before OnAfterCreated. Make only these
// disposable top-level frames transparent at native creation time; child CEF
// content and Qt shell windows are never affected.
HHOOK g_default_frame_hook = nullptr;
std::map<HWND, WNDPROC> g_hidden_chrome_frames;
// 「正在开开发者工具」的放行标记。
//
// DevTools 前端窗口和要收起来的默认弹窗帧长得一模一样：顶层、
// Chrome_WidgetWin_1、WS_CAPTION|WS_THICKFRAME 全中。按标题认是行不通的——
// 实测 HCBT_CREATEWND 那一刻 CREATESTRUCT 的 lpszName 还是空串（标题是建完
// 之后才设的）。而 ShowDevTools 是同步建窗口的（实测「Chrome source frame
// hidden」那行落在 ShowDevTools 返回之前），所以在调用外围打标就够了。
bool g_devtools_frame_pending = false;
LRESULT CALLBACK HiddenChromeFrameProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  auto it = g_hidden_chrome_frames.find(hwnd);
  if (it == g_hidden_chrome_frames.end()) return ::DefWindowProcW(hwnd, message, wparam, lparam);
  const WNDPROC original = it->second;
  if (message == WM_NCDESTROY) {
    g_hidden_chrome_frames.erase(it);
    ::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(original));
    return ::CallWindowProcW(original, hwnd, message, wparam, lparam);
  }
  const LRESULT result = ::CallWindowProcW(original, hwnd, message, wparam, lparam);
  if (message == WM_CREATE || message == WM_WINDOWPOSCHANGING) {
    // HWND creation is now complete, so layered opacity can be applied reliably.
    ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
        (::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & ~WS_EX_APPWINDOW) |
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
    ::SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
    if (message == WM_WINDOWPOSCHANGING) {
      auto* position = reinterpret_cast<WINDOWPOS*>(lparam);
      position->flags = (position->flags & ~SWP_SHOWWINDOW) | SWP_NOACTIVATE;
    }
  }
  return result;
}

LRESULT CALLBACK HideDefaultChromeFrame(int code, WPARAM wparam, LPARAM lparam) {
  if (code == HCBT_CREATEWND) {
    const HWND hwnd = reinterpret_cast<HWND>(wparam);
    auto* creation = reinterpret_cast<CBT_CREATEWNDW*>(lparam);
    wchar_t name[128]{};
    ::GetClassNameW(hwnd, name, 128);
    if (creation && creation->lpcs &&
        !(creation->lpcs->style & WS_CHILD) &&
        (creation->lpcs->style & (WS_CAPTION | WS_THICKFRAME)) == (WS_CAPTION | WS_THICKFRAME) &&
        ::wcsncmp(name, L"Chrome_WidgetWin_", 17) == 0) {
      // DevTools 前端窗口是用户按 F12 主动要看的，内核建完就要显示，整段跳过。
      if (g_devtools_frame_pending) {
        g_devtools_frame_pending = false;
        LogCef("开发者工具窗口交给内核显示");
        return ::CallNextHookEx(g_default_frame_hook, code, wparam, lparam);
      }
      const auto original = reinterpret_cast<WNDPROC>(::GetWindowLongPtrW(hwnd, GWLP_WNDPROC));
      if (original) {
        g_hidden_chrome_frames[hwnd] = original;
        ::SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(HiddenChromeFrameProc));
      }
      creation->lpcs->style &= ~WS_VISIBLE;
      creation->lpcs->dwExStyle &= ~WS_EX_APPWINDOW;
      creation->lpcs->dwExStyle |= WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
      ::SetWindowLongPtrW(hwnd, GWL_EXSTYLE,
          ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE);
      ::SetLayeredWindowAttributes(hwnd, 0, 0, LWA_ALPHA);
      LogCef("Chrome source frame hidden before first display");
    }
  }
  if (code == HCBT_ACTIVATE && g_hidden_chrome_frames.count(reinterpret_cast<HWND>(wparam))) return 1;
  return ::CallNextHookEx(g_default_frame_hook, code, wparam, lparam);
}

// 被收养的网页弹窗（扩展页面 / Chrome UI 页面）。
//
// 扩展被重载或卸载后（比如在 chrome://extensions 里改「允许访问文件网址」，
// Chromium 会重载扩展来应用），它名下的页面会被导航到新标签页
// （请求里是 chrome://new-tab-page/）。外壳没有标签栏，而且 CEF 对这个
// profile 类型的 NTP 渲染不出来（new_tab_ui.cc: Requested load of
// chrome://newtab/ for incorrect profile type），留着就是一个空白窗口，
// 所以直接关掉。
// 被收养的页面先挂 about:blank 占位多久再导航。这段时间用来等源窗口和
// 刚被收起的扩展侧边栏真正拆完——扩展页面加载即自检 getContexts()，残留
// 文档会让它以为「已经有侧边栏了」从而 window.close()（太郎窗口栏实测）。
constexpr int kAdoptedNavigationDelayMs = 400;

class AdoptedPageClient : public PopupClient {
 public:
  AdoptedPageClient(HWND host_window, std::string target_url)
      : PopupClient(0, 0, host_window), target_url_(std::move(target_url)) {
    // 先不显示：这段延迟里窗口里只有 about:blank，露出来只会闪一下底色。
    show_on_create_ = false;
  }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    PopupClient::OnAfterCreated(browser);
    // chrome.windows.create 会留下一个被藏起来的源窗口，它和刚被收起的
    // 侧边栏都可能还在拆。扩展页面（太郎侧栏）一加载就自检
    // chrome.runtime.getContexts()，把这两份残留文档算进去就会 window.close()。
    // 先挂 about:blank，等它们真的没了再导航。
    CefPostDelayedTask(
        TID_UI,
        base::BindOnce(
            [](CefRefPtr<AdoptedPageClient> self, CefRefPtr<CefBrowser> target,
               std::string url) {
              if (!target || !target->IsValid() ||
                  target->GetMainFrame() == nullptr) {
                return;
              }
              if (!self->RevealHost(target->GetIdentifier())) {
                return;
              }
              target->GetHost()->SetFocus(true);
              target->GetMainFrame()->LoadURL(url);
            },
            CefRefPtr<AdoptedPageClient>(this), browser, target_url_),
        kAdoptedNavigationDelayMs);
  }
  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request, bool user_gesture,
                      bool is_redirect) override {
    if (!frame->IsMain()) return false;
    // 导航请求里是 chrome://new-tab-page/，CDP 那边看到的是 chrome://newtab/，
    // 两种写法都要认。
    const std::string url = request->GetURL();
    if (url != "chrome://newtab/" && url != "chrome://newtab" &&
        url != "chrome://new-tab-page/" && url != "chrome://new-tab-page") {
      return false;
    }
    LogCef("网页弹窗导航到新标签页，关闭窗口");
    CefPostTask(TID_UI, base::BindOnce([](CefRefPtr<CefBrowser> closing) {
      closing->GetHost()->CloseBrowser(true);
    }, browser));
    return true;
  }
 private:
  std::string target_url_;
  IMPLEMENT_REFCOUNTING(AdoptedPageClient);
};

// Chrome UI and extension tabs.create bypass HostClient::OnBeforePopup.
// Adopt their first navigation into a native hosted page using the same profile.
class ChromeCreatedClient : public PopupClient {
 public:
  ChromeCreatedClient() : PopupClient(0, 0, nullptr) {}
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    const HWND source = ::GetAncestor(browser->GetHost()->GetWindowHandle(), GA_ROOT);
    source_window_ = source;
    source_scale_ = WindowScale(source);
    BYTE opacity = 255;
    DWORD flags = 0;
    COLORREF color = 0;
    if (::GetLayeredWindowAttributes(source, &color, &opacity, &flags) &&
        (flags & LWA_ALPHA) && opacity == 0)
      LogCef("Chrome source frame has zero opacity before adoption");
    ::ShowWindow(source, SW_HIDE);
    PopupClient::OnAfterCreated(browser);
  }
  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser, CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request, bool user_gesture,
                      bool is_redirect) override {
    if (!frame->IsMain() || adopted_) return false;
    const std::string url = request->GetURL();
    if (url.empty() || url == "about:blank" || url == "chrome://newtab/") return false;
    CefPopupFeatures features;
    features.width = 900;
    features.height = 700;
    // 扩展用 chrome.windows.create 指定的尺寸（如太郎窗口栏的 360x800）
    // 只体现在那个被藏起来的源窗口上，这里按物理像素量回来再折成 DIP；
    // 量不到（源窗口已拆 / 尺寸异常）就沿用旧默认值。
    const double scale = source_scale_ > 0 ? source_scale_ : 1.0;
    RECT source_bounds = {};
    if (source_window_ != nullptr && ::GetWindowRect(source_window_, &source_bounds)) {
      const int width = static_cast<int>(
          std::lround((source_bounds.right - source_bounds.left) / scale));
      const int height = static_cast<int>(
          std::lround((source_bounds.bottom - source_bounds.top) / scale));
      if (width >= 320 && height >= 300) {
        features.width = width;
        features.height = height;
        LogCef("网页窗口版按源窗口尺寸接管: " + std::to_string(width) + "x" +
                std::to_string(height));
      }
    }
    HWND host = CreateHostPopupWindow(0, 0, url, "", features);
    if (!host) return false;
    CefWindowInfo info;
    info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
    info.SetAsChild(host, CefRect(0, 0,
                                  static_cast<int>(std::lround(features.width * scale)),
                                  static_cast<int>(std::lround(features.height * scale))));
    CefBrowserSettings settings;
    if (!CefBrowserHost::CreateBrowser(info, new AdoptedPageClient(host, url),
            "about:blank", settings, nullptr,
            browser->GetHost()->GetRequestContext())) {
      DestroyPopupHostWindow(host);
      return false;
    }
    adopted_ = true;
    CefPostTask(TID_UI, base::BindOnce([](CefRefPtr<CefBrowser> original) {
      original->GetHost()->CloseBrowser(true);
    }, browser));
    return true;
  }
 private:
  bool adopted_ = false;
  // 被藏起来的源窗口：chrome.windows.create 把扩展要的尺寸建在这上面。
  HWND source_window_ = nullptr;
  float source_scale_ = 1.0f;
  IMPLEMENT_REFCOUNTING(ChromeCreatedClient);
};

class HostApp : public CefApp, public CefBrowserProcessHandler {
 public:
  explicit HostApp(CefHostConfig config) : config_(std::move(config)) {}

  CefRefPtr<CefBrowserProcessHandler> GetBrowserProcessHandler() override {
    return this;
  }

  CefRefPtr<CefClient> GetDefaultClient() override {
    return new ChromeCreatedClient();
  }

  void OnBeforeCommandLineProcessing(
      const CefString& process_type,
      CefRefPtr<CefCommandLine> command_line) override {
    // 浏览器进程才需要这些开关；renderer 子进程继承命令行。
    if (!process_type.empty()) {
      return;
    }
    // 带值的开关必须用 AppendSwitchWithValue 拆成 name / value。CEF 的
    // AppendSwitch 只接受名字：传 "name=value" 会得到一个名叫 "name=value"
    // 的布尔开关，Chromium 的 HasSwitch("name") 永远读不到——手动代理、UA、
    // --disk-cache-dir 这些就全部静默失效（2026-10-31 实测）。
    command_line->AppendSwitchWithValue("lang", config_.locale);
    command_line->AppendSwitchWithValue("accept-lang", config_.locale);
    if (config_.disable_gpu) {
      command_line->AppendSwitch("disable-gpu");
      command_line->AppendSwitch("disable-gpu-compositing");
      LogCef("已注入 --disable-gpu（软件渲染）");
    }
    if (config_.enable_extension_debugging) {
      command_line->AppendSwitch("enable-unsafe-extension-debugging");
    }
    // 会话恢复的兜底。PurgeSessionRestoreState 已经把 Sessions/ 清空，
    // 正常情况下没有东西可恢复；这个开关再压掉「上次异常退出」的气泡，
    // 免得 chrome 风格下露出一个我们没有 UI 去关的提示条。
    command_line->AppendSwitch("disable-session-crashed-bubble");

    // 由 core/kernel_command_line 拼好的开关（代理、UA、图形后端、
    // --disable-features 合并后的结果等）。这里只按 '=' 拆成 name / value，
    // 语义由 core 决定（那里有单测覆盖）。
    for (const std::string& text : config_.extra_switches) {
      if (text.size() < 3 || text[0] != '-' || text[1] != '-') {
        continue;
      }
      const std::string body = text.substr(2);
      const std::string::size_type equals = body.find('=');
      if (equals == std::string::npos) {
        command_line->AppendSwitch(CefString(body));
        continue;
      }
      // CEF 156 的已知崩溃点：--disable-features 走 AppendSwitchWithValue
      // 会在 CreateBrowser 阶段直接 0xC0000005（2026-10-31 实测，换任意
      // value 都一样）。只能保留整串追加——它不会进入内核的开关表，等于是
      // 旧版一直以来的空操作，但至少不会把程序带崩。其余带值开关都正常。
      if (body.compare(0, 16, "disable-features") == 0) {
        command_line->AppendSwitch(CefString(body));
        continue;
      }
      command_line->AppendSwitchWithValue(CefString(body.substr(0, equals)),
                                          CefString(body.substr(equals + 1)));
    }
    if (!config_.disable_gpu && !config_.graphics_adapter_id.empty()) {
      bool found = false;
      for (const auto& adapter : EnumerateGpuAdapters()) {
        if (adapter.id != config_.graphics_adapter_id) continue;
        command_line->AppendSwitchWithValue("use-adapter-luid", adapter.luid);
        LogCef("CEF 指定显卡: " + adapter.id + " LUID=" + adapter.luid);
        found = true;
        break;
      }
      if (!found) LogCef("指定显卡已不可用，CEF 回退到自动选择");
    }
    // Match the legacy WebView2 FluentOverlay setting with Chromium's native
    // overlay path. Keep other requested features when adding this feature.
    std::string features = command_line->GetSwitchValue("enable-features").ToString();
    if (!features.empty()) features += ",";
    features += "OverlayScrollbar";
    command_line->AppendSwitchWithValue("enable-features", features);
    // 探针会用它把游戏域名指到本机；记下内核实际读到的值，方便确认开关
    // 没有被命令行拼装吞掉。
    if (command_line->HasSwitch("host-resolver-rules")) {
      LogCef("host-resolver-rules=" +
             command_line->GetSwitchValue("host-resolver-rules").ToString());
    }
    LogCef("命令行已处理");
  }

 private:
  CefHostConfig config_;
  IMPLEMENT_REFCOUNTING(HostApp);
};

CefRefPtr<HostApp> g_app;

// 探针实现。放在这里而不是 HostClient 里，是因为它同时要用到 g_channel
// 和 HostClient 的回调时机（加载完成之后 CDP 才能连上）。
//
// 已经得到的结论（2026-10-27，CEF 156）：
//   1. page 级（ExecuteDevToolsMethod）发 Extensions.* → `Method not available.`
//      Extensions 是 browser 域，page session 下没有。
//   2. browser 级（WebSocket）发 Extensions.loadUnpacked → 可用。
//   3. **browser 级的 HTTP/WS 调用不能在 UI 线程同步等**。
//      `/json/version` 要回 UI 线程去收集 target 信息，而 UI 线程正阻塞在
//      recv 上等它 —— 直接死锁，表现是「连接建立成功但一个字节都不回」。
//      所以这一整段必须跑在工作线程上。
void ProbeExtensionsIfRequested();

// 工作线程入口。用 CreateThread 而不是 std::thread：MinGW 下 std::thread
// 依赖 winpthreads，链接多一层不确定性；这里只需要「跑完就退出」，
// 裸线程足够。
DWORD WINAPI ProbeThreadProc(void* /*param*/) {
  wchar_t value[MAX_PATH] = {};
  const DWORD length =
      ::GetEnvironmentVariableW(L"GRANCYPHER_PROBE_CDP", value, MAX_PATH);
  if (length == 0) {
    return 0;
  }
  const std::string directory = Narrow(std::wstring(value, length));
  LogCef("探针：走 browser 级 WebSocket 装扩展 " + directory);

  BrowserCdp cdp;
  std::string error;
  if (!cdp.Connect(g_debug_port, &error, 8000)) {
    LogCef("探针：连接失败 " + error);
    return 0;
  }

  std::string extension_id;
  if (!cdp.LoadUnpacked(directory, &extension_id, &error)) {
    LogCef("探针：loadUnpacked 失败 " + error);
    return 0;
  }
  LogCef("探针：loadUnpacked 成功 id=" + extension_id);

  std::string json;
  if (cdp.GetExtensions(&json, &error)) {
    LogCef("探针：已装扩展 " + json);
  } else {
    LogCef("探针：getExtensions 失败 " + error);
  }
  cdp.Close();
  return 0;
}

void ProbeExtensionsIfRequested() {
  static bool done = false;
  if (done) {
    return;
  }
  wchar_t value[MAX_PATH] = {};
  const DWORD length =
      ::GetEnvironmentVariableW(L"GRANCYPHER_PROBE_CDP", value, MAX_PATH);
  if (length == 0) {
    return;
  }
  done = true;
  ::CloseHandle(::CreateThread(nullptr, 0, &ProbeThreadProc, nullptr, 0,
                               nullptr));
}

// ===========================================================================
// 渲染进程
// ===========================================================================
//
// 这一段**跑在 renderer 子进程里**，不是浏览器进程。
//
// 为什么必须要有：CEF 没有 WebView2 的
// `AddScriptToExecuteOnDocumentCreated`。想在页面脚本之前插一脚，唯一的官方
// 入口是渲染进程的 `CefRenderProcessHandler::OnContextCreated`——V8 上下文
// 刚建好、页面一行 JS 都还没跑的时候。同理，`window.cefQuery` 也必须由渲染
// 进程侧的 `CefMessageRouterRendererSide` 注入到每个上下文里。
//
// 代价是子进程不能再传 nullptr 给 CefExecuteProcess（以前省了这一步）。
//
// 配置怎么过来：浏览器进程 CreateBrowser 时塞进 extra_info，渲染进程在
// OnBrowserCreated 里取。不能直接读宿主设置——AppSettings 活在浏览器进程。
// Extension documents and browser WebUI own their globals and lifecycle.
// The shell only adds page behavior to ordinary browsing documents.
bool IsShellPageFrame(CefRefPtr<CefFrame> frame) {
  if (!frame) return false;
  const std::string url = frame->GetURL().ToString();
  return url.rfind("chrome:", 0) != 0 &&
         url.rfind("chrome-extension:", 0) != 0 &&
         url.rfind("chrome-untrusted:", 0) != 0 &&
         url.rfind("chrome-error:", 0) != 0 &&
         url.rfind("chrome-search:", 0) != 0 &&
         url.rfind("devtools:", 0) != 0;
}

void ApplyGameFitMode(const CefRefPtr<CefFrame>& frame) {
  if (!IsShellPageFrame(frame)) return;
  auto message = CefProcessMessage::Create("Grancypher.GameFitMode");
  message->GetArgumentList()->SetInt(0, static_cast<int>(g_game_fit_mode));
  frame->SendProcessMessage(PID_RENDERER, message);
  frame->ExecuteJavaScript(BuildGameFitModeScript(g_game_fit_mode),
                           frame->GetURL(), 0);
}

class RenderApp : public CefApp, public CefRenderProcessHandler {
 public:
  // 必须显式写：DISALLOW_COPY_AND_ASSIGN 里那个 = delete 的拷贝构造也算
  // 「用户声明的构造函数」，会把隐式默认构造吃掉，于是 new RenderApp()
  // 报 "no matching constructor"。
  RenderApp() = default;

  CefRefPtr<CefRenderProcessHandler> GetRenderProcessHandler() override {
    return this;
  }

  void OnBrowserCreated(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefDictionaryValue> extra_info) override {
    // 外壳自己开的扩展界面（popup / 侧栏）走另一条路：只装「当前页面」垫片，
    // 不碰 window.cefQuery 和游戏页脚本——那些是网页的行为，扩展页面有自己的
    // 全局对象和生命周期。
    if (extra_info && extra_info->GetBool("extension_ui_page")) {
      ext_ui_pages_[browser->GetIdentifier()] =
          RenderExtensionUi{browser,
                            extra_info->GetString("current_page_url").ToString()};
      return;
    }
    // Auxiliary extension UI and browser-created popups have no shell bridge.
    if (!extra_info || !extra_info->GetBool("shell_page_scripts")) return;
    RenderBrowserConfig stored;
    stored.browser = browser;
    if (extra_info) {
      stored.page.dark_scrollbars = extra_info->GetBool("dark_scrollbars");
      stored.page.hide_scrollbars = extra_info->GetBool("hide_scrollbars");
      if (extra_info->HasKey("auto_crop")) {
        stored.page.auto_crop = extra_info->GetBool("auto_crop");
      }
      stored.page.game_fit_mode =
          static_cast<GameFitMode>(extra_info->GetInt("game_fit_mode"));
      if (extra_info->HasKey("element_dragging")) {
        stored.page.element_dragging = extra_info->GetBool("element_dragging");
      }
      if (extra_info->HasKey("context_menus_disabled")) {
        stored.page.context_menus_disabled =
            extra_info->GetBool("context_menus_disabled");
      }
    }
    configs_[browser->GetIdentifier()] = std::move(stored);
  }

  void OnBrowserDestroyed(CefRefPtr<CefBrowser> browser) override {
    const auto ui = ext_ui_pages_.find(browser->GetIdentifier());
    // 和下面 configs_ 同一个坑：CEF 可能先用同一个 id 建替身浏览器、再销毁
    // 旧的，所以只认「这条记录确实是这个 browser 的」。
    if (ui != ext_ui_pages_.end() && ui->second.browser->IsSame(browser)) {
      ext_ui_pages_.erase(ui);
    }
    const auto found = configs_.find(browser->GetIdentifier());
    // CEF may create a replacement browser with the same identifier before
    // destroying the old one. Do not discard the replacement's configuration.
    if (found == configs_.end() || !found->second.browser->IsSame(browser)) return;
    bound_contexts_.erase(browser->GetIdentifier());
    configs_.erase(found);
  }

  void OnContextCreated(CefRefPtr<CefBrowser> browser,
                        CefRefPtr<CefFrame> frame,
                        CefRefPtr<CefV8Context> context) override {
    if (!browser || !context) return;
    const auto ui = ext_ui_pages_.find(browser->GetIdentifier());
    if (ui != ext_ui_pages_.end()) {
      InjectExtensionUiShim(frame, context, ui->second);
      return;
    }
    // 内核按 chrome.sidePanel 自己开的界面窗口不经过 CreateAuxBrowser，也就
    // 没有 extra_info，上面那条路不会命中。这类窗口同样是扩展界面页，垫片
    // 必须照样赶在 document-start 装上：晚到的角标轮询实测要 ~1 秒才投到
    // （2026-11-15：侧栏页 282ms 挂载时哨兵还是 undefined），太郎会在这时把
    // 侧栏自己的 tab id 记成「当前页面」，之后 debugger 永远 attach 到侧栏，
    // 贡献度 / BOSS 状态一帧都收不到。
    //
    // 这里拿不到「用户在看的网页」URL（那只有外壳创建浏览器时才知道）。
    // 传空串，垫片按「活动的非扩展界面 tab」自己挑。
    if (frame->IsMain() &&
        frame->GetURL().ToString().rfind("chrome-extension://", 0) == 0) {
      const RenderExtensionUi extension_page{browser, std::string()};
      InjectExtensionUiShim(frame, context, extension_page);
      return;
    }
    if (!IsShellPageFrame(frame)) return;
    const auto found = configs_.find(browser->GetIdentifier());
    if (found == configs_.end()) return;

    // OnContextCreated also reports extension/content/user-script isolated
    // worlds. GetV8Context returns this frame's main-world context (CEF #3867).
    // Never install shell bindings or re-enter main-world JS from those worlds.
    const auto main_context = frame->GetV8Context();
    if (!main_context || !context->IsSame(main_context)) return;
    auto& bound = bound_contexts_[browser->GetIdentifier()];
    if (std::any_of(bound.begin(), bound.end(), [&context](const auto& entry) {
          return entry->IsSame(context);
        })) return;

    // 顺序不能反：先装 window.cefQuery，再注入页面脚本。脚本一执行就可能
    // 立刻上报宽度，通道没装好的话那次上报会丢。
    if (!router_) {
      CefMessageRouterConfig router_config;
      router_config.js_query_function = "cefQuery";
      router_config.js_cancel_function = "cefQueryCancel";
      router_ = CefMessageRouterRendererSide::Create(router_config);
    }
    if (router_) {
      router_->OnContextCreated(browser, frame, context);
      bound.push_back(context);
    }

    const RenderBrowserConfig stored = found->second;
    frame->ExecuteJavaScript(BuildScrollbarVisibilityScript(stored.page.hide_scrollbars),
                             frame->GetURL(), 0);
    if (!frame->IsMain()) return;
    const std::string page_script = BuildDocumentStartScript(stored.page);
    frame->ExecuteJavaScript(page_script, frame->GetURL(), 0);
  }

  void OnContextReleased(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         CefRefPtr<CefV8Context> context) override {
    if (!browser || !context) return;
    const auto found = bound_contexts_.find(browser->GetIdentifier());
    if (found == bound_contexts_.end()) return;
    auto& bound = found->second;
    const auto entry = std::find_if(
        bound.begin(), bound.end(), [&context](const auto& candidate) {
          return candidate->IsSame(context);
        });
    if (entry == bound.end()) return;
    if (router_) router_->OnContextReleased(browser, frame, context);
    bound.erase(entry);  // CEF forbids retaining the context after this callback.
    if (bound.empty()) bound_contexts_.erase(found);
  }

  bool OnProcessMessageReceived(
      CefRefPtr<CefBrowser> browser,
      CefRefPtr<CefFrame> frame,
      CefProcessId source_process,
      CefRefPtr<CefProcessMessage> message) override {
    const auto config = browser ? configs_.find(browser->GetIdentifier())
                                : configs_.end();
    const bool shell_message = source_process == PID_BROWSER &&
                               config != configs_.end() && message;
    if (shell_message && message->GetName() == "Grancypher.ScrollbarsHidden") {
      config->second.page.hide_scrollbars =
          message->GetArgumentList()->GetBool(0);
      return true;
    }
    if (shell_message && message->GetName() == "Grancypher.GameFitMode") {
      config->second.page.game_fit_mode =
          static_cast<GameFitMode>(message->GetArgumentList()->GetInt(0));
      return true;
    }
    // 元素拖动同理：记住最新值，下次导航的 document-start 脚本直接带上。
    if (shell_message && message->GetName() == "Grancypher.ElementDragging") {
      config->second.page.element_dragging =
          message->GetArgumentList()->GetBool(0);
      return true;
    }
    // 右键菜单拦截也一样，导航后继续沿用最新设置。
    if (shell_message && message->GetName() == "Grancypher.ContextMenus") {
      config->second.page.context_menus_disabled =
          message->GetArgumentList()->GetBool(0);
      return true;
    }
    return router_ && router_->OnProcessMessageReceived(browser, frame,
                                                       source_process, message);
  }

 private:
  // 外壳自己开的扩展界面：browser id → 打开它时用户在看的那个网页 URL。
  //
  // 这个声明必须在下面的成员函数**之前**：函数签名不在「类完整上下文」里，
  // 参数类型那时还没被看见。
  struct RenderExtensionUi {
    CefRefPtr<CefBrowser> browser;
    std::string page_url;
  };

  // 扩展界面页（外壳自己开的 popup / 侧栏）的垫片注入。
  //
  // 为什么必须赶在 document-start：扩展的 popup 页面一加载就查「当前是哪个
  // 页面」，等 OnLoadEnd 再改已经晚了——那一问一答就是「篡改猴没有访问此页面
  // 的权限」出现的地方。
  //
  // 只认主框架的主世界：iframe 里的 chrome.tabs 不该由我们改；隔离世界里
  // 重入主世界脚本是 CEF #3867 明确禁止的（见上面 OnContextCreated 的注释）。
  void InjectExtensionUiShim(CefRefPtr<CefFrame> frame,
                             CefRefPtr<CefV8Context> context,
                             const RenderExtensionUi& stored) {
    if (!frame || !frame->IsMain()) {
      return;
    }
    const std::string url = frame->GetURL().ToString();
    // 上下文刚建好时 URL 有可能还是空的，那种情况按扩展界面自己处理。
    if (!url.empty() && url.rfind("chrome-extension://", 0) != 0) {
      return;
    }
    const auto main_context = frame->GetV8Context();
    if (!main_context || !context->IsSame(main_context)) {
      return;
    }
    // 必须用 CefV8Context::Eval，不能用 frame->ExecuteJavaScript：后者在内核
    // 那边等于往页面里塞一段 inline 脚本，而扩展页吃 MV3 默认 CSP
    // （`script-src 'self'`），inline 直接被拦掉。实测拦下时控制台打的是
    // 「Executing inline script violates the following Content Security
    // Policy directive」，垫片一行都没跑。Eval 走的是 V8 自己的编译执行，
    // 不经过这条内容策略检查。
    //
    // retval / exception 只能接住不看：渲染进程这边没有日志通路（日志路径是
    // 浏览器进程初始化出来的）。脚本成败由垫片自己写的
    // __grancypherExtUiShimmed 哨兵判定，探针读那个。
    CefRefPtr<CefV8Value> retval;
    CefRefPtr<CefV8Exception> exception;
    context->Eval(BuildExtensionUiShimScript(stored.page_url), url, 0, retval,
                  exception);
  }

  // 渲染进程侧拿到的、与「一个 browser」绑定的配置。
  //
  struct RenderBrowserConfig {
    CefRefPtr<CefBrowser> browser;
    PageScriptConfig page;
  };

  CefRefPtr<CefMessageRouterRendererSide> router_;
  std::map<int, RenderBrowserConfig> configs_;
  std::map<int, RenderExtensionUi> ext_ui_pages_;
  std::map<int, std::vector<CefRefPtr<CefV8Context>>> bound_contexts_;

  IMPLEMENT_REFCOUNTING(RenderApp);
  DISALLOW_COPY_AND_ASSIGN(RenderApp);
};

}  // namespace

int RunCefSubprocess(HINSTANCE instance) {
  CefMainArgs main_args(instance);
  // 子进程需要 CefApp：渲染进程要靠 RenderProcessHandler 在
  // OnContextCreated 里注入 window.cefQuery 和页面脚本。
  CefRefPtr<RenderApp> app = new RenderApp();
  return CefExecuteProcess(main_args, app.get(), nullptr);
}

bool InitializeCef(HINSTANCE instance,
                   const CefHostConfig& config,
                   std::string* error) {
  if (g_initialized) {
    return true;
  }

  g_hide_scrollbars = config.hide_page_scrollbars;
  g_element_dragging = config.element_dragging_enabled;
  g_context_menus_disabled = config.context_menus_disabled;

  CefMainArgs main_args(instance);

  CefSettings settings;
  CefString(&settings.locale) = config.locale;
  CefString(&settings.accept_language_list) = config.locale;
  LogCef("CEF 界面语言: " + config.locale);
  settings.no_sandbox = config.no_sandbox;
  // 单线程消息循环：CEF 用我们自己的消息泵，窗口过程照常收消息。
  settings.multi_threaded_message_loop = false;
  // 由宿主驱动泵：Qt 的 app.exec() 已经是进程主循环，不能再让 CEF 自己
  // 跑 CefRunMessageLoop（那会抢走主循环，Qt 的事件就没人派发了）。
  // 驱动方式见 PumpCefMessageLoop()，这跟下面的 external_message_pump 无关：
  // 那个开关换的是泵本身，开着会让 idle work 永不执行（原因见
  // CefHostConfig 的字段说明），所以恒为关闭。
  settings.external_message_pump = config.external_message_pump;
  settings.windowless_rendering_enabled = false;
  settings.log_severity = HostLogEnabled() ? LOGSEVERITY_INFO : LOGSEVERITY_DISABLE;
  settings.persist_session_cookies = true;
  settings.remote_debugging_port = config.remote_debugging_port;
  g_debug_port = config.remote_debugging_port;
  // 内核窗口还没盖上来时露出来的底色，和外壳游戏区配色一致。
  settings.background_color = 0xFF0E0F11u;

  if (!config.cache_directory.empty()) {
    CefString(&settings.cache_path) = config.cache_directory;
    CefString(&settings.root_cache_path) = config.cache_directory;
    // 必须在 CefInitialize 之前：profile 一旦被打开，Sessions/ 里的文件
    // 就已经被 SessionService 读进内存了，再删也没用。
    PurgeSessionRestoreState(config.cache_directory);
  }
  if (!HostLogEnabled()) {
    // Chromium may initialize its log destination even at DISABLE severity.
    // Use the Windows null device so initialization cannot truncate a disk file.
    CefString(&settings.log_file) = L"NUL";
  } else if (!config.log_file.empty()) {
    CefString(&settings.log_file) = config.log_file;
  }

  g_app = new HostApp(config);
  if (!CefInitialize(main_args, settings, g_app.get(), nullptr)) {
    // CEF 的 cache_path 是独占的。最常见的情况不是文件缺失，而是上一个
    // Grancypher 还没退干净（CefShutdown 要几百毫秒），新进程抢不到目录。
    // 单实例守卫在 qt_main.cc 里已经挡了一层，这里负责把原因说清楚。
    std::string detail =
        "CefInitialize 失败。常见原因：\n"
        "  1. 另一个 Grancypher 进程还在退出，独占着 profile/cache 目录。"
        "等它完全关闭（约 1-2 秒）再启动；\n"
        "  2. cache 目录没有写权限，或被安全软件锁住；\n"
        "  3. libcef.dll / *.pak 等内核文件缺失或被拦截。";
    if (!config.log_file.empty()) {
      const std::string tail = ReadLogTail(config.log_file, 4096, 8);
      if (!tail.empty()) {
        detail += "\n\n内核日志末尾：\n" + tail;
        LogCef("CefInitialize 失败，内核日志末尾：\n" + tail);
      }
    }
    *error = detail;
    g_app = nullptr;
    return false;
  }

  g_initialized = true;
  g_default_frame_hook = ::SetWindowsHookExW(WH_CBT, HideDefaultChromeFrame,
      nullptr, ::GetCurrentThreadId());
  LogCef("CefInitialize 成功");
  LogCef(CefCrashReportingEnabled() ? "本地崩溃转储已启用" : "本地崩溃转储未启用");
  return true;
}

ShellWindowId CreateShellWindowBrowser(HWND parent,
                                       const RECT& bounds,
                                       const CefHostConfig& config,
                                       std::string* error) {
  if (!g_initialized) {
    *error = "CEF 尚未初始化";
    return 0;
  }
  if (parent == nullptr) {
    *error = "父窗口为空";
    return 0;
  }
  if (g_windows.size() >= static_cast<size_t>(kMaxShellWindows)) {
    *error = "同时打开的外壳窗口太多";
    return 0;
  }

  g_embed_mode = ReadEmbedMode();
  g_popup_mode = ReadPopupMode();

  const ShellWindowId window = g_next_window_id++;
  WindowState state;
  state.id = window;
  // 找一个没被别的窗口占用的缓存槽位。
  for (int slot = 0; slot < kMaxShellWindows; ++slot) {
    bool used = false;
    for (const auto& entry : g_windows) {
      if (entry.second.slot == slot) {
        used = true;
        break;
      }
    }
    if (!used) {
      state.slot = slot;
      break;
    }
  }
  // 第一个窗口建出来之前注册的回调（见 SetBrowserStateCallback 的注释）。
  state.browser_state = g_default_browser_state;
  state.secondary_browser_state = g_default_secondary_browser_state;
  state.primary_closed = g_default_primary_closed;
  state.secondary_closed = g_default_secondary_closed;
  state.identity_dialog_changed = g_default_identity_dialog_changed;
  state.game_focus = g_default_game_focus;
  g_windows.emplace(window, std::move(state));
  g_active_window = window;

  WindowScope scope(window);
  g_browser_bounds = bounds;
  g_parent = parent;

  const float scale = WindowScale(parent);
  const float safe_scale = scale > 0.01f ? scale : 1.0f;
  const int width_dip = static_cast<int>(
      (bounds.right - bounds.left) / safe_scale + 0.5f);
  const int height_dip = static_cast<int>(
      (bounds.bottom - bounds.top) / safe_scale + 0.5f);

  CefWindowInfo window_info;
  switch (g_embed_mode) {
    case EmbedMode::kAlloy:
      // 合金风格：干净的子窗口嵌入，但 chrome.* API 覆盖面不如 chrome
      // 风格（chrome.debugger / chrome.sidePanel 之类）。诊断对比用。
      window_info.runtime_style = CEF_RUNTIME_STYLE_ALLOY;
      window_info.SetAsChild(
          parent, CefRect(0, 0, width_dip > 0 ? width_dip : 1,
                          height_dip > 0 ? height_dip : 1));
      break;

    case EmbedMode::kChild:
      // Chrome 风格 + 子窗口：默认。内核窗口直接是外壳的子窗口，
      // 内容区 inset = 0，chrome.* 覆盖面最全。
      window_info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
      window_info.SetAsChild(
          parent, CefRect(0, 0, width_dip > 0 ? width_dip : 1,
                          height_dip > 0 ? height_dip : 1));
      break;

    case EmbedMode::kReparent:
    default:
      // Chrome 风格 + 普通顶层窗口，建好之后由外壳自己 SetParent 收养。
      // 诊断对比用——SetAsChild 已经够干净，没必要走这条。
      window_info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
      window_info.ex_style = 0;
      window_info.style =
          WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN | WS_CLIPSIBLINGS;
      window_info.parent_window = nullptr;
      window_info.bounds =
          CefRect(0, 0, width_dip > 0 ? width_dip : 1,
                  height_dip > 0 ? height_dip : 1);
      break;
  }

  LogCef("嵌入模式=" + std::to_string(static_cast<int>(g_embed_mode)) +
          " dip=" + std::to_string(width_dip) + "x" +
          std::to_string(height_dip));

  CefBrowserSettings browser_settings;
  // 游戏页面要跑 WebGL / 音频，默认值就够，这里只显式关掉不需要的。
  browser_settings.background_color = 0xFF0E0F11u;

  // 渲染进程拿不到宿主的 AppSettings，配置只能从这里过去。
  // 键名在 RenderApp::OnBrowserCreated 里读，两边必须一致。
  CefRefPtr<CefDictionaryValue> extra_info = CefDictionaryValue::Create();
  extra_info->SetBool("shell_page_scripts", true);
  extra_info->SetBool("auto_crop", config.auto_crop_game_content);
  extra_info->SetInt("game_fit_mode", static_cast<int>(g_game_fit_mode));
  extra_info->SetBool("dark_scrollbars", g_dark_scrollbars);
  extra_info->SetBool("hide_scrollbars", g_hide_scrollbars);
  extra_info->SetBool("element_dragging", g_element_dragging);
  extra_info->SetBool("context_menus_disabled", g_context_menus_disabled);

  CefRefPtr<HostClient> client = new HostClient(window, false, config.home_url);
  if (!CefBrowserHost::CreateBrowser(window_info, client, config.home_url,
                                     browser_settings, extra_info, nullptr)) {
    g_windows.erase(window);
    if (g_active_window == window) {
      g_active_window = g_windows.empty() ? 0 : g_windows.begin()->first;
    }
    *error = "CreateBrowser 返回失败";
    return 0;
  }

  LogCef("CreateBrowser 已调用: " + config.home_url +
          "（窗口 " + std::to_string(window) + "）");
  return window;
}

bool CreateCefBrowser(HWND parent,
                      const RECT& bounds,
                      const CefHostConfig& config,
                      std::string* error) {
  return CreateShellWindowBrowser(parent, bounds, config, error) != 0;
}

bool CreateShellWindowSecondary(ShellWindowId window,
                                HWND parent,
                                const RECT& bounds,
                                const CefHostConfig& config,
                                std::string* error) {
  const ShellWindowId target = ResolveWindow(window);
  if (!g_initialized) {
    *error = "CEF 尚未初始化";
    return false;
  }
  if (target == 0) {
    *error = "窗口不存在";
    return false;
  }
  if (parent == nullptr) {
    *error = "父窗口为空";
    return false;
  }

  WindowScope scope(target);
  if (g_secondary_browser) {
    *error = "副窗格已经存在";
    return false;
  }

  g_secondary_parent = parent;
  g_secondary_bounds = bounds;

  // 和主窗格同一个嵌法（Chrome + SetAsChild）。嵌入模式的环境变量只影响
  // 主窗格的诊断对比，副窗格固定用默认模式。
  const float scale = WindowScale(parent);
  const float safe_scale = scale > 0.01f ? scale : 1.0f;
  const int width_dip = static_cast<int>(
      (bounds.right - bounds.left) / safe_scale + 0.5f);
  const int height_dip = static_cast<int>(
      (bounds.bottom - bounds.top) / safe_scale + 0.5f);

  CefWindowInfo window_info;
  window_info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
  window_info.SetAsChild(parent, CefRect(0, 0, width_dip > 0 ? width_dip : 1,
                                         height_dip > 0 ? height_dip : 1));

  CefBrowserSettings browser_settings;
  browser_settings.background_color = 0xFF0E0F11u;

  CefRefPtr<CefDictionaryValue> extra_info = CefDictionaryValue::Create();
  extra_info->SetBool("shell_page_scripts", true);
  extra_info->SetBool("auto_crop", config.auto_crop_game_content);
  extra_info->SetInt("game_fit_mode", static_cast<int>(g_game_fit_mode));
  extra_info->SetBool("dark_scrollbars", g_dark_scrollbars);
  extra_info->SetBool("hide_scrollbars", g_hide_scrollbars);
  extra_info->SetBool("element_dragging", g_element_dragging);
  extra_info->SetBool("context_menus_disabled", g_context_menus_disabled);
  CefRefPtr<HostClient> client = new HostClient(target, /*secondary=*/true, config.home_url);
  if (!CefBrowserHost::CreateBrowser(window_info, client, config.home_url,
                                     browser_settings, extra_info, nullptr)) {
    *error = "副窗格 CreateBrowser 返回失败";
    g_secondary_parent = nullptr;
    g_secondary_bounds = {0, 0, 0, 0};
    return false;
  }

  LogCef("副窗格 CreateBrowser 已调用: " + config.home_url);
  return true;
}

bool CreateSecondaryGameBrowser(HWND parent,
                                const RECT& bounds,
                                const CefHostConfig& config,
                                std::string* error) {
  return CreateShellWindowSecondary(ResolveWindow(0), parent, bounds, config,
                                    error);
}

void ResizeShellWindowSecondary(ShellWindowId window, const RECT& bounds) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return;
  }
  WindowScope scope(target);
  g_secondary_bounds = bounds;
  if (g_secondary_window == nullptr) {
    return;
  }
  if (!ChildBoundsMatch(g_secondary_window, bounds))
    ::SetWindowPos(g_secondary_window, nullptr, bounds.left, bounds.top,
                 bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  if (HWND surface = ::FindWindowExW(g_secondary_parent, nullptr, L"GrancypherStartupSurface", nullptr))
    ::SetWindowPos(surface, HWND_TOP, bounds.left, bounds.top,
                   bounds.right - bounds.left, bounds.bottom - bounds.top, SWP_NOACTIVATE);
}

void ResizeSecondaryGameBrowser(const RECT& bounds) {
  ResizeShellWindowSecondary(ResolveWindow(0), bounds);
}

void CloseShellWindowSecondary(ShellWindowId window) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return;
  }
  WindowScope scope(target);
  g_promote_secondary_on_primary_close = false;
  if (!g_secondary_browser) {
    g_secondary_parent = nullptr;
    g_secondary_bounds = {0, 0, 0, 0};
    return;
  }
  LogCef("请求关闭副窗格（窗口 " + std::to_string(target) + "）");
  g_secondary_browser->GetHost()->CloseBrowser(true);
}

void CloseSecondaryGameBrowser() { CloseShellWindowSecondary(ResolveWindow(0)); }

bool ShellWindowHasSecondary(ShellWindowId window) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return false;
  }
  WindowScope scope(target);
  return g_secondary_browser != nullptr;
}

bool HasSecondaryGameBrowser() { return ShellWindowHasSecondary(ResolveWindow(0)); }

CefRefPtr<CefBrowser> SecondaryGameBrowser() {
  WindowScope scope(ResolveWindow(0));
  return g_secondary_browser;
}

void SetSecondaryClosedCallback(std::function<void()> callback) {
  if (g_windows.empty()) {
    g_default_secondary_closed = callback;
    return;
  }
  WindowScope scope(ResolveWindow(0));
  g_secondary_closed = std::move(callback);
}

void SetPrimaryClosedCallback(std::function<void()> callback) {
  if (g_windows.empty()) {
    g_default_primary_closed = callback;
    return;
  }
  WindowScope scope(ResolveWindow(0));
  g_primary_closed = std::move(callback);
}

void SetShellWindowActivePane(ShellWindowId window, int pane) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return;
  }
  WindowScope scope(target);
  g_active_pane = (pane == 1 && g_secondary_browser) ? 1 : 0;
}

void SetActiveGamePane(int pane) {
  SetShellWindowActivePane(ResolveWindow(0), pane);
}

int ActiveGamePane() {
  WindowScope scope(ResolveWindow(0));
  return g_active_pane;
}

CefRefPtr<CefBrowser> ActiveGameBrowser() {
  WindowScope scope(ResolveWindow(0));
  if (g_active_pane == 1 && g_secondary_browser) {
    return g_secondary_browser;
  }
  return g_browser;
}

void SetSecondaryBrowserStateCallback(
    std::function<void(const BrowserState&)> callback) {
  if (g_windows.empty()) {
    g_default_secondary_browser_state = callback;
    return;
  }
  WindowScope scope(ResolveWindow(0));
  g_secondary_browser_state = std::move(callback);
}

void ClosePrimaryShellWindowAndPromoteSecondary(ShellWindowId window) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return;
  }
  WindowScope scope(target);
  if (!g_browser || !g_secondary_browser) {
    LogCef("关闭主窗格失败：主窗格或副窗格不存在");
    return;
  }
  g_promote_secondary_on_primary_close = true;
  LogCef("请求关闭主窗格（副窗格将提升为主窗格）");
  g_browser->GetHost()->CloseBrowser(true);
}

void ClosePrimaryGameBrowserAndPromoteSecondary() {
  ClosePrimaryShellWindowAndPromoteSecondary(ResolveWindow(0));
}

bool SetGameAudioMuted(bool muted) {
  g_audio_muted = muted;
  if (g_windows.empty()) {
    LogCef(std::string("游戏窗口静音已记录：") + (muted ? "开" : "关") +
           "（browser 还没建，建好后应用）");
    return muted;
  }
  // 静音是进程级设置：所有窗口、每个窗口的两个窗格一起改。
  bool got_host = false;
  bool actual = muted;
  for (auto& entry : g_windows) {
    WindowScope scope(entry.first);
    for (const auto& browser : {g_browser, g_secondary_browser}) {
      if (!browser || !browser->GetHost()) {
        continue;
      }
      browser->GetHost()->SetAudioMuted(muted);
      if (!got_host) {
        got_host = true;
        // 读回来记录，避免「调了 API 但没生效」时日志还报成功。
        actual = browser->GetHost()->IsAudioMuted();
      }
    }
  }
  if (!got_host) {
    // 窗口已登记但 browser 还没建好：期望值已经记住，OnAfterCreated 会补。
    LogCef(std::string("游戏窗口静音已记录：") + (muted ? "开" : "关") +
           "（browser 还没建，建好后应用）");
    return muted;
  }
  LogCef(std::string("游戏窗口静音：") + (muted ? "开" : "关") +
         "（IsAudioMuted=" + (actual ? "1" : "0") + "）");
  return actual;
}

bool IsGameAudioMuted() {
  for (auto& entry : g_windows) {
    WindowScope scope(entry.first);
    if (g_browser && g_browser->GetHost()) {
      return g_browser->GetHost()->IsAudioMuted();
    }
  }
  return g_audio_muted;
}

void SetBrowserStateCallback(std::function<void(const BrowserState&)> callback) {
  if (g_windows.empty()) {
    g_default_browser_state = callback;
    return;
  }
  WindowScope scope(ResolveWindow(0));
  g_browser_state = std::move(callback);
}

namespace {

bool StartsWithNoCase(const std::string& text, const char* prefix) {
  const size_t length = std::strlen(prefix);
  if (text.size() < length) {
    return false;
  }
  for (size_t index = 0; index < length; ++index) {
    if (std::tolower(static_cast<unsigned char>(text[index])) !=
        std::tolower(static_cast<unsigned char>(prefix[index]))) {
      return false;
    }
  }
  return true;
}

std::string PercentEncode(const std::string& text) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(text.size() * 3);
  for (const unsigned char c : text) {
    if (std::isalnum(c) != 0 || c == '-' || c == '_' || c == '.' || c == '~') {
      out += static_cast<char>(c);
    } else if (c == ' ') {
      out += '+';
    } else {
      out += '%';
      out += kHex[c >> 4];
      out += kHex[c & 0x0F];
    }
  }
  return out;
}

}  // namespace

std::string NormalizeUserUrl(const std::string& text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
    --end;
  }
  const std::string trimmed = text.substr(begin, end - begin);
  if (trimmed.empty()) {
    return std::string();
  }

  // 已知 scheme 原样放行。**不能只判「冒号前面像不像 scheme」**：
  // `127.0.0.1:8899` 也符合那个形状，会被当成 scheme=127.0.0.1 直接丢给
  // 内核，结果是导航失败。所以这里列白名单。
  static const char* const kSchemes[] = {
      "http://", "https://", "file://", "about:", "data:",
      "chrome://", "chrome-extension://", "view-source:", "mailto:"};
  for (const char* scheme : kSchemes) {
    if (StartsWithNoCase(trimmed, scheme)) {
      return trimmed;
    }
  }

  const bool has_space = trimmed.find(' ') != std::string::npos;
  const bool looks_like_host =
      !has_space &&
      (trimmed.find('.') != std::string::npos ||
       StartsWithNoCase(trimmed, "localhost"));
  if (looks_like_host) {
    return "https://" + trimmed;
  }
  return "https://www.bing.com/search?q=" + PercentEncode(trimmed);
}

bool NavigateTo(const std::string& url) {
  const std::string target = NormalizeUserUrl(url);
  if (target.empty()) {
    return false;
  }
  // 地址栏 / 书签导航作用于**活动窗口的活动窗格**（旧版 ActiveBrowser
  // 语义）。CDP、扩展加载、页面测量这些全局能力仍然只认主窗格。
  WindowScope scope(ResolveWindow(0));
  CefRefPtr<CefBrowser> browser = g_active_pane == 1 && g_secondary_browser
                                      ? g_secondary_browser
                                      : g_browser;
  if (!browser || !browser->GetMainFrame()) {
    LogCef("导航失败：browser 还没建好");
    return false;
  }
  LogCef("导航到 " + target);
  browser->GetMainFrame()->LoadURL(target);
  return true;
}

HWND CefBrowserWindow() {
  WindowScope scope(ResolveWindow(0));
  return g_browser_window;
}

CefRefPtr<CefBrowser> CurrentBrowser() {
  WindowScope scope(ResolveWindow(0));
  return g_browser;
}

CefRefPtr<CefBrowser> ShellWindowBrowser(ShellWindowId window) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return nullptr;
  }
  return g_windows[target].browser;
}

CefRefPtr<CefBrowser> ShellWindowGameBrowser(ShellWindowId window) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return nullptr;
  }
  WindowScope scope(target);
  if (g_active_pane == 1 && g_secondary_browser) {
    return g_secondary_browser;
  }
  return g_browser;
}

bool ToggleShellWindowDevTools(ShellWindowId window) {
  CefRefPtr<CefBrowser> browser = ShellWindowGameBrowser(window);
  if (browser == nullptr || !browser->GetHost()) {
    LogCef("开发者工具：没有活动浏览器");
    return false;
  }
  if (browser->GetHost()->HasDevTools()) {
    browser->GetHost()->CloseDevTools();
    LogCef("开发者工具：已关闭 id=" + std::to_string(browser->GetIdentifier()));
    return false;
  }
  // windowInfo / client / settings 全留空：让内核自己建一个顶层 DevTools
  // 窗口。和旧版 WebView2 的 OpenDevToolsWindow 一样是独立窗口，不进外壳
  // 的客户区，也就不会被外壳的换装、透明度、材质那一套装一遍。
  // 建窗口这段要对外壳的默认弹窗帧屏蔽器报个到，否则那个窗口会被当成网页
  // 弹窗藏起来（见 g_devtools_frame_pending）。
  g_devtools_frame_pending = true;
  browser->GetHost()->ShowDevTools(CefWindowInfo(), nullptr,
                                   CefBrowserSettings(), CefPoint());
  g_devtools_frame_pending = false;
  const bool opened = browser->GetHost()->HasDevTools();
  LogCef(std::string("开发者工具：") + (opened ? "已打开" : "未打开") +
         " id=" + std::to_string(browser->GetIdentifier()));
  return opened;
}

// 后退/前进走 renderer 的 history.go()，不走内核的 CefBrowser::GoBack()。
// 实测这份 CEF 156 上 GoBack 是空转：CanGoBack 返回 true，GoBack 调完既不
// 开始加载也不提交（同步调、放进 TID_UI 任务再调都一样，日志见
// harness/tools/probe_back_history.py 那条探针），而浏览器进程那边的会话
// 历史本身是好的——CDP 的 Page.navigateToHistoryEntry 能走。history.go(-1)
// 由 renderer 发起、浏览器进程提交，走的是同一条历史，前进栈不会被截断
// （换成按条目 URL 重新 LoadURL 就会：那会丢掉后面的条目）。
// 方向先问 CanGoBack / CanGoForward，免得在栈底还多提交一次导航。
bool ShellNavigateHistory(ShellWindowId window, int offset) {
  CefRefPtr<CefBrowser> browser = ShellWindowGameBrowser(window);
  if (browser == nullptr || offset == 0) {
    return false;
  }
  if (offset < 0 ? !browser->CanGoBack() : !browser->CanGoForward()) {
    return false;
  }
  browser->GetMainFrame()->ExecuteJavaScript(
      "history.go(" + std::to_string(offset) + ")", "about:blank", 0);
  return true;
}

HWND ShellWindowHandle(ShellWindowId window) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return nullptr;
  }
  return g_windows[target].window;
}

DevToolsChannel* CdpChannel() {
  WindowScope scope(ResolveWindow(0));
  return g_channel.get();
}

int BrowserDebugPort() { return g_debug_port; }

PageBridge* PageChannel() {
  WindowScope scope(ResolveWindow(0));
  return g_page_bridge.get();
}

void RequestShellWindowGameFit(ShellWindowId window, bool force,
                               bool from_window_drag) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return;
  }
  WindowScope scope(target);
  // 双视图要两栏都重量一遍：旧版在自动适配前会重新测量所有可见窗格，
  // 避免把一栏的新结果和另一栏的旧视口拼在一起。
  if (g_page_bridge) {
    g_page_bridge->RequestFit(force, from_window_drag);
  }
  if (g_secondary_bridge) {
    g_secondary_bridge->RequestFit(force, from_window_drag);
  }
}

void RequestGameFit(bool force) { RequestShellWindowGameFit(ResolveWindow(0), force); }

void SetMainFrameLoadedCallback(std::function<void()> callback) {
  g_main_frame_loaded = std::move(callback);
}

void SetKeyboardShortcutHandler(
    std::function<bool(const std::string& gesture)> handler) {
  g_keyboard_shortcut = std::move(handler);
}

void SetGameFocusCallback(std::function<void(int pane)> callback) {
  if (g_windows.empty()) {
    g_default_game_focus = callback;
    return;
  }
  WindowScope scope(ResolveWindow(0));
  g_game_focus = std::move(callback);
}

void SetIdentityDialogCallback(
    std::function<void(int pane, bool visible)> callback) {
  if (g_windows.empty()) {
    g_default_identity_dialog_changed = callback;
    return;
  }
  WindowScope scope(ResolveWindow(0));
  g_identity_dialog_changed = std::move(callback);
}

void ApplyShellWindowIdentityDialogGuard(ShellWindowId window, bool active,
                                         std::function<void()> done) {
  const ShellWindowId target = ResolveWindow(window);
  // 逻辑和 page_script.cc 里装的那个守卫一致：窗口一收一放期间吞掉 resize，
  // 关闭后再多吞 1200ms，把恢复原尺寸那次也吃掉。
  const std::string script =
      "(() => { const guard = window.__grancypherIdentityResizeGuard;"
      " if (!guard) return false; guard.active = " +
      std::string(active ? "true" : "false") +
      "; guard.until = performance.now() + 1200; return true; })()";

  if (target == 0) {
    if (done) {
      done();
    }
    return;
  }
  WindowScope scope(target);
  // 分屏时两侧页面都会因为窗口变宽而收到 resize，两个都要压。
  int targets = 0;
  for (DevToolsChannel* channel : {g_channel.get(), g_secondary_channel.get()}) {
    if (channel != nullptr && channel->attached()) {
      ++targets;
    }
  }
  // 回调可能在 Send 里同步触发（方法名不存在时），所以计数先就位。
  auto remaining = std::make_shared<int>(targets);
  auto finish = [remaining, done]() {
    if (--*remaining == 0 && done) {
      done();
    }
  };

  for (DevToolsChannel* channel : {g_channel.get(), g_secondary_channel.get()}) {
    if (channel == nullptr || !channel->attached()) {
      continue;
    }
    CefRefPtr<CefDictionaryValue> params = CefDictionaryValue::Create();
    params->SetString("expression", script);
    params->SetBool("returnByValue", true);
    if (channel->Send("Runtime.evaluate", params,
                      [finish](bool, const std::string&) { finish(); }) == 0) {
      // Send 失败不会回调，自己补一次，否则 done 永远等不到。
      finish();
    }
  }
  if (targets == 0 && done) {
    done();
  }
}

void ApplyIdentityDialogResizeGuard(bool active, std::function<void()> done) {
  ApplyShellWindowIdentityDialogGuard(ResolveWindow(0), active, std::move(done));
}

namespace {

// 对每个窗口的两个游戏 browser 执行一遍。|fn| 收到 browser 引用。
template <typename Fn>
void ForEachGameBrowser(Fn fn) {
  for (auto& entry : g_windows) {
    WindowScope scope(entry.first);
    fn(g_browser);
    fn(g_secondary_browser);
  }
}

}  // namespace

void SetGameScrollbarTheme(bool dark) {
  g_dark_scrollbars = dark;
  ForEachGameBrowser([dark](const CefRefPtr<CefBrowser>& browser) {
    if (!browser || !browser->GetMainFrame()) {
      return;
    }
    auto frame = browser->GetMainFrame();
    if (IsShellPageFrame(frame)) {
      frame->ExecuteJavaScript(BuildScrollbarStyleScript(dark), frame->GetURL(),
                               0);
    }
  });
}

namespace {

void ApplyBrowserPageFlag(CefRefPtr<CefBrowser> browser,
                          const char* message_name, bool enabled,
                          const std::string& script) {
  if (!browser) return;
  std::vector<CefString> identifiers;
  browser->GetFrameIdentifiers(identifiers);
  for (const auto& identifier : identifiers) {
    auto frame = browser->GetFrameByIdentifier(identifier);
    if (!IsShellPageFrame(frame)) continue;
    auto message = CefProcessMessage::Create(message_name);
    message->GetArgumentList()->SetBool(0, enabled);
    frame->SendProcessMessage(PID_RENDERER, message);
    frame->ExecuteJavaScript(script, frame->GetURL(), 0);
  }
}

void ApplyBrowserScrollbars(CefRefPtr<CefBrowser> browser,
                            CefRefPtr<DevToolsChannel> channel, bool hidden) {
  if (!browser) return;
  ApplyBrowserPageFlag(browser, "Grancypher.ScrollbarsHidden", hidden,
                       BuildScrollbarVisibilityScript(hidden));
  if (!channel) return;
  auto params = CefDictionaryValue::Create();
  params->SetBool("hidden", hidden);
  channel->Send("Emulation.setScrollbarsHidden", params,
                [hidden](bool ok, const std::string& json) {
    if (!ok) {
      LogCef(std::string("设置滚动条可见性失败: ") + json);
    } else {
      LogCef(hidden ? "已隐藏页面滚动条" : "已显示页面滚动条");
    }
  });
}

}  // namespace

void SetScrollbarsHidden(bool hidden) {
  // Explicit settings changes still update all windows. Browser creation and
  // navigation use ApplyBrowserScrollbars for just the browser being loaded.
  g_hide_scrollbars = hidden;
  ForEachGameBrowser([hidden](const CefRefPtr<CefBrowser>& browser) {
    ApplyBrowserScrollbars(browser, browser == g_browser ? g_channel : g_secondary_channel,
                           hidden);
  });
}

namespace {

// 把同一个页面开关推给所有窗口的所有框架：渲染进程记住它供下次导航使用，
// 当前页面立刻执行注入脚本。
void BroadcastPageFlag(const char* message_name, bool enabled,
                       const std::string& script) {
  ForEachGameBrowser([message_name, enabled, &script](
                         const CefRefPtr<CefBrowser>& browser) {
    ApplyBrowserPageFlag(browser, message_name, enabled, script);
  });
}

}  // namespace

void SetElementDraggingEnabled(bool enabled) {
  // 和滚动条一样：browser 创建前先记住期望值，之后每次导航都会重新应用。
  g_element_dragging = enabled;
  BroadcastPageFlag("Grancypher.ElementDragging", enabled,
                    BuildElementDraggingScript(enabled));
}

void SetContextMenusDisabled(bool disabled) {
  g_context_menus_disabled = disabled;
  BroadcastPageFlag("Grancypher.ContextMenus", disabled,
                    BuildContextMenuScript(disabled));
}

bool SetGameFitMode(GameFitMode mode) {
  if (g_game_fit_mode == mode) return false;
  g_game_fit_mode = mode;
  ForEachGameBrowser([](const CefRefPtr<CefBrowser>& browser) {
    if (browser) ApplyGameFitMode(browser->GetMainFrame());
  });
  return true;
}

void ResizeShellWindowBrowser(ShellWindowId window, const RECT& bounds) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return;
  }
  WindowScope scope(target);
  g_browser_bounds = bounds;
  if (g_browser_window == nullptr) {
    return;
  }
  if (!ChildBoundsMatch(g_browser_window, bounds))
    ::SetWindowPos(g_browser_window, nullptr, bounds.left, bounds.top,
                 bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
  if (HWND surface = ::FindWindowExW(g_parent, nullptr, L"GrancypherStartupSurface", nullptr))
    ::SetWindowPos(surface, HWND_TOP, bounds.left, bounds.top,
                   bounds.right - bounds.left, bounds.bottom - bounds.top, SWP_NOACTIVATE);
}

void ResizeCefBrowser(const RECT& bounds) {
  ResizeShellWindowBrowser(ResolveWindow(0), bounds);
}

// ===========================================================================
// 多外壳窗口：注册、激活、关闭
// ===========================================================================

void ActivateShellWindow(ShellWindowId window) {
  if (window == 0) {
    // 0 表示「没有指定窗口」：落回第一个窗口，避免活动窗口悬在一个已经
    // 不存在的 id 上。
    g_active_window = g_windows.empty() ? 0 : g_windows.begin()->first;
    return;
  }
  if (g_windows.find(window) == g_windows.end()) {
    return;
  }
  g_active_window = window;
}

ShellWindowId ActiveShellWindow() { return ResolveWindow(0); }

bool IsShellWindowOpen(ShellWindowId window) {
  if (window == 0) {
    return false;
  }
  return g_windows.find(window) != g_windows.end();
}

void SetShellWindowCallbacks(ShellWindowId window,
                             ShellWindowCallbacks callbacks) {
  const ShellWindowId target = window != 0 ? window : ResolveWindow(0);
  if (target == 0) {
    // 还没有窗口：记为默认，新窗口创建时继承（和 SetBrowserStateCallback
    // 的既有语义一致，外壳在 CreateCefBrowser 之前就会注册回调）。
    g_default_browser_state = callbacks.primary_state;
    g_default_secondary_browser_state = callbacks.secondary_state;
    g_default_primary_closed = callbacks.primary_closed;
    g_default_secondary_closed = callbacks.secondary_closed;
    g_default_identity_dialog_changed = callbacks.identity_dialog;
    g_default_game_focus = callbacks.game_focus;
    return;
  }
  const auto it = g_windows.find(target);
  if (it == g_windows.end()) {
    return;
  }
  it->second.browser_state = std::move(callbacks.primary_state);
  it->second.secondary_browser_state = std::move(callbacks.secondary_state);
  it->second.primary_closed = std::move(callbacks.primary_closed);
  it->second.secondary_closed = std::move(callbacks.secondary_closed);
  it->second.identity_dialog_changed = std::move(callbacks.identity_dialog);
  it->second.game_focus = std::move(callbacks.game_focus);
  // 已经换进全局的那一份也要同步：后续回调直接读全局，不查注册表。
  if (g_installed_window == target) {
    g_browser_state = it->second.browser_state;
    g_secondary_browser_state = it->second.secondary_browser_state;
    g_primary_closed = it->second.primary_closed;
    g_secondary_closed = it->second.secondary_closed;
    g_identity_dialog_changed = it->second.identity_dialog_changed;
    g_game_focus = it->second.game_focus;
  }
}

void CloseShellWindow(ShellWindowId window) {
  const ShellWindowId target = ResolveWindow(window);
  if (target == 0) {
    return;
  }
  const auto it = g_windows.find(target);
  if (it == g_windows.end() || it->second.close_requested) {
    return;
  }
  it->second.close_requested = true;

  // 弹窗是独立 browser，不会跟着 opener 一起销毁，先按所属窗口关掉。
  ClosePopupsForWindow(target);

  {
    WindowScope scope(target);
    g_promote_secondary_on_primary_close = false;
    if (g_secondary_browser) {
      LogCef("请求关闭外壳窗口（先关副窗格，窗口 " +
              std::to_string(target) + "）");
      g_secondary_browser->GetHost()->CloseBrowser(true);
      return;
    }
    if (!g_browser) {
      // 两个窗格都不在了：这正是 FinishWindowRemoval 该收尾的时机。
      FinishWindowRemoval(target);
      return;
    }
    LogCef("请求关闭外壳窗口（窗口 " + std::to_string(target) + "）");
    // force_close = true：不等网页的 beforeunload。销毁完成会触发
    // primary_closed。
    g_browser->GetHost()->CloseBrowser(true);
  }
}

// ===========================================================================
// 辅助浏览器：扩展的 popup / 侧边栏
// ===========================================================================
//
// 为什么需要它，见头文件里那段注释（一句话：CEF 没有浏览器 UI，
// `openPopup()` / `sidePanel.open()` 返回成功但什么都不画）。
//
// 实现上刻意**不复用 HostClient**：HostClient 的 OnAfterCreated 会无条件
// 接管 `g_browser` / `g_browser_window`，还会去挂 CDP 通道和页面消息桥、
// 重新对齐游戏区几何、触发「主框架加载完成」——每一条对辅助浏览器都是错的。
// 单独一个最小 client 只做两件事：建好后按物理像素摆位置、销毁时通知外壳。
namespace {

// 槽位 id → 浏览器。用自增计数器而不是 browser id：CreateBrowser 是异步的，
// 调用方需要**立刻**拿到一个 id 才能在回调里对应上。
std::map<AuxBrowserId, CefRefPtr<CefBrowser>>& AuxBrowsers() {
  static std::map<AuxBrowserId, CefRefPtr<CefBrowser>> browsers;
  return browsers;
}

std::set<AuxBrowserId>& ClosingAuxBrowsers() {
  static std::set<AuxBrowserId> browsers;
  return browsers;
}

std::map<AuxBrowserId, std::string>& AuxStyleScripts() {
  static std::map<AuxBrowserId, std::string> scripts;
  return scripts;
}
std::map<AuxBrowserId, std::function<void(const std::string&)>>& AuxConsoleHandlers() {
  static std::map<AuxBrowserId, std::function<void(const std::string&)>> handlers;
  return handlers;
}
AuxBrowserId g_next_aux_id = 1;

// 扩展页面里的 `window.close()` 在 CEF 里不一定会真的关掉浏览器窗口——
// 页面不是脚本打开的，Chrome 会拒绝。所以在文档创建时把 close 包一层：
// 先往控制台打一个哨兵，AuxClient 收到哨兵就主动关浏览器；原函数仍照常
// 调用（在能关的时候关得更快）。扩展页的控制台消息也一并写进宿主日志，
// 排查扩展问题时不用另开 devtools。
constexpr char kAuxCloseSentinel[] = "__grancypher_aux_close__";

constexpr char kAuxHookScript[] = R"js(
(() => {
  if (globalThis.__grancypherAuxHooked) return;
  globalThis.__grancypherAuxHooked = true;
  const original =
      typeof window.close === 'function' ? window.close.bind(window) : null;
  document.addEventListener('keydown', e => {
    if (e.key === 'Escape') { e.preventDefault(); window.close(); }
  });
  window.close = function() {
    try { console.log('__grancypher_aux_close__'); } catch (e) {}
    try { if (original) original(); } catch (e) {}
  };
})();
)js";

// 界面页「开始加载」的订阅者（外壳的扩展宿主）。进程级一份：它只往队列里递
// 一条请求，不碰任何窗口状态，多窗口共用没有歧义。
std::function<void(const std::string& ui_page_url,
                   const std::string& current_page_url)> g_ext_ui_loading;

class AuxClient : public PopupClient {
 public:
  AuxClient(AuxBrowserId id, RECT bounds, std::function<void()> on_closed,
            bool take_focus, std::function<void(int, int)> on_resize,
            std::function<void()> on_ready, bool extension_ui,
            std::string url)
      : PopupClient(0, 0, nullptr), id_(id),
        bounds_(bounds),
        on_closed_(std::move(on_closed)),
        take_focus_(take_focus), on_resize_(std::move(on_resize)), on_ready_(std::move(on_ready)),
        extension_ui_(extension_ui), url_(std::move(url)) {}

  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefLoadHandler> GetLoadHandler() override { return this; }
  CefRefPtr<CefDisplayHandler> GetDisplayHandler() override { return this; }

  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override {
    const bool cancelled = AuxBrowsers().find(id_) == AuxBrowsers().end();
    AuxBrowsers()[id_] = browser;
    if (cancelled) {
      browser->GetHost()->CloseBrowser(true);
      return;
    }
    const CefWindowHandle handle = browser->GetHost()->GetWindowHandle();
    // SetAsChild 给的 bounds 是 DIP，CEF 会按 DPI 放大；这里再按外壳算好的
    // 物理像素矩形对齐一次，和主 browser 同一套做法。
    if (handle != nullptr) {
      ::SetWindowPos(handle, HWND_TOP, bounds_.left, bounds_.top,
                     bounds_.right - bounds_.left,
                     bounds_.bottom - bounds_.top, SWP_NOACTIVATE);
    }
    // popup 必须**主动**要焦点：焦点留在主浏览器时，点游戏区不会产生焦点
    // 变化，主浏览器就不会发 OnGotFocus，外壳也就收不到「点别处」的信号。
    if (take_focus_) {
      browser->GetHost()->SetAutoResizeEnabled(true, CefSize(25, 25), CefSize(800, 600));
    }
    LogCef("辅助浏览器已创建 slot=" + std::to_string(id_) + " id=" +
            std::to_string(browser->GetIdentifier()));
  }

  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override {
    LogCef("辅助浏览器已关闭 slot=" + std::to_string(id_));
    ClosingAuxBrowsers().erase(id_);
    AuxBrowsers().erase(id_);
    AuxStyleScripts().erase(id_);
    AuxConsoleHandlers().erase(id_);
    // 回调可能删掉持有本对象的 Qt 控件，所以先挪出来再调。
    if (on_closed_) {
      auto callback = on_closed_;
      on_closed_ = nullptr;
      callback();
    }
  }

  void OnLoadStart(CefRefPtr<CefBrowser>,
                   CefRefPtr<CefFrame> frame,
                   cef_transition_type_t) override {
    // 界面页每开始加载一次就递一条给宿主，让它赶在这个页面把扩展后台叫醒之前
    // 把「当前页面」垫片投进去。为什么挂在这儿而不是「打开界面页」：重载不重建
    // browser，那一次照样会把后台重新叫醒一遍，而外壳这边没有任何「打开」动作
    // 发生。完整原因见 cef_host.h 的 SetExtensionUiPageLoadingHandler。
    //
    // URL 用创建时那一份：OnLoadStart 这一拍框架自己的 URL 还没更新（重载时是
    // 同一个地址；页内导航时宿主也只拿它取扩展 id，两者都够用）。
    if (!extension_ui_ || !frame || !frame->IsMain() || !g_ext_ui_loading ||
        url_.empty()) {
      return;
    }
    const CefRefPtr<CefBrowser> game = ActiveGameBrowser();
    const CefRefPtr<CefFrame> game_frame =
        game ? game->GetMainFrame() : nullptr;
    g_ext_ui_loading(url_, game_frame ? game_frame->GetURL().ToString()
                                      : std::string());
  }

  void OnLoadEnd(CefRefPtr<CefBrowser> browser,
                 CefRefPtr<CefFrame> frame,
                 int httpStatusCode) override {
    PopupClient::OnLoadEnd(browser, frame, httpStatusCode);
    // 只挂主框架：iframe 里的 window.close 不会关掉扩展页面本身。
    if (frame && frame->IsMain()) {
      // The extension manager owns its window and handles Escape in its skin.
      if (url_ != "chrome://extensions/") {
        frame->ExecuteJavaScript(kAuxHookScript, "", 0);
      }
      const auto script = AuxStyleScripts().find(id_);
      if (script != AuxStyleScripts().end())
        frame->ExecuteJavaScript(script->second, "", 0);
      // Chrome reveals action bubbles after load. Keep the shell hidden until
      // the page has a layout and give its renderer a chance to submit a frame.
      if (on_ready_) {
        auto ready = std::move(on_ready_);
        ready();
      }

    }
  }

  bool OnAutoResize(CefRefPtr<CefBrowser>, const CefSize& size) override {
    if (!on_resize_) return false;
    LogCef("扩展 popup 内容尺寸 " + std::to_string(size.width) + "x" + std::to_string(size.height));
    on_resize_(size.width, size.height);
    return true;
  }

  bool OnConsoleMessage(CefRefPtr<CefBrowser> browser,
                        cef_log_severity_t level,
                        const CefString& message,
                        const CefString& source,
                        int line) override {
    const std::string text = message.ToString();
    const auto handler = AuxConsoleHandlers().find(id_);
    if (handler != AuxConsoleHandlers().end() && browser &&
        browser->GetMainFrame()->GetURL().ToString().rfind("chrome://extensions/", 0) == 0) {
      handler->second(text);
    }
    LogCef("辅助浏览器控制台 slot=" + std::to_string(id_) + ": " + text);
    if (text.find(kAuxCloseSentinel) != std::string::npos) {
      if (browser) {
        browser->GetHost()->CloseBrowser(true);
      }
      return true;
    }
    return false;
  }

 private:
  AuxBrowserId id_ = 0;
  RECT bounds_{};
  std::function<void()> on_closed_;
  bool take_focus_ = false;
  std::function<void(int, int)> on_resize_;
  std::function<void()> on_ready_;
  // 扩展界面页（popup / 侧栏）才需要递「开始加载」；外壳自己的扩展管理页是
  // chrome://extensions，它不需要知道用户在看哪个网页。
  bool extension_ui_ = false;
  std::string url_;
  IMPLEMENT_REFCOUNTING(AuxClient);
};

}  // namespace

AuxBrowserId CreateAuxBrowser(void* parent, const RECT& bounds,
                              const std::string& url,
                              std::function<void()> on_closed,
                              bool take_focus, std::function<void(int, int)> on_resize,
            std::function<void()> on_ready, bool show_status_bubble) {
  if (!g_initialized || parent == nullptr || url.empty()) {
    LogCef("CreateAuxBrowser 参数不合法（内核未初始化或没有父窗口）");
    return 0;
  }
  const AuxBrowserId id = g_next_aux_id++;

  CefWindowInfo window_info;
  // 与主 browser 同一种嵌法：Chrome 风格 + 原生子窗口，这样 chrome.* 的
  // 覆盖面才够（扩展页面要调 chrome.tabs / chrome.storage）。
  window_info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
  const int width = bounds.right - bounds.left;
  const int height = bounds.bottom - bounds.top;
  window_info.SetAsChild(static_cast<CefWindowHandle>(parent),
                         CefRect(0, 0, width > 0 ? width : 1,
                                 height > 0 ? height : 1));

  CefBrowserSettings browser_settings;
  browser_settings.background_color = 0xFFFFFFFFu;
  // 扩展界面（popup / 侧栏）关掉内核的状态气泡。它是浏览器窗口左下角那条
  // 「链接地址」，Chrome 只给普通标签页画；CEF 没有这层判断，popup 里会压住
  // 最后一行。CefBrowserSettings::chrome_status_bubble 就是官方开关，只对
  // Chrome 风格有效（我们正是）。
  if (!show_status_bubble) {
    browser_settings.chrome_status_bubble = STATE_DISABLED;
    LogCef("辅助浏览器状态气泡已关闭: " + url);
  }

  // 扩展界面页（popup / 侧栏）要带 extra_info，渲染进程靠它认出「这是界面页」
  // 并装上「当前页面」垫片。原因见 page_script.h 的 BuildExtensionUiShimScript。
  //
  // 判据只用 URL 前缀：外壳自己的扩展管理页是 `chrome://extensions`，不是
  // 扩展页面，它不需要知道「用户在看哪个网页」。
  const bool is_extension_ui = url.rfind("chrome-extension://", 0) == 0;
  CefRefPtr<CefDictionaryValue> extra_info;
  if (is_extension_ui) {
    extra_info = CefDictionaryValue::Create();
    extra_info->SetBool("extension_ui_page", true);
    // 打开界面页的那一刻用户在看哪个页面，就是垫片要还回去的答案。
    // 这里只取一次：游戏页之后会导航，但 popup 存活期间改它不划算，
    // 垫片本身还留了「按 active 重查」的兜底。
    const CefRefPtr<CefBrowser> game = ActiveGameBrowser();
    const CefRefPtr<CefFrame> game_frame =
        game ? game->GetMainFrame() : nullptr;
    const std::string current_page_url =
        game_frame ? game_frame->GetURL().ToString() : std::string();
    extra_info->SetString("current_page_url", current_page_url);
    LogCef("辅助浏览器按扩展界面页创建，当前页面=" +
            (current_page_url.empty() ? "(未知)" : current_page_url));
    // **创建这一刻就排队**投后台垫片，不等 OnLoadStart。原因实测在两处：弹窗一
    // 打开，界面页几百毫秒内就向后台要菜单，而后台那句「当前是哪个页面」问的是
    // 内核的标签页模型——垫片晚一步，第一份菜单就是错的（实测：第一次打开那一行
    // 「没有访问此页面的权限」还在，重载才干净）。创建到真正加载完有几百毫秒余量，
    // 从这一头起步才赢得了。OnLoadStart 那一路仍然留着：CDP 重载和页面内部导航
    // 不经过这里。
    //
    // 这里只排队，不同步等 CDP（UI 线程等 = 死锁，见 extension_host.h）。
    if (g_ext_ui_loading) {
      g_ext_ui_loading(url, current_page_url);
    }
  }

  CefRefPtr<AuxClient> client =
      new AuxClient(id, bounds, std::move(on_closed), take_focus, std::move(on_resize), std::move(on_ready),
                    is_extension_ui, url);
  // Reserve the slot before asynchronous creation, so an immediate CloseView
  // can cancel it and still receive the eventual destruction callback.
  AuxBrowsers()[id] = nullptr;
  if (!CefBrowserHost::CreateBrowser(window_info, client, url, browser_settings,
                                     extra_info, nullptr)) {
    AuxBrowsers().erase(id);
    LogCef("辅助浏览器创建失败: " + url);
    return 0;
  }
  LogCef("辅助浏览器请求已发出 slot=" + std::to_string(id) + " " + url);
  return id;
}

void ResizeAuxBrowser(AuxBrowserId id, const RECT& bounds) {
  auto it = AuxBrowsers().find(id);
  if (it == AuxBrowsers().end() || !it->second) {
    return;
  }
  const CefWindowHandle handle = it->second->GetHost()->GetWindowHandle();
  if (handle == nullptr) {
    return;
  }
  ::SetWindowPos(handle, HWND_TOP, bounds.left, bounds.top,
                 bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOACTIVATE);
}

void SetExtensionUiPageLoadingHandler(
    std::function<void(const std::string& ui_page_url,
                       const std::string& current_page_url)> handler) {
  g_ext_ui_loading = std::move(handler);
}

void SetAuxBrowserConsoleHandler(AuxBrowserId id,
    std::function<void(const std::string&)> handler) {
  if (handler) AuxConsoleHandlers()[id] = std::move(handler);
  else AuxConsoleHandlers().erase(id);
}

void SetAuxBrowserStyleScript(AuxBrowserId id, const std::string& script) {  AuxStyleScripts()[id] = script;
  auto it = AuxBrowsers().find(id);
  if (it != AuxBrowsers().end() && it->second)
    it->second->GetMainFrame()->ExecuteJavaScript(script, "", 0);
}

void NavigateAuxBrowser(AuxBrowserId id, const std::string& url) {
  auto it = AuxBrowsers().find(id);
  if (it != AuxBrowsers().end() && it->second)
    it->second->GetMainFrame()->LoadURL(url);
}

void FocusAuxBrowser(AuxBrowserId id) {
  const auto it = AuxBrowsers().find(id);
  if (it != AuxBrowsers().end() && it->second) it->second->GetHost()->SetFocus(true);
}

void CloseAuxBrowser(AuxBrowserId id) {
  auto it = AuxBrowsers().find(id);
  if (it == AuxBrowsers().end()) {
    return;
  }
  // CloseBrowser may synchronously run OnBeforeClose and remove this entry.
  // Take ownership and erase first, so no iterator survives a CEF callback.
  CefRefPtr<CefBrowser> closing = it->second;
  AuxBrowsers().erase(it);
  ClosingAuxBrowsers().insert(id);
  if (closing) closing->GetHost()->CloseBrowser(true);
}

bool HasPendingAuxBrowserClosures() {
  return !ClosingAuxBrowsers().empty();
}

void SetPopupWindowHost(PopupWindowHost host) {
  g_popup_window_host = std::move(host);
}

bool OpenShellWindowPopup(ShellWindowId window, const std::string& url, int width, int height) {
  auto browser = ShellWindowGameBrowser(window);
  if (!browser || (!IsHttpUrl(url) && url.rfind("chrome-extension://", 0) != 0)) return false;
  CefPopupFeatures features;
  features.width = width;
  features.widthSet = true;
  features.height = height;
  features.heightSet = true;
  HWND host = CreateHostPopupWindow(window, 0, url, "", features);
  if (!host) return false;
  RECT bounds = {};
  ::GetClientRect(host, &bounds);
  CefWindowInfo info;
  info.runtime_style = CEF_RUNTIME_STYLE_CHROME;
  info.SetAsChild(host, CefRect(0, 0, bounds.right, bounds.bottom));
  CefBrowserSettings settings;
  if (!CefBrowserHost::CreateBrowser(info, new PopupClient(0, 0, host, window),
          url, settings, nullptr, browser->GetHost()->GetRequestContext())) {
    DestroyPopupHostWindow(host);
    return false;
  }
  return true;
}

void ClosePopupBrowserWindow(HWND host_window) {
  if (host_window == nullptr) {
    return;
  }
  const auto it = PopupBrowserWindows().find(host_window);
  if (it == PopupBrowserWindows().end() || !it->second) {
    LogCef("关闭弹窗：找不到对应 browser（可能还没创建）");
    return;
  }
  // OnBeforeClose may synchronously erase the map entry.
  const CefRefPtr<CefBrowser> closing = it->second;
  closing->GetHost()->CloseBrowser(true);
}

void SetPopupContentZoom(HWND host_window, int percent) {
  const auto it = PopupBrowserWindows().find(host_window);
  if (it == PopupBrowserWindows().end() || !it->second) return;
  auto frame = it->second->GetMainFrame();
  if (!frame) return;
  // Keep zoom local to the popup. Native Chrome zoom can crash on close
  // when its browser window is embedded in the shell.
  const std::string script = R"JS((percent => {
    const id = 'grancypher-popup-content-zoom';
    let style = document.getElementById(id);
    if (percent === 100) {
      style?.remove();
      return;
    }
    if (!style) {
      style = document.createElement('style');
      style.id = id;
      document.documentElement.appendChild(style);
    }
    style.textContent = ':root { zoom: ' + percent + '% !important; }';
  })()JS" + std::to_string(percent) + ");";
  frame->ExecuteJavaScript(script, frame->GetURL(), 0);
}

void ResizePopupBrowser(HWND host_window, const RECT& bounds) {
  if (host_window == nullptr) {
    return;
  }
  const auto it = PopupBrowserWindows().find(host_window);
  if (it == PopupBrowserWindows().end() || !it->second) {
    return;
  }
  const CefWindowHandle handle = it->second->GetHost()->GetWindowHandle();
  if (handle == nullptr) {
    return;
  }
  ::SetWindowPos(handle, nullptr, bounds.left, bounds.top,
                 bounds.right - bounds.left, bounds.bottom - bounds.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

PopupWindowGeometry RestorePopupGeometry(const std::string& key,
                                         const PopupWindowGeometry& requested, ShellWindowId window) {
  // 弹窗窗口建出来之前就要拿到上次几何，所以这是同步问一次外壳。
  if (key.empty() || !g_popup_window_host.restore_geometry) {
    return requested;
  }
  return g_popup_window_host.restore_geometry(window, key, requested);
}

void RememberPopupGeometry(const std::string& key,
                           const PopupWindowGeometry& geometry, ShellWindowId window) {
  if (key.empty() || !g_popup_window_host.remember_geometry) {
    return;
  }
  g_popup_window_host.remember_geometry(window, key, geometry);
}

namespace {

// 关掉还活着的弹窗 / 副窗格 / 主窗格。每关一个等 OnBeforeClose 回来再继续，
// 避免 CefShutdown 时还有 browser 活着。
void CloseRemainingBrowsers() {
  // 先把全局里装着的那份状态写回注册表：OnBeforeClose 正在清理的 browser
  // 可能已经置空了全局指针，但注册表里还是旧值。不写回的话下面会对着一个
  // 已经在关闭的 browser 再发一次 CloseBrowser，回调不会再来，流程卡死。
  SaveInstalledWindow();

  const std::vector<CefRefPtr<CefBrowser>> popups = PopupBrowsers();
  bool popup_closing = false;
  for (const auto& browser : popups) {
    if (!browser) {
      continue;
    }
    popup_closing = true;
    browser->GetHost()->CloseBrowser(true);
  }
  if (popup_closing) {
    // 等 PopupClient::OnBeforeClose 再进来。
    return;
  }
  // 先关副窗格，等它的 OnBeforeClose 回来再关主窗格——CefShutdown 要求
  // 所有 browser 都销毁完。直接两个一起关也能退，但副窗格的销毁回调可能
  // 跑到 CefShutdown 之后（实测会崩在 g_secondary_bridge->Detach）。
  for (auto& entry : g_windows) {
    if (!entry.second.secondary_browser) {
      continue;
    }
    LogCef("请求关闭内核（先关副窗格，窗口 " +
            std::to_string(entry.first) + "）");
    WindowScope scope(entry.first);
    if (g_secondary_browser && g_secondary_browser->GetHost()) {
      g_secondary_browser->GetHost()->CloseBrowser(true);
    }
    return;
  }
  // 再关所有窗口的主窗格，一次一个。
  for (auto& entry : g_windows) {
    if (!entry.second.browser) {
      continue;
    }
    LogCef("请求关闭内核（窗口 " + std::to_string(entry.first) + "）");
    WindowScope scope(entry.first);
    if (g_browser && g_browser->GetHost()) {
      // force_close = true：不等网页的 beforeunload，直接关。
      g_browser->GetHost()->CloseBrowser(true);
    }
    return;
  }
  CefQuitMessageLoop();
}

}  // namespace

void CloseCefBrowser() {
  if (g_closing) {
    return;
  }
  g_closing = true;
  // 退出时不搞「关主窗格顺带提升副窗格」：所有 browser 都要销毁。
  for (auto& entry : g_windows) {
    entry.second.promote_secondary_on_primary_close = false;
    entry.second.close_requested = true;
  }
  if (g_installed_window != 0) {
    g_promote_secondary_on_primary_close = false;
  }
  CloseRemainingBrowsers();
}

void RunCefMessageLoop() {
  CefRunMessageLoop();
}

void PumpCefMessageLoop() {
  CefDoMessageLoopWork();
}

void ShutdownCef() {
  if (!g_initialized) {
    return;
  }
  // CefRefPtr 活过 CefShutdown 会在进程退出时炸在 shutdown_checker
  // （Object reference incorrectly held at CefShutdown）。正常路径容器已经
  // 空，这里把剩下的一并放掉，顺带把数量记进日志——非零说明有 browser
  // 没走到 OnBeforeClose 的清理分支。
  LogCef("关闭前引用: 窗口=" + std::to_string(g_windows.size()) + " 弹窗=" +
          std::to_string(PopupBrowsers().size()) + " 弹窗窗口=" +
          std::to_string(PopupBrowserWindows().size()) + " 辅助=" +
          std::to_string(AuxBrowsers().size()) + " 正在关闭的辅助=" +
          std::to_string(ClosingAuxBrowsers().size()));
  // 全局里装着的窗口还没写回注册表就一起丢，避免残留引用。
  ClearInstalledGlobals();
  g_installed_window = 0;
  g_windows.clear();
  g_active_window = 0;
  PopupBrowserWindows().clear();
  PopupBrowsers().clear();
  PopupWindowOwners().clear();
  g_pending_popup_windows.clear();
  AuxBrowsers().clear();
  ClosingAuxBrowsers().clear();
  AuxStyleScripts().clear();
  AuxConsoleHandlers().clear();
  if (g_default_frame_hook) {
    ::UnhookWindowsHookEx(g_default_frame_hook);
    g_default_frame_hook = nullptr;
  }
  LogCef("CefShutdown");
  CefShutdown();
  g_initialized = false;
  g_closing = false;
  g_app = nullptr;
}

}  // namespace grancypher
