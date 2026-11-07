// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳宿主 M1：纯 Win32 + Direct2D 自绘外壳，内嵌**进程内 CEF** 内核。
//
// 它做的事：
//   1. 分发 CEF 子进程（renderer / GPU / utility），子进程立刻退出
//   2. 设 Per-Monitor V2 DPI 感知（必须在创建任何窗口之前）
//   3. 建无边框窗口，自己画外框 / 标题栏 / 工具栏 / 书签栏（全部贴图）
//   4. 从 exe 同级 skin/ 目录加载皮肤贴图（没有就回退程序化绘制）
//   5. 初始化 CEF，用 CEF_RUNTIME_STYLE_CHROME + SetAsChild 把内核
//      作为子窗口建进游戏区
//   6. 跑 CEF 消息循环
//
// 界面结构（2026-10 按 Minimal 素材重做，见 shell_theme.h 顶部那张图）：
//
//   ┌──────────────────────────────────────┐
//   │ ◇ Grancypher            ─  □  ✕      │ 标题栏
//   ├──────────────────────────────────────┤
//   │ ← → ⟳ ⌂ │ ★ ⛁ ▤ │ ⋯ ⊞ ⚙ ☰        │ 工具栏（11 个按钮，三组）
//   ├──────────────────────────────────────┤
//   │ 主页  共斗  救援                      │ 书签栏（可折叠）
//   ├───────────────────────────┬──────────┤
//   │ 游戏区（CEF 子窗口）      │ 侧栏     │ 侧栏可折叠，太窄自动收起
//   └───────────────────────────┴──────────┘
//
// 编译：bash grancypher/host/build_host.sh

#include <windows.h>

#include <cmath>
#include <string>
#include <vector>

#include "include/cef_frame.h"

#include "grancypher/core/app_settings.h"
#include "grancypher/core/bookmark_store.h"
#include "grancypher/core/profile_manager.h"
#include "grancypher/host/browser_cdp.h"
#include "grancypher/host/cef_host.h"
#include "grancypher/host/extension_host.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/page_bridge.h"
#include "grancypher/host/shell_renderer.h"
#include "grancypher/host/shell_theme.h"
#include "grancypher/host/window_state.h"

namespace {

constexpr wchar_t kWindowClass[] = L"GrancypherShellWindow";
constexpr wchar_t kWindowTitle[] = L"Grancypher";
constexpr char kHomeUrl[] = "https://game.granbluefantasy.jp/";

// 工具栏里几个固定入口。共斗 / 救援 两条照搬旧版 AppSettings.cs 的默认书签，
// 保持「同一个按钮去同一个地方」。
constexpr char kRaidUrl[] = "https://game.granbluefantasy.jp/#coopraid";
constexpr char kAssistUrl[] = "https://game.granbluefantasy.jp/#quest/assist";

// 「点 Size 档位 / 页面布局变了」之后等多久再重新量一次。
//
// 650ms 是照搬旧版的 `FitWindowToGameContent`：GBF 切 Size 会改 CSS zoom，
// 中间还有一次容器重建，太早量会拿到过渡态。
constexpr UINT kFitDebounceMs = 650;

// 手动适配的「没量到」超时。点了适配但页面不是游戏页 / 还没加载出来时，
// 不会有任何回报，靠这个定时器把状态文字收回去。
constexpr UINT kManualFitTimeoutMs = 1200;

constexpr UINT_PTR kFitTimerId = 0x4746;        // 'GF'
constexpr UINT_PTR kManualFitTimerId = 0x4747;  // 'GG'
// 状态文字自己收回去的定时器。素材预览图的标题栏右侧是空的，状态文字属于
// 「刚刚发生了什么」的临时提示，一直挂着就变成噪音了。
constexpr UINT_PTR kStatusTimerId = 0x4748;     // 'GH'
constexpr UINT kStatusTimeoutMs = 4000;

struct ShellState : public grancypher::PageMessageObserver {
  HWND window = nullptr;
  grancypher::ShellRenderer renderer;

  // 鼠标状态。渲染器自己存了一份用来画，这里存一份用来判断「变了没有」，
  // 变了才 InvalidateRect。
  grancypher::ShellButton hovered = grancypher::ShellButton::kNone;
  grancypher::ShellButton pressed = grancypher::ShellButton::kNone;
  grancypher::ToolbarItem hovered_toolbar = grancypher::ToolbarItem::kNone;
  grancypher::ToolbarItem pressed_toolbar = grancypher::ToolbarItem::kNone;
  int hovered_bookmark = -1;
  int pressed_bookmark = -1;
  int hovered_sidebar_row = -1;
  int pressed_sidebar_row = -1;

  float scale = 1.0f;
  bool tracking_mouse_leave = false;
  bool closing = false;

  // 配置正文。整个进程只有这一份，关窗时把几何写回去再落盘。
  grancypher::AppSettings settings;
  // 书签树。渲染器只拿扁平的显示项，增删改都留在 core 里。
  grancypher::BookmarkStore bookmarks;
  // profile 目录（不带结尾反斜杠）。settings.json / bookmarks.json 都在里面。
  std::wstring profile_directory;
  // 扩展加载。跑在工作线程上，不能放局部变量。
  grancypher::ExtensionHost extensions;

  // ---- 游戏区适配（A8/A9/A10）----
  //
  // 页面量出来的两个数，单位 CSS px。0 表示还没量到。
  double game_content_width = 0.0;
  double game_viewport_width = 0.0;
  // 有一个「稍后再量一次」的请求挂着。
  bool fit_pending = false;
  bool fit_forced = false;
  // 手动适配点过了，还没收到回报。
  bool manual_fit_pending = false;

  // grancypher::PageMessageObserver
  void OnGameMeasured(int pane,
                      double content,
                      double viewport,
                      bool force_fit) override;
  void OnGameLayoutChanged(int pane, bool force_fit) override;
};

ShellState* StateOf(HWND window) {
  return reinterpret_cast<ShellState*>(
      ::GetWindowLongPtrW(window, GWLP_USERDATA));
}

// ---------------------------------------------------------------------------
// 字符串 / 颜色
// ---------------------------------------------------------------------------

std::string Narrow(const std::wstring& text) {
  if (text.empty()) {
    return std::string();
  }
  const int needed = ::WideCharToMultiByte(
      CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
      nullptr, nullptr);
  if (needed <= 0) {
    return std::string();
  }
  std::string out(static_cast<size_t>(needed), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), needed, nullptr, nullptr);
  return out;
}

std::wstring Widen(const std::string& text) {
  if (text.empty()) {
    return std::wstring();
  }
  const int needed = ::MultiByteToWideChar(
      CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
  if (needed <= 0) {
    return std::wstring();
  }
  std::wstring out(static_cast<size_t>(needed), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), needed);
  return out;
}

void Log(const std::string& text) {
  // 统一走 host_log.h：所有宿主侧模块写同一条日志线，用 [tag] 区分来源。
  grancypher::LogApp(text);
}

// exe 所在目录，末尾带反斜杠。
std::wstring ExecutableDirectory() {
  wchar_t buffer[MAX_PATH] = {};
  const DWORD length = ::GetModuleFileNameW(nullptr, buffer, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return std::wstring();
  }
  std::wstring path(buffer, length);
  const size_t slash = path.find_last_of(L"\\/");
  if (slash == std::wstring::npos) {
    return std::wstring();
  }
  return path.substr(0, slash + 1);
}

// ---------------------------------------------------------------------------
// 布局换算
// ---------------------------------------------------------------------------

// 布局的唯一来源。渲染器内部缓存了一份，重复调用只是重算一遍常量算术，
// 但书签要量文字，所以别在每帧多次调用的地方反复喊它。
const grancypher::ShellLayout& LayoutOf(ShellState* state) {
  return state->renderer.UpdateLayout();
}

RECT ToPixels(const RECT& dip, float scale) {
  const float safe = scale > 0.0f ? scale : 1.0f;
  RECT out = {};
  out.left = static_cast<LONG>(std::lround(dip.left * safe));
  out.top = static_cast<LONG>(std::lround(dip.top * safe));
  out.right = static_cast<LONG>(std::lround(dip.right * safe));
  out.bottom = static_cast<LONG>(std::lround(dip.bottom * safe));
  return out;
}

// 鼠标坐标从物理像素换算到 DIP（布局和命中测试全在 DIP 里）。
POINT DipPoint(LPARAM lparam, float scale) {
  const float safe = scale > 0.0f ? scale : 1.0f;
  POINT point = {
      static_cast<LONG>(std::lround(
          static_cast<float>(static_cast<short>(LOWORD(lparam))) / safe)),
      static_cast<LONG>(std::lround(
          static_cast<float>(static_cast<short>(HIWORD(lparam))) / safe))};
  return point;
}

// 把内核窗口铺到游戏区。
//
// 这里**没有**任何 inset 修正：CEF 的 chrome runtime 子窗口内容区
// 和窗口矩形完全重合（实测 inset 全 0），直接贴就行。
void RelayoutKernel(ShellState* state) {
  if (state == nullptr) {
    return;
  }
  const grancypher::ShellLayout& layout = LayoutOf(state);
  grancypher::ResizeCefBrowser(ToPixels(layout.game, state->scale));
}

void SetStatus(HWND window, const std::wstring& text) {
  ShellState* state = StateOf(window);
  if (state == nullptr) {
    return;
  }
  state->renderer.SetStatusText(text);
  ::InvalidateRect(window, nullptr, FALSE);

  // 同一条状态不要永久留在标题栏上。换新状态就重新计时。
  ::KillTimer(window, kStatusTimerId);
  if (!text.empty()) {
    ::SetTimer(window, kStatusTimerId, kStatusTimeoutMs, nullptr);
  }
}

// ---------------------------------------------------------------------------
// 游戏区适配（A8 自动裁切 / A9 Size 档位 / A10 手动适配）
// ---------------------------------------------------------------------------
//
// 思路和旧版 `MainWindow.ResizeToKnownGameWidths` 一致，单栏版：
//
//   游戏画布比视口宽多少（CSS px）→ 换算成 DIP → 窗口就加宽多少（物理像素）
//
// 为什么不直接「把窗口设成游戏宽度 + 侧栏宽度」：侧栏宽度、皮肤边框、
// DPI 缩放三者叠加后的实际占用在每个 DPI 下都不一样，写死会交替出现
// 「右边留黑边」和「画面被切掉」。测差值再补，就不依赖这些常量。
void ApplyGameFit(HWND window, ShellState* state, bool force) {
  if (state == nullptr || window == nullptr) {
    return;
  }
  if (!force && !state->settings.auto_crop_game_content_on_page_load) {
    return;
  }
  if (state->game_content_width <= 0.0 || state->game_viewport_width <= 0.0) {
    return;
  }
  // 最大化/最小化时不动窗口：最大化下改尺寸会被系统弹回还原态，
  // 最小化时算出来的尺寸没有意义。
  if (::IsIconic(window) != FALSE || ::IsZoomed(window) != FALSE) {
    return;
  }

  const float scale = state->scale > 0.0f ? state->scale : 1.0f;
  const grancypher::ShellLayout& layout = LayoutOf(state);
  const double game_area_dip =
      static_cast<double>(layout.game.right - layout.game.left);
  if (game_area_dip <= 0.0) {
    return;
  }

  // 内容比视口宽出的那一截，按「游戏区 DIP / 视口 CSS px」的比例换算成 DIP。
  // 正常情况下这个比例就是 1（CSS px == DIP），留着是为了页面缩放不为 1 时
  // 也能算对。
  const double correction_dip =
      (state->game_content_width - state->game_viewport_width) * game_area_dip /
      state->game_viewport_width;

  RECT rect = {};
  ::GetWindowRect(window, &rect);
  const int current_px = rect.right - rect.left;
  int target_px =
      current_px + static_cast<int>(std::lround(correction_dip * scale));
  const int min_px = static_cast<int>(std::ceil(180.0 * scale));
  if (target_px < min_px) {
    target_px = min_px;
  }
  if (target_px > 4096) {
    target_px = 4096;
  }

  // 自动路径的防抖：只往大长一点点的时候不动。
  //
  // 游戏画布宽度会在 1px 上下浮动，每次都跟着改窗口看起来就是一直在抖。
  // 旧版用的也是 16px 这个阈值。缩小不做这个限制——缩是「裁掉多余空白」，
  // 本来就是自动裁切要做的事。
  if (!force && target_px > current_px &&
      target_px - current_px <= static_cast<int>(std::lround(16.0 * scale))) {
    return;
  }
  if (std::abs(target_px - current_px) < 3) {
    return;
  }

  ::SetWindowPos(window, nullptr, 0, 0, target_px, rect.bottom - rect.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  grancypher::LogApp("游戏区适配：窗口宽 " + std::to_string(current_px) + " → " +
                     std::to_string(target_px) + "（内容 " +
                     std::to_string(static_cast<int>(state->game_content_width)) +
                     " / 视口 " +
                     std::to_string(static_cast<int>(state->game_viewport_width)) +
                     (force ? "，强制）" : "）"));
}

void ShellState::OnGameMeasured(int pane,
                                double content,
                                double viewport,
                                bool force_fit) {
  // Win32 外壳没有双视图（A12 只做在 Qt 外壳上），不存在副窗格。
  if (pane != 0) {
    return;
  }
  game_content_width = content;
  game_viewport_width = viewport;

  if (force_fit && manual_fit_pending) {
    manual_fit_pending = false;
    ::KillTimer(window, kManualFitTimerId);
    SetStatus(window, L"已重新适配游戏画面");
  }
  ApplyGameFit(window, this, force_fit);
}

void ShellState::OnGameLayoutChanged(int pane, bool force_fit) {
  if (pane != 0) {
    return;
  }
  // 点 Size 档位本身是一次显式的适配请求，不受「页面加载自动裁切」开关
  // 限制；页面自己改布局则要看开关。
  if (!force_fit && !settings.auto_crop_game_content_on_page_load) {
    return;
  }
  fit_pending = true;
  fit_forced = fit_forced || force_fit;
  grancypher::LogApp(std::string("布局变化 → ") + std::to_string(kFitDebounceMs) +
                     "ms 后重新测量" + (fit_forced ? "（强制）" : "（自动）"));
  // 同一个 id 重复 SetTimer 会重置计时，正好当防抖用。
  ::SetTimer(window, kFitTimerId, kFitDebounceMs, nullptr);
}

// ---------------------------------------------------------------------------
// 窗口按钮
// ---------------------------------------------------------------------------

void ActivateButton(HWND window, grancypher::ShellButton button) {
  switch (button) {
    case grancypher::ShellButton::kMinimize:
      ::ShowWindow(window, SW_MINIMIZE);
      break;
    case grancypher::ShellButton::kMaximize:
      ::ShowWindow(window, ::IsZoomed(window) ? SW_RESTORE : SW_MAXIMIZE);
      break;
    case grancypher::ShellButton::kClose:
      ::PostMessageW(window, WM_CLOSE, 0, 0);
      break;
    case grancypher::ShellButton::kNone:
      break;
  }
}

// ---------------------------------------------------------------------------
// 工具栏 / 书签栏
// ---------------------------------------------------------------------------

void NavigateTo(HWND window, const std::string& url) {
  CefRefPtr<CefBrowser> browser = grancypher::CurrentBrowser();
  if (!browser || browser->GetMainFrame() == nullptr) {
    SetStatus(window, L"内核还没就绪");
    return;
  }
  browser->GetMainFrame()->LoadURL(url);
}

// 手动适配（A10）。
//
// 素材里没有「适配」这个图标，工具栏也就没有它的位置，所以入口放在主菜单里。
// 强制路径：忽略「自动裁切」开关和防抖死区，用户点了就必须生效。
void RequestManualFit(HWND window, ShellState* state) {
  if (state == nullptr || state->manual_fit_pending) {
    return;
  }
  state->manual_fit_pending = true;
  SetStatus(window, L"正在重新适配游戏画面…");
  ::SetTimer(window, kManualFitTimerId, kManualFitTimeoutMs, nullptr);
  grancypher::RequestGameFit(/*force=*/true);
}

void ToggleBookmarkBar(HWND window, ShellState* state) {
  if (state == nullptr) {
    return;
  }
  const bool visible = !state->renderer.bookmarks_visible();
  state->renderer.SetBookmarksVisible(visible);
  // 书签栏显隐改变了游戏区高度，内核窗口必须跟着重排。
  RelayoutKernel(state);
  ::InvalidateRect(window, nullptr, FALSE);
  SetStatus(window, visible ? L"书签栏已展开" : L"书签栏已折叠");
}

void ToggleSidebar(HWND window, ShellState* state) {
  if (state == nullptr) {
    return;
  }
  const bool visible = !state->renderer.sidebar_visible();
  state->renderer.SetSidebarVisible(visible);
  // 侧栏显隐改变了游戏区宽度，内核窗口必须跟着重排。
  RelayoutKernel(state);
  ::InvalidateRect(window, nullptr, FALSE);
  // 窗口窄到放不下侧栏时 SetSidebarVisible 会自己收起，这里要把实情说出来。
  if (visible && !state->renderer.sidebar_visible()) {
    SetStatus(window, L"窗口太窄，侧栏放不下");
  } else {
    SetStatus(window, visible ? L"侧栏已展开" : L"侧栏已折叠");
  }
}

// 主菜单（工具栏最右边的 ☰）。
//
// 用系统弹出菜单 + TPM_RETURNCMD：返回值直接就是命令 id，不用再处理
// WM_COMMAND，也不用维护一份命令表。设置面板（E 系列）做出来之前，
// 这里是唯一能放「没有专属按钮」的功能的地方。
constexpr int kMenuFitGame = 1;
constexpr int kMenuToggleSidebar = 2;
constexpr int kMenuToggleBookmarks = 3;
constexpr int kMenuClose = 4;

void ShowMainMenu(HWND window, ShellState* state) {
  if (state == nullptr) {
    return;
  }

  HMENU menu = ::CreatePopupMenu();
  if (menu == nullptr) {
    return;
  }
  ::AppendMenuW(menu, MF_STRING, kMenuFitGame, L"重新适配游戏画面");
  ::AppendMenuW(menu,
                MF_STRING | (state->renderer.sidebar_visible() ? MF_CHECKED
                                                              : MF_UNCHECKED),
                kMenuToggleSidebar, L"显示侧栏");
  ::AppendMenuW(menu,
                MF_STRING | (state->renderer.bookmarks_visible() ? MF_CHECKED
                                                                 : MF_UNCHECKED),
                kMenuToggleBookmarks, L"显示书签栏");
  ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  ::AppendMenuW(menu, MF_STRING, kMenuClose, L"关闭窗口");

  POINT cursor = {};
  ::GetCursorPos(&cursor);
  const int command = ::TrackPopupMenu(
      menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, cursor.x, cursor.y, 0, window,
      nullptr);
  ::DestroyMenu(menu);

  switch (command) {
    case kMenuFitGame:
      RequestManualFit(window, state);
      break;
    case kMenuToggleSidebar:
      ToggleSidebar(window, state);
      break;
    case kMenuToggleBookmarks:
      ToggleBookmarkBar(window, state);
      break;
    case kMenuClose:
      ::PostMessageW(window, WM_CLOSE, 0, 0);
      break;
    default:
      break;
  }

  // 弹菜单期间外壳拿走了激活状态。菜单关掉之后把焦点还给内核，
  // 否则键盘输入进不了游戏（要再点一下画面才行）。
  if (HWND browser = grancypher::CefBrowserWindow()) {
    ::SetFocus(browser);
  }
}

void ActivateToolbar(HWND window, grancypher::ToolbarItem item) {
  ShellState* state = StateOf(window);
  if (state == nullptr) {
    return;
  }
  CefRefPtr<CefBrowser> browser = grancypher::CurrentBrowser();

  switch (item) {
    case grancypher::ToolbarItem::kBack:
      if (browser) {
        browser->GoBack();
      }
      break;
    case grancypher::ToolbarItem::kForward:
      if (browser) {
        browser->GoForward();
      }
      break;
    case grancypher::ToolbarItem::kReload:
      if (browser) {
        browser->Reload();
      }
      break;
    case grancypher::ToolbarItem::kHome:
      NavigateTo(window, state->settings.home_url.empty()
                             ? std::string(kHomeUrl)
                             : state->settings.home_url);
      break;
    case grancypher::ToolbarItem::kBookmarks:
      ToggleBookmarkBar(window, state);
      break;
    case grancypher::ToolbarItem::kSidebar:
      ToggleSidebar(window, state);
      break;
    case grancypher::ToolbarItem::kMenu:
      ShowMainMenu(window, state);
      break;
    default:
      // 收藏 / 更多 / 扩展 / 设置属于 P1 的侧栏与设置面板，现在给个明确
      // 反馈，别让用户以为按钮坏了。
      grancypher::LogApp("工具栏项 " +
                         std::to_string(static_cast<int>(item)) +
                         " 尚未接入");
      SetStatus(window, L"该功能尚未接入");
      break;
  }
}

void ActivateBookmark(HWND window, int index) {
  ShellState* state = StateOf(window);
  if (state == nullptr) {
    return;
  }
  const std::vector<grancypher::BookmarkChip>& chips = state->renderer.bookmarks();
  if (index < 0 || static_cast<size_t>(index) >= chips.size()) {
    return;
  }
  const grancypher::BookmarkChip& chip = chips[static_cast<size_t>(index)];
  if (chip.url.empty()) {
    return;
  }
  NavigateTo(window, chip.url);
}

// 侧栏的一行。当前侧栏只有「书签」一个小节，行就是书签，所以直接跳转。
// 以后加 Notes / Tools 小节时，按 row.id 前缀分流即可。
void ActivateSidebarRow(HWND window, int index) {
  ShellState* state = StateOf(window);
  if (state == nullptr) {
    return;
  }
  const std::vector<grancypher::BookmarkChip>& rows = state->renderer.sidebar_rows();
  if (index < 0 || static_cast<size_t>(index) >= rows.size()) {
    return;
  }
  const grancypher::BookmarkChip& row = rows[static_cast<size_t>(index)];
  if (row.url.empty()) {
    return;
  }
  NavigateTo(window, row.url);
}

// 把书签树里的「书签栏可见项」灌进渲染器。
//
// 书签栏和右侧栏共用这一份数据：书签栏横排成胶囊，侧栏竖排成列表。
// 旧版书签有 IconText / IconColor（首字 + 底色）做图标兜底，新素材的胶囊
// 和列表行都没有图标位，所以这里不再传——硬塞进去会变成「主 主页」
// 那种把首字当图标的怪样子。
void RefreshBookmarks(ShellState* state) {
  if (state == nullptr) {
    return;
  }
  std::vector<grancypher::BookmarkChip> chips;
  for (const grancypher::Bookmark* bookmark : state->bookmarks.SidebarBookmarks()) {
    if (bookmark == nullptr || bookmark->is_folder) {
      continue;
    }
    grancypher::BookmarkChip chip;
    chip.id = bookmark->id;
    chip.url = bookmark->url;
    chip.title = Widen(bookmark->title);
    if (chip.title.empty()) {
      chip.title = Widen(bookmark->url);
    }
    chips.push_back(std::move(chip));
  }
  state->renderer.SetBookmarks(std::move(chips));
}

// ---------------------------------------------------------------------------
// 命中测试
// ---------------------------------------------------------------------------

LRESULT HitTest(HWND window, POINT screen_point) {
  RECT window_rect = {};
  ::GetWindowRect(window, &window_rect);

  ShellState* state = StateOf(window);
  const float scale =
      (state != nullptr && state->scale > 0.0f) ? state->scale : 1.0f;

  // 最大化时窗口矩形比显示器还大一圈，四边不能再做缩放热区。
  if (!::IsZoomed(window)) {
    const LONG edge =
        static_cast<LONG>(std::lround(grancypher::theme::kResizeBorder * scale));
    const bool left = screen_point.x < window_rect.left + edge;
    const bool right = screen_point.x >= window_rect.right - edge;
    const bool top = screen_point.y < window_rect.top + edge;
    const bool bottom = screen_point.y >= window_rect.bottom - edge;

    if (top && left) return HTTOPLEFT;
    if (top && right) return HTTOPRIGHT;
    if (bottom && left) return HTBOTTOMLEFT;
    if (bottom && right) return HTBOTTOMRIGHT;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (top) return HTTOP;
    if (bottom) return HTBOTTOM;
  }

  if (state == nullptr) {
    return HTCLIENT;
  }

  POINT client = screen_point;
  ::ScreenToClient(window, &client);
  const POINT client_dip = {
      static_cast<LONG>(std::lround(static_cast<float>(client.x) / scale)),
      static_cast<LONG>(std::lround(static_cast<float>(client.y) / scale))};

  // 窗口按钮必须返回 HTCLIENT，否则鼠标消息走非客户区通路，
  // 收不到 WM_LBUTTONUP，按钮就点不动。
  if (state->renderer.HitTestCaptionButton(client_dip) !=
      grancypher::ShellButton::kNone) {
    return HTCLIENT;
  }

  const grancypher::ShellLayout& layout = LayoutOf(state);
  if (::PtInRect(&layout.title_bar, client_dip)) {
    return HTCAPTION;  // 拖动窗口 + 双击最大化由 DefWindowProc 处理
  }
  return HTCLIENT;
}

// ---------------------------------------------------------------------------
// 窗口过程
// ---------------------------------------------------------------------------

LRESULT CALLBACK WindowProc(HWND window,
                            UINT message,
                            WPARAM wparam,
                            LPARAM lparam) {
  ShellState* state = StateOf(window);

  switch (message) {
    case WM_CREATE: {
      auto* created = new ShellState();
      created->window = window;
      created->scale = grancypher::WindowDpiScale(window);
      ::SetWindowLongPtrW(window, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(created));

      std::string error;
      if (!created->renderer.Initialize(window, &error)) {
        Log("渲染器初始化失败: " + error);
        ::MessageBoxA(window, error.c_str(), "渲染器初始化失败", MB_ICONERROR);
        return 0;
      }

      // 皮肤目录：exe 同级的 skin/。没有就继续用程序化绘制。
      const std::wstring skin_directory = ExecutableDirectory() + L"skin";
      std::string skin_error;
      if (created->renderer.LoadSkin(skin_directory, &skin_error)) {
        Log("已加载皮肤: " + Narrow(skin_directory));
      } else {
        Log("未加载皮肤（" + skin_error + "），使用程序化绘制");
      }
      return 0;
    }

    case WM_NCCALCSIZE: {
      if (wparam != TRUE) {
        break;  // wParam == FALSE 时交给 DefWindowProc
      }
      // 把整个非客户区裁掉，客户区 = 整个窗口矩形。
      if (::IsZoomed(window)) {
        // 最大化时窗口矩形比工作区大出一圈边框厚度，不缩回来内容会被切掉。
        auto* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lparam);
        const LONG frame_x = ::GetSystemMetrics(SM_CXSIZEFRAME);
        const LONG frame_y = ::GetSystemMetrics(SM_CYSIZEFRAME);
        params->rgrc[0].left += frame_x;
        params->rgrc[0].top += frame_y;
        params->rgrc[0].right -= frame_x;
        params->rgrc[0].bottom -= frame_y;
      }
      return 0;
    }

    case WM_NCHITTEST: {
      POINT screen_point = {static_cast<LONG>(static_cast<short>(LOWORD(lparam))),
                            static_cast<LONG>(static_cast<short>(HIWORD(lparam)))};
      return HitTest(window, screen_point);
    }

    case WM_NCMOUSEMOVE:
      if (state != nullptr && state->hovered != grancypher::ShellButton::kNone) {
        state->hovered = grancypher::ShellButton::kNone;
        state->renderer.SetHoveredButton(state->hovered);
        ::InvalidateRect(window, nullptr, FALSE);
      }
      break;

    case WM_SIZE: {
      if (state == nullptr) {
        return 0;
      }
      if (wparam == SIZE_MINIMIZED) {
        return 0;
      }
      state->scale = grancypher::WindowDpiScale(window);
      state->renderer.InvalidateSize();
      state->renderer.SetMaximized(::IsZoomed(window) != FALSE);
      RelayoutKernel(state);
      ::InvalidateRect(window, nullptr, FALSE);
      return 0;
    }

    case WM_DPICHANGED: {
      if (state == nullptr) {
        return 0;
      }
      const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
      ::SetWindowPos(window, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left,
                     suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
      state->scale = grancypher::WindowDpiScale(window);
      state->renderer.InvalidateSize();
      RelayoutKernel(state);
      ::InvalidateRect(window, nullptr, FALSE);
      return 0;
    }

    case WM_GETMINMAXINFO: {
      if (state == nullptr) {
        break;
      }
      auto* info = reinterpret_cast<MINMAXINFO*>(lparam);
      // 最小尺寸必须跟着布局算，不能写死。
      //
      // 踩过的坑：原来写死 720x540 DIP，结果 GBF 的 Size 选「小」时游戏画布
      // 只有 ~320 CSS px，自动裁切算出来的目标宽度（约 420 DIP）被这里顶回
      // 720 DIP，日志里就出现「900 → 524」但窗口纹丝不动。
      // 旧版允许的最小宽度就是 180 CSS px（ResizeToKnownGameWidths 里的
      // clamp），这里照同一个下限给；再加外壳自己必须占掉的宽度。
      const float min_width_dip = grancypher::theme::kContentLeft +
                                  grancypher::theme::kContentRight + 240.0f;
      const float min_height_dip =
          grancypher::theme::kContentTop + grancypher::theme::kContentBottom +
          grancypher::theme::kToolbarHeight +
          grancypher::theme::kBookmarkBarHeight + 120.0f;
      info->ptMinTrackSize.x =
          static_cast<LONG>(std::lround(min_width_dip * state->scale));
      info->ptMinTrackSize.y =
          static_cast<LONG>(std::lround(min_height_dip * state->scale));
      return 0;
    }

    case WM_ERASEBKGND:
      return 1;  // 全部由 Direct2D 覆盖，不擦背景，避免闪

    case WM_PAINT: {
      PAINTSTRUCT paint = {};
      ::BeginPaint(window, &paint);
      if (state != nullptr) {
        state->renderer.Paint(state->scale);
      }
      ::EndPaint(window, &paint);
      return 0;
    }

    case WM_TIMER: {
      if (state == nullptr) {
        break;
      }
      if (wparam == kFitTimerId) {
        // 防抖到期：现在才去页面重新量一次。量到的结果会以
        // `grancypher:game-fit-now` / `grancypher:game-refit` 回来，
        // 由 OnGameMeasured 直接落地——这条路径不会再排定时器，不会自激。
        ::KillTimer(window, kFitTimerId);
        if (state->fit_pending) {
          const bool forced = state->fit_forced;
          state->fit_pending = false;
          state->fit_forced = false;
          grancypher::LogApp(std::string("重新测量游戏宽度") +
                             (forced ? "（强制）" : "（自动）"));
          grancypher::RequestGameFit(forced);
        }
        return 0;
      }
      if (wparam == kManualFitTimerId) {
        ::KillTimer(window, kManualFitTimerId);
        if (state->manual_fit_pending) {
          state->manual_fit_pending = false;
          SetStatus(window, L"当前页面没有可适配的游戏画面");
        }
        return 0;
      }
      if (wparam == kStatusTimerId) {
        ::KillTimer(window, kStatusTimerId);
        state->renderer.SetStatusText(std::wstring());
        ::InvalidateRect(window, nullptr, FALSE);
        return 0;
      }
      break;
    }

    case WM_MOUSEMOVE: {
      if (state == nullptr) {
        break;
      }
      const POINT point = DipPoint(lparam, state->scale);
      bool dirty = false;

      const grancypher::ShellButton caption =
          state->renderer.HitTestCaptionButton(point);
      if (caption != state->hovered) {
        state->hovered = caption;
        state->renderer.SetHoveredButton(caption);
        dirty = true;
      }

      // 窗口按钮有命中就不再往下试，避免和工具栏抢同一块区域。
      const grancypher::ToolbarItem toolbar =
          caption == grancypher::ShellButton::kNone
              ? state->renderer.HitTestToolbar(point)
              : grancypher::ToolbarItem::kNone;
      if (toolbar != state->hovered_toolbar) {
        state->hovered_toolbar = toolbar;
        state->renderer.SetHoveredToolbar(toolbar);
        dirty = true;
      }

      const int bookmark =
          caption == grancypher::ShellButton::kNone &&
                  toolbar == grancypher::ToolbarItem::kNone
              ? state->renderer.HitTestBookmark(point)
              : -1;
      if (bookmark != state->hovered_bookmark) {
        state->hovered_bookmark = bookmark;
        state->renderer.SetHoveredBookmark(bookmark);
        dirty = true;
      }

      // 侧栏行。前面三个都没命中才试，避免和书签胶囊抢区域
      // （两者物理上不重叠，但留着这个顺序，以后侧栏挪到左边也不会误判）。
      const int sidebar_row =
          caption == grancypher::ShellButton::kNone &&
                  toolbar == grancypher::ToolbarItem::kNone && bookmark < 0
              ? state->renderer.HitTestSidebarRow(point)
              : -1;
      if (sidebar_row != state->hovered_sidebar_row) {
        state->hovered_sidebar_row = sidebar_row;
        state->renderer.SetHoveredSidebarRow(sidebar_row);
        dirty = true;
      }

      if (dirty) {
        ::InvalidateRect(window, nullptr, FALSE);
      }

      if (!state->tracking_mouse_leave) {
        TRACKMOUSEEVENT track = {};
        track.cbSize = sizeof(track);
        track.dwFlags = TME_LEAVE;
        track.hwndTrack = window;
        state->tracking_mouse_leave = ::TrackMouseEvent(&track) != FALSE;
      }
      break;
    }

    case WM_MOUSELEAVE:
      if (state != nullptr) {
        state->tracking_mouse_leave = false;
        state->hovered = grancypher::ShellButton::kNone;
        state->pressed = grancypher::ShellButton::kNone;
        state->hovered_toolbar = grancypher::ToolbarItem::kNone;
        state->pressed_toolbar = grancypher::ToolbarItem::kNone;
        state->hovered_bookmark = -1;
        state->pressed_bookmark = -1;
        state->hovered_sidebar_row = -1;
        state->pressed_sidebar_row = -1;
        state->renderer.SetHoveredButton(state->hovered);
        state->renderer.SetPressedButton(state->pressed);
        state->renderer.SetHoveredToolbar(state->hovered_toolbar);
        state->renderer.SetPressedToolbar(state->pressed_toolbar);
        state->renderer.SetHoveredBookmark(-1);
        state->renderer.SetPressedBookmark(-1);
        state->renderer.SetHoveredSidebarRow(-1);
        state->renderer.SetPressedSidebarRow(-1);
        ::InvalidateRect(window, nullptr, FALSE);
      }
      return 0;

    case WM_LBUTTONDOWN: {
      if (state == nullptr) {
        break;
      }
      const POINT point = DipPoint(lparam, state->scale);

      state->pressed = state->renderer.HitTestCaptionButton(point);
      if (state->pressed != grancypher::ShellButton::kNone) {
        state->renderer.SetPressedButton(state->pressed);
        ::InvalidateRect(window, nullptr, FALSE);
        ::SetCapture(window);
        break;
      }

      state->pressed_toolbar = state->renderer.HitTestToolbar(point);
      if (state->pressed_toolbar != grancypher::ToolbarItem::kNone) {
        state->renderer.SetPressedToolbar(state->pressed_toolbar);
        ::InvalidateRect(window, nullptr, FALSE);
        ::SetCapture(window);
        break;
      }

      // 不在按钮上就试书签栏。同样要 SetCapture，否则拖出窗口再松开
      // 收不到 WM_LBUTTONUP，按下状态会一直挂着。
      state->pressed_bookmark = state->renderer.HitTestBookmark(point);
      if (state->pressed_bookmark >= 0) {
        state->renderer.SetPressedBookmark(state->pressed_bookmark);
        ::InvalidateRect(window, nullptr, FALSE);
        ::SetCapture(window);
        break;
      }

      state->pressed_sidebar_row = state->renderer.HitTestSidebarRow(point);
      if (state->pressed_sidebar_row >= 0) {
        state->renderer.SetPressedSidebarRow(state->pressed_sidebar_row);
        ::InvalidateRect(window, nullptr, FALSE);
        ::SetCapture(window);
      }
      break;
    }

    case WM_LBUTTONUP: {
      if (state == nullptr) {
        break;
      }
      const POINT point = DipPoint(lparam, state->scale);

      const grancypher::ShellButton pressed_button = state->pressed;
      const grancypher::ToolbarItem pressed_toolbar = state->pressed_toolbar;
      const int pressed_bookmark = state->pressed_bookmark;
      const int pressed_sidebar_row = state->pressed_sidebar_row;

      state->pressed = grancypher::ShellButton::kNone;
      state->pressed_toolbar = grancypher::ToolbarItem::kNone;
      state->pressed_bookmark = -1;
      state->pressed_sidebar_row = -1;
      state->renderer.SetPressedButton(state->pressed);
      state->renderer.SetPressedToolbar(state->pressed_toolbar);
      state->renderer.SetPressedBookmark(-1);
      state->renderer.SetPressedSidebarRow(-1);
      ::InvalidateRect(window, nullptr, FALSE);
      ::ReleaseCapture();

      // 按下和抬起必须在同一个控件上，这才是点击。
      if (pressed_button != grancypher::ShellButton::kNone) {
        if (pressed_button == state->renderer.HitTestCaptionButton(point)) {
          ActivateButton(window, pressed_button);
        }
        break;
      }
      if (pressed_toolbar != grancypher::ToolbarItem::kNone) {
        if (pressed_toolbar == state->renderer.HitTestToolbar(point)) {
          ActivateToolbar(window, pressed_toolbar);
        }
        break;
      }
      if (pressed_bookmark >= 0) {
        if (pressed_bookmark == state->renderer.HitTestBookmark(point)) {
          ActivateBookmark(window, pressed_bookmark);
        }
        break;
      }
      if (pressed_sidebar_row >= 0) {
        if (pressed_sidebar_row == state->renderer.HitTestSidebarRow(point)) {
          ActivateSidebarRow(window, pressed_sidebar_row);
        }
      }
      break;
    }

    case WM_CLOSE:
      // 不直接 DestroyWindow：CEF 的 browser 必须先关完，否则 CefShutdown
      // 会崩。关闭是异步的，OnBeforeClose 里再退出消息循环。
      if (state != nullptr && state->closing) {
        return 0;
      }
      if (state != nullptr) {
        state->closing = true;

        // 关窗之前把几何记下来——窗口还活着才能问到准确的位置。
        // 最大化状态下存的也是 rcNormalPosition，下次启动回到普通态。
        grancypher::SaveWindowGeometry(window, &state->settings);
        const std::wstring settings_path =
            state->profile_directory + L"\\settings.json";
        std::string save_error;
        if (!grancypher::SaveSettings(base::FilePath(settings_path),
                                      state->settings, &save_error)) {
          grancypher::LogApp("保存设置失败: " + save_error);
        }

        // 扩展加载还开着的话等它收尾，否则线程会碰到已经析构的对象。
        if (!state->extensions.WaitForCompletion(3000)) {
          grancypher::LogApp("扩展加载未在 3 秒内结束，继续关闭");
        }
      }
      SetStatus(window, L"正在关闭内核…");
      grancypher::CloseCefBrowser();
      return 0;

    case WM_DESTROY:
      if (state != nullptr) {
        ::KillTimer(window, kFitTimerId);
        ::KillTimer(window, kManualFitTimerId);
        ::KillTimer(window, kStatusTimerId);
        // 先摘掉观察者：browser 可能还活着，之后收到的消息不能再打到
        // 即将析构的 ShellState 上。
        grancypher::SetPageMessageObserver(nullptr);
        ::SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        delete state;
      }
      return 0;

    default:
      break;
  }

  return ::DefWindowProcW(window, message, wparam, lparam);
}

// 等内核窗口建出来。
//
// 两个循环缺一不可：
//   * PeekMessage + DispatchMessage 泵 Win32 消息，否则外壳窗口会假死；
//   * CefDoMessageLoopWork 驱动 CEF 内部任务队列，否则 OnAfterCreated
//     永远不会被调用——内核窗口就一直「没出现」。
HWND WaitForBrowserWindow(int timeout_ms) {
  const ULONGLONG deadline =
      ::GetTickCount64() + static_cast<ULONGLONG>(timeout_ms);
  while (::GetTickCount64() < deadline) {
    MSG message = {};
    while (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
      ::TranslateMessage(&message);
      ::DispatchMessageW(&message);
    }
    grancypher::PumpCefMessageLoop();
    if (HWND window = grancypher::CefBrowserWindow()) {
      return window;
    }
    ::Sleep(10);
  }
  return nullptr;
}

// 旧版默认书签（AppSettings.cs 的 Bookmarks 初始值）。
// settings.json / bookmarks.json 都没有书签时用它兜底，这样第一次启动
// 书签栏不是空的，用户能立刻看到书签栏长什么样。
std::vector<grancypher::Bookmark> DefaultBookmarks() {
  auto make = [](const char* title, const char* url) {
    grancypher::Bookmark bookmark;
    bookmark.title = title;
    bookmark.url = url;
    return bookmark;
  };
  return {make("主页", kHomeUrl), make("共斗", kRaidUrl),
          make("救援", kAssistUrl)};
}

}  // namespace

int WINAPI WinMain(HINSTANCE instance,
                   HINSTANCE previous_instance,
                   LPSTR command_line,
                   int show_command) {
  (void)previous_instance;
  (void)command_line;

  // 必须在最前面。CEF 的 renderer / GPU / utility 子进程跑的是同一个 exe，
  // 靠命令行参数区分；子进程在这里就返回了，不会往下走。
  const int subprocess_exit = grancypher::RunCefSubprocess(instance);
  if (subprocess_exit >= 0) {
    return subprocess_exit;
  }

  // 必须在任何窗口创建之前。Chromium 是 Per-Monitor V2，外壳不一致的话
  // 嵌入后的画面会被 DWM 当低 DPI 内容拉伸，整个游戏变糊。
  ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  // WIC（皮肤 PNG 解码）与 CEF 都需要 COM。
  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  WNDCLASSEXW window_class = {};
  window_class.cbSize = sizeof(window_class);
  window_class.style = CS_HREDRAW | CS_VREDRAW;
  window_class.lpfnWndProc = &WindowProc;
  window_class.hInstance = instance;
  window_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
  window_class.hbrBackground = nullptr;  // 背景由 Direct2D 画
  window_class.lpszClassName = kWindowClass;
  if (::RegisterClassExW(&window_class) == 0) {
    return 1;
  }

  // ---- 配置 ----
  //
  // 必须在建窗口之前读：窗口的位置和尺寸就是从这里来的（功能 A2）。
  // 数据目录沿用旧版布局 <LocalAppData>/Grancypher/Profiles/Default，
  // 这样旧版的登录态、书签、设置能直接被新外壳读到。
  const std::wstring profile_directory =
      grancypher::ProfileManager::DefaultDataDirectory()
          .Append(FILE_PATH_LITERAL("Profiles"))
          .Append(FILE_PATH_LITERAL("Default"))
          .value();

  grancypher::AppSettings settings;
  {
    const std::wstring settings_path = profile_directory + L"\\settings.json";
    std::string load_error;
    auto loaded = grancypher::LoadSettings(base::FilePath(settings_path),
                                           &load_error);
    if (loaded.has_value()) {
      settings = std::move(*loaded);
      Log("已读取配置: " + Narrow(settings_path));
    } else {
      // 读不到不算失败：旧版第一次启动也是这样，全用默认值。
      Log("读取配置失败，使用默认值: " + load_error);
    }
  }

  // ---- 书签 ----
  //
  // 0.3.5 起书签搬到了 bookmarks.json，settings.json 里通常没有。
  // 优先 bookmarks.json；没有就用 settings 里的（旧格式迁移过来的）；
  // 再没有就用旧版那三条默认书签。
  std::vector<grancypher::Bookmark> bookmarks;
  {
    const std::wstring bookmarks_path = profile_directory + L"\\bookmarks.json";
    std::string load_error;
    auto loaded = grancypher::LoadBookmarks(base::FilePath(bookmarks_path),
                                            &load_error);
    if (loaded.has_value()) {
      bookmarks = std::move(*loaded);
      Log("已读取书签 " + std::to_string(bookmarks.size()) + " 条: " +
          Narrow(bookmarks_path));
    } else if (!settings.bookmarks.empty()) {
      bookmarks = settings.bookmarks;
      Log("已从 settings.json 读取书签 " +
          std::to_string(bookmarks.size()) + " 条");
    } else {
      bookmarks = DefaultBookmarks();
      Log("没有书签数据，使用默认书签");
    }
  }

  // ---- 窗口几何 ----
  grancypher::WindowGeometry geometry =
      grancypher::RestoreWindowGeometry(settings, 1360, 900);
  Log("窗口几何 " + std::to_string(geometry.x) + "," +
      std::to_string(geometry.y) + " " + std::to_string(geometry.width) + "x" +
      std::to_string(geometry.height));

  // 无边框：WS_POPUP + WS_THICKFRAME 才能同时拿到 DWM 阴影和缩放热区，
  // 非客户区在 WM_NCCALCSIZE 里被裁成零，标题栏完全由我们自己画。
  const DWORD style = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX |
                      WS_MAXIMIZEBOX | WS_CLIPCHILDREN;

  HWND window = ::CreateWindowExW(
      /*dwExStyle=*/0, kWindowClass, kWindowTitle, style, geometry.x,
      geometry.y, geometry.width, geometry.height, /*hWndParent=*/nullptr,
      /*hMenu=*/nullptr, instance, /*lpParam=*/nullptr);
  if (window == nullptr) {
    return 1;
  }
  ::ShowWindow(window, show_command);
  ::UpdateWindow(window);

  ShellState* state = StateOf(window);
  if (state == nullptr) {
    return 1;
  }

  state->settings = std::move(settings);
  state->profile_directory = profile_directory;
  state->bookmarks.Reset(std::move(bookmarks));

  // 书签栏显隐。Floating 模式是旧版的独立浮窗，外壳还没做，先不占位置。
  state->renderer.SetBookmarksVisible(state->settings.bookmark_bar_mode !=
                                      grancypher::BookmarkBarMode::kFloating);
  RefreshBookmarks(state);

  // 观察者必须在建内核之前挂上：页面脚本在 document-start 就会尝试上报
  // 第一帧尺寸，晚一步挂就会丢掉那次测量。
  grancypher::SetPageMessageObserver(state);

  grancypher::CefHostConfig config;
  config.cache_directory = profile_directory;
  config.log_file = ExecutableDirectory() + L"cef_internal.log";
  config.home_url =
      state->settings.home_url.empty() ? kHomeUrl : state->settings.home_url;
  // 注入脚本要读的配置。渲染进程拿不到 AppSettings，只能从这里过去。
  config.auto_crop_game_content =
      state->settings.auto_crop_game_content_on_page_load;
  config.element_dragging_enabled = state->settings.element_dragging_enabled;
  config.context_menus_disabled = state->settings.context_menus_disabled;
  config.hide_page_scrollbars = state->settings.hide_page_scrollbars;
  // 这台开发机是虚拟机、没有可用 GPU，CEF 的 GPU 进程会反复崩
  // （"Failed to create shared context for virtualization"），
  // 崩了画面就合成不出来。用环境变量切换，正式发行版默认走硬件加速。
  wchar_t gpu_flag[8] = {};
  const DWORD gpu_len =
      ::GetEnvironmentVariableW(L"GRANCYPHER_DISABLE_GPU", gpu_flag, 8);
  config.disable_gpu = (gpu_len > 0 && gpu_flag[0] == L'1');
  config.no_sandbox = true;
  // 扩展加载要走 browser 级 CDP，必须开调试端点。端口动态挑，避免撞上
  // Windows 的保留区间（本机实测 9323–9422，见 docs/09）。
  config.remote_debugging_port = grancypher::PickFreePort();
  if (config.remote_debugging_port == 0) {
    config.remote_debugging_port = 9222;  // 挑不到就退回固定端口
  }

  Log("内核数据目录: " + Narrow(profile_directory));
  Log("调试端口: " + std::to_string(config.remote_debugging_port));
  SetStatus(window, L"正在启动内核…");

  std::string error;
  if (!grancypher::InitializeCef(instance, config, &error)) {
    Log("CEF 初始化失败: " + error);
    ::MessageBoxA(window, error.c_str(), "内核初始化失败", MB_ICONERROR);
    ::DestroyWindow(window);
    ::CoUninitialize();
    return 1;
  }

  const grancypher::ShellLayout& layout = LayoutOf(state);
  if (!grancypher::CreateCefBrowser(window,
                                    ToPixels(layout.game, state->scale),
                                    config, &error)) {
    Log("创建内核失败: " + error);
    ::MessageBoxA(window, error.c_str(), "创建内核失败", MB_ICONERROR);
    grancypher::ShutdownCef();
    ::DestroyWindow(window);
    ::CoUninitialize();
    return 1;
  }

  HWND browser_window = WaitForBrowserWindow(20000);
  if (browser_window == nullptr) {
    Log("20 秒内内核窗口没有出现");
    SetStatus(window, L"内核窗口未出现");
  } else {
    Log("内核窗口已就绪");
    SetStatus(window, L"内核已就绪 · CEF");
    // 键盘输入直接进游戏。
    ::SetFocus(browser_window);

    // 内核就绪之后再装扩展：CDP 端点要等 CEF 起来才有，
    // 而且这时候页面已经在加载了，扩展能赶上首帧。
    // 这里是异步的——加载过程跑在工作线程上（见 docs/09 的坑二）。
    if (!state->settings.extension_folders.empty()) {
      state->extensions.LoadAsync(config.remote_debugging_port,
                                  state->settings.extension_folders);
    }
  }

  grancypher::RunCefMessageLoop();

  // CefRunMessageLoop 返回时 browser 已经全部关闭，可以安全销毁窗口。
  if (::IsWindow(window)) {
    ::DestroyWindow(window);
  }
  grancypher::ShutdownCef();

  Log("已退出");
  ::CoUninitialize();
  return 0;
}
