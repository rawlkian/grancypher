// Copyright 2026 Grancypher. All rights reserved.
//
// 进程内 CEF 内核。
//
// 为什么从「外部 chrome.exe + CDP」换成「进程内 libcef.dll」：
//
//   * 跨平台。CEF 在 Windows / macOS / Linux 上都是同一个 API，
//     外壳每平台重写，内核这一层不用重写。
//   * 通信从 CDP over WebSocket 变成直接 C++ 调用。请求拦截
//     （CefResourceRequestHandler）能做的事，CDP 做不了或要绕。
//   * 少一个进程边界，少一堆「等窗口出现」「找窗口类名」的脆弱逻辑。
//
// 关键事实（已实测，见 docs/06-cef-runtime-choice.md）：
//
//   * runtime_style = CEF_RUNTIME_STYLE_CHROME + SetAsChild(父窗口)
//     是官方支持的配置（include/internal/cef_types_runtime.h 原文）。
//   * 这样建出来的内核窗口是真正的 Chrome_WidgetWin_1 子窗口，
//     **内容区 inset = 0**——没有 Chrome 自绘标题栏。
//     所以外部 chrome.exe 那套「顶出去 + 容器裁剪」在这里完全不需要。
//   * chrome runtime 永远不支持 windowless rendering（CEF 在
//     SetAsWindowless 里硬编码切回 ALLOY）。这条决定了「逐像素异形」
//     只能靠外壳贴图，不能靠 OSR——正好与当前需求一致。

#ifndef GRANCYPHER_HOST_CEF_HOST_H_
#define GRANCYPHER_HOST_CEF_HOST_H_

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

// CefRefPtr 与 CefBrowser 的完整定义都要在这里可见：CurrentBrowser()
// 返回 CefRefPtr<CefBrowser>，调用方紧接着就会调 ->GetHost()，
// 只前向声明会让每个调用方都得自己再 include 一遍。
#include "include/cef_browser.h"

#include "grancypher/host/page_script.h"

namespace grancypher {

class DevToolsChannel;
class PageBridge;

struct CefHostConfig {
  std::string locale = "zh-CN";
  // 内核 profile 数据目录（Cookies / localStorage / 设置）。沿用旧版布局
  // <LocalAppData>/Grancypher/Profiles/Default，这样旧版的登录态能直接读到。
  // HTTP / 代码缓存另由 --disk-cache-dir 指向独立缓存目录（E5）。
  std::wstring cache_directory;

  // 内核日志文件（CEF 自己写的，不是外壳日志）。
  std::wstring log_file;

  // 首页。
  std::string home_url = "https://game.granbluefantasy.jp/";

  // 关掉 GPU 硬件加速。
  //
  // 这台开发机是虚拟机，没有可用 GPU，CEF 的 GPU 进程会反复崩：
  //   "Failed to create shared context for virtualization"
  // 崩了以后画面合成不出来，窗口在屏幕上就是空的。
  // 正式发行版应当按实际环境探测后决定，默认保持开启。
  bool disable_gpu = false;
  std::string graphics_adapter_id;

  // 关沙箱。开发期开着方便调试；正式发行必须关掉这个开关（即启用沙箱）。
  bool no_sandbox = true;

  // CEF 的 external_message_pump 开关。必须保持关闭。
  //
  // 它和「谁来驱动泵」不是一回事。两个外壳都由宿主驱动泵（Win32 直接跑
  // CefRunMessageLoop，Qt 用 QTimer 调 CefDoMessageLoopWork），而这个开关
  // 换掉的是泵本身：打开后 CEF 会把 UI 线程的 MessagePumpForUI 换成
  // MessagePumpExternal。
  //
  // MessagePumpExternal::DirectRunWork() 只在「没有立即任务、也没有延迟
  // 任务」时才调 Delegate::DoIdleWork()；浏览器 UI 线程几乎总有定时器这类
  // 延迟任务，于是 idle work 实际上永不执行。原生 MessagePumpForUI 的
  // DoRunLoop() 是「没立即任务就跑 idle work」，睡前一定会调到。
  //
  // 后果不只是性能：SequenceManagerImpl::OnIdle() 收不到调用，
  // base::CurrentUIThread::RegisterOnNextIdleCallback() 注册的回调就永不
  // 触发。Chrome 自动填充弹层正卡在这里——AcceptSuggestion() 要等
  // NextIdleBarrier 翻成 true（弹层画完后注册的 next-idle 回调），否则
  // 点击/回车全被静默丢弃，鼠标悬停的预览却是另一条不受门控的路径，所以
  // 表现为「能预览、点不下去」。上游 chromiumembedded/cef#4332 记录了同一
  // 现象，截至 CEF 156 仍未修。
  //
  // 关掉它不影响 CefDoMessageLoopWork()：那个 API 只要求
  // multi_threaded_message_loop == 0，文档里的 external_message_pump 只是
  // 「推荐搭配」；关闭后 UI 线程仍是主线程，回调线程语义不变。
  bool external_message_pump = false;

  // CDP 调试端口。0 = 不开。
  // 旧版靠 CDP 的 Extensions.loadUnpacked 装扩展，这个口留着方便对比调试。
  int remote_debugging_port = 0;

  // 允许 CDP 的扩展调试接口（Extensions.loadUnpacked 需要）。
  bool enable_extension_debugging = true;

  // 页面加载后自动裁切游戏内容（A8）。
  //
  // 只是把开关传给渲染进程的注入脚本，决策仍在宿主侧做——脚本只负责
  // 「测量 + 上报」，窗口要不要改宽度由外壳决定。
  bool auto_crop_game_content = false;

  // 允许拖拽页面元素（A13）。
  bool element_dragging_enabled = false;

  // 禁用页面弹出的右键菜单。默认禁用，和旧版一致。
  bool context_menus_disabled = true;

  // 隐藏页面滚动条（A13）。每次主框架加载完成都会重新应用一次——
  // Emulation 域的状态不保证跨导航存活。
  bool hide_page_scrollbars = false;

  // 由 core/kernel_command_line 拼好的开关，原样交给内核。
  //
  // 每项形如 "--proxy-server=http://127.0.0.1:7890"。
  // 这里不解析语义，只做「拆成 name / value 再 AppendSwitch」这一件事，
  // 具体该不该加由 BuildKernelSwitches 决定（那里有单测覆盖）。
  std::vector<std::string> extra_switches;
};

// 子进程分发。
//
// 必须在 WinMain 最开头、任何 CEF 调用之前调用。CEF 的 renderer / GPU /
// utility 子进程跑的是同一个 exe，靠命令行参数区分。返回值 >= 0 表示
// 本进程是子进程，应当立刻以该值退出。
int RunCefSubprocess(HINSTANCE instance);

// 初始化 CEF。只能调一次，且必须在创建 browser 之前。
bool InitializeCef(HINSTANCE instance,
                   const CefHostConfig& config,
                   std::string* error);

// 在 parent 的 bounds（**物理像素**）里创建 Chrome 风格的 browser。
//
// 创建是异步的：函数返回时窗口还没建出来。等 CefBrowserWindow() 非空
// 之后再布局。
bool CreateCefBrowser(HWND parent,
                      const RECT& bounds,
                      const CefHostConfig& config,
                      std::string* error);

// 游戏窗口静音（A14）。
//
// 只作用于主 browser（游戏页面）。扩展 popup / 侧栏是工具界面，不跟着静音
// ——旧版 BrowserAudioService 也只登记 BrowserPane（游戏窗口）。
//
// 没有 browser 时先记下期望值，OnAfterCreated 里补应用；建好之后立即生效，
// 不用刷新页面。返回值是实际生效后的状态（没有 browser 时等于期望值）。
bool SetGameAudioMuted(bool muted);

// 当前主 browser 的静音状态（CefBrowserHost::IsAudioMuted）。没有 browser
// 时返回最近一次设置的值。
bool IsGameAudioMuted();
void SetGameScrollbarTheme(bool dark);

// ===========================================================================
// 地址栏（Chrome 风格工具栏）需要的东西
// ===========================================================================

// 一次「浏览器状态快照」。地址栏据此刷新输入框文字和前进/后退可用性。
//
// 为什么是快照而不是几个独立的 setter：这三项是**一起变**的（一次导航会
// 同时改 URL、标题、前进后退可用性），分开传会让界面出现「URL 已更新但
// 后退按钮还是灰的」这种中间态。
struct BrowserState {
  std::string url;
  std::string title;
  bool loading = false;
  bool can_go_back = false;
  bool can_go_forward = false;
};

// 状态变化回调。**UI 线程**调用，回调里可以直接碰控件。
//
// 触发点：主框架地址变化、标题变化、加载状态变化、导航完成后。
void SetBrowserStateCallback(std::function<void(const BrowserState&)> callback);

// 把用户输入的文本变成可导航的 URL。
//
//   * 带 scheme（`https://…`、`about:…`、`chrome-extension://…`）→ 原样；
//   * 看起来像域名（有 `.`、无空格）→ 补 `https://`；
//   * 其余 → 当搜索词，走 Bing。
//
// 返回空串表示输入为空。
std::string NormalizeUserUrl(const std::string& text);

// 导航到 |url|（内部会先 NormalizeUserUrl）。失败返回 false。
bool NavigateTo(const std::string& url);

// 内核窗口句柄。还没建出来时返回 nullptr。
HWND CefBrowserWindow();
// 主 browser。还没建出来时返回空。
//
// 给上层用的入口：CDP 通道、JS 注入、导航控制都挂在这上面。返回裸
// CefRefPtr 而不是全局变量，是为了让调用方显式持有引用——内核随时可能
// 因为页面跳转而换 browser。
CefRefPtr<CefBrowser> CurrentBrowser();

// 进程内 CDP 通道。主 browser 建好之后才非空，browser 关闭前会失效。
// 生命周期由 cef_host 管，调用方只借指针用，不要存。
DevToolsChannel* CdpChannel();
// UI-thread snapshot; browser-level diagnostics must run off the UI thread.
int BrowserDebugPort();

// 页面 → 宿主的消息通道（window.cefQuery）。同样由 cef_host 管生命周期。
// 主 browser 建好之后才非空。
PageBridge* PageChannel();

// 让页面重新量一次游戏内容宽度并回报，回报会走 PageMessageObserver。
//
// |force| = true 忽略「自动裁切」开关和防抖死区——手动适配按钮（A10）、
// 用户点 Size 档位（A9）都走这条。页面没装脚本 / 不是游戏页时什么也不发生。
void RequestGameFit(bool force);

// 隐藏 / 显示页面滚动条（A13）。
//
// CDP + 仅隐藏时的样式兜底（CEF 156 的原生悬浮条仍会绘制）。
// 不改 overflow，显示时移除兜底，保留内核原生悬浮样式和页面布局。
void SetScrollbarsHidden(bool hidden);

// 开关页面的元素拖动（设置里「禁用元素拖动」的反向开关）。
//
// 立即对所有框架生效，并记住最新值供后续导航使用；browser 创建前调用也有效。
void SetElementDraggingEnabled(bool enabled);

// 禁用 / 恢复页面弹出的右键菜单。
//
// 同样立即生效并记住最新值供后续导航使用。
void SetContextMenusDisabled(bool disabled);
enum class GameFitMode;
bool SetGameFitMode(GameFitMode mode);

// 主框架每次加载完成时回调一次（在 CEF 的 UI 线程上，也就是主线程）。
//
// 给「扩展加载」用：Extensions.loadUnpacked 需要内核的 CDP 端点已经起来，
// 而端点要等第一个 browser 建好。挂在 OnLoadEnd 上比定时器猜时间可靠。
// 传空函数可以注销。
void SetMainFrameLoadedCallback(std::function<void()> callback);

// 页面内按键的快捷键拦截。
//
// 为什么不能只用 Qt 的 QShortcut：游戏区是 CEF 的原生子窗口，键盘事件直接
// 进渲染进程，根本不经过 Qt 的事件派发，QShortcut 收不到。必须在
// CefKeyboardHandler::OnPreKeyEvent 里拦。
//
// |handler| 收到的是 "Ctrl+R" 这种手势字符串（格式与 QKeySequence 一致，
// 也就是设置界面里 ElaKeyBinder 存的那个）。返回 true 表示已处理，
// 这个键不会再传给页面。传空函数可以注销。
void SetKeyboardShortcutHandler(
    std::function<bool(const std::string& gesture)> handler);

// 游戏浏览器获得焦点时回调（UI 线程）。参数是窗格号：0 主窗格，1 副窗格。
//
// 为什么需要：游戏区是 CEF 的原生子窗口，鼠标事件直接进渲染进程，Qt 收
// 不到那里的点击。扩展 popup（F4）要「点别处就收起」，唯一可靠的信号是
// 焦点变化：popup 打开时主动把焦点交给它自己的浏览器，之后用户点游戏区，
// 焦点必然回到某个游戏窗格，OnGotFocus 就是那次点击。
//
// 旧版 popup 是顶层窗口，靠 Activated 的 Deactivated 关闭
// （Services/BrowserPopupService.cs）；这条回调补的是同一个场景在
// 「popup 变成主窗口子控件」之后的等价触发点。传空函数可以注销。
void SetGameFocusCallback(std::function<void(int pane)> callback);

// ===========================================================================
// FedCM（浏览器账户确认弹窗）
// ===========================================================================
//
// 旧版用 WebView2 的 `FedCm.dialogShown` / `FedCm.dialogClosed` 事件：浏览器
// 自己弹出账户确认框时把窗口临时撑宽到 1000 逻辑像素，否则确认按钮会落在
// 可视区外面。这里走同一条 CDP 域（进程内 DevToolsChannel），语义一一对应。
//
// |callback| 在 UI 线程调用：pane 0 主窗格 / 1 副窗格；visible=true 表示该
// 窗格上的确认弹窗出现，false 表示关闭。分屏时两侧各自独立上报，调用方
// 要等最后一个关掉才收回窗口。传空函数可以注销。
void SetIdentityDialogCallback(
    std::function<void(int pane, bool visible)> callback);

// 临时撑宽 / 收回窗口期间，让页面忽略 resize 事件。
//
// GBF 收到 resize 会重排游戏画面，和窗口宽度的过渡打架；旧版在页面里种了
// `__grancypherIdentityResizeGuard`（见 page_script.cc），这里只负责切换它的
// active 标志。|done| 在脚本真正执行完后于 UI 线程回调——调用方要在 done 里
// 再改窗口尺寸，否则撑宽派发的 resize 会赶在守卫生效之前。没有页面可执行
// 时也会立刻回调。|done| 可以为空。
void ApplyIdentityDialogResizeGuard(bool active, std::function<void()> done);

// ===========================================================================
// 双视图分屏（A12）
// ===========================================================================
//
// 旧版的两个 BrowserPane 是**两个独立的游戏浏览器**（各自一份 WebView2，
// 同一个 profile，所以登录态共享），不是把一个页面切成两半。这里同样：
// 副窗格是一个和主窗格同构的 CEF browser，单独导航、单独刷新。
//
// 与主窗格刻意不同的地方（都有原因，别顺手改）：
//   * 扩展加载仍由主窗格编排；每个 browser 的 CDP 通道有独立会话。
//   * 挂 PageBridge 传递 window.cefQuery 的页面消息。
//     尺寸上报必须只认主窗格，否则副窗格一测量就会
//     把窗口宽度改错（GameFitController 只有一个）。
//   * 独立 CDP 通道应用滚动条隐藏；关闭左窗格时通道随 browser 提升。
//
// 「活动窗格」= 最后一次拿到焦点（或最后一次收到键盘事件）的窗格。
// 地址栏、竖栏导航、快捷键都作用于活动窗格；CDP / 扩展 / 页面测量仍属于
// 主窗格。旧版的 ActiveBrowser 也是这个语义。

// 建副窗格。|parent| / |bounds| 同 CreateCefBrowser（物理像素）。
// 异步；重复调用在已有副窗格时返回 false。
bool CreateSecondaryGameBrowser(HWND parent,
                                const RECT& bounds,
                                const CefHostConfig& config,
                                std::string* error);
// 调整副窗格位置尺寸（物理像素）。没建好时什么也不做。
void ResizeSecondaryGameBrowser(const RECT& bounds);
// 关闭副窗格（异步）。销毁完成会清空状态并回到只有主窗格。
void CloseSecondaryGameBrowser();
bool HasSecondaryGameBrowser();
CefRefPtr<CefBrowser> SecondaryGameBrowser();
// 副窗格销毁完成（UI 线程）。外壳在这里移除副视口控件——不能在调用
// CloseSecondaryGameBrowser 之后立刻删父窗口：CEF 的窗口还是它的子窗口。
void SetSecondaryClosedCallback(std::function<void()> callback);
// 主窗格销毁完成（UI 线程）。「关闭左/右窗口」关掉主窗格时，外壳等这个
// 回调再销毁旧视口控件（此时提升已经完成）。
void SetPrimaryClosedCallback(std::function<void()> callback);

// 设置 / 读取活动窗格。|pane| 不是 0/1 或对应窗格不存在时按主窗格处理。
void SetActiveGamePane(int pane);
int ActiveGamePane();
// 活动窗格对应的 browser。副窗格不存在时返回主 browser。
CefRefPtr<CefBrowser> ActiveGameBrowser();

// 副窗格的地址栏状态回调（URL / 标题 / 前进后退）。主窗格仍走
// SetBrowserStateCallback。
void SetSecondaryBrowserStateCallback(
    std::function<void(const BrowserState&)> callback);

// 关闭主窗格，并把副窗格提升为主窗格（A12 右键「关闭左窗口」）。
//
// 仅当副窗格存在时有效。提升在旧主窗格的 OnBeforeClose 里完成：副窗格接管
// g_browser / CDP / PageBridge，原副窗格桥先卸载，避免两个路由器挂在同一个
// browser 上。外壳侧应同时把副视口当成主视口（地址栏、自适应都改指向它）。
void ClosePrimaryGameBrowserAndPromoteSecondary();

// 调整内核窗口位置与尺寸（**物理像素**，相对 parent 客户区）。
// 内核窗口还没建出来时什么也不做——建出来后 CreateCefBrowser 给的
// bounds 就是最新的，不需要补一次。
void ResizeCefBrowser(const RECT& bounds);

// ===========================================================================
// 多外壳窗口
// ===========================================================================
//
// 同一个进程里开多个完整的 Grancypher 窗口（旧版「在新窗口中打开」）。
// 为什么只能在**进程内**开：CEF 156 对 root_cache_path 有独占锁，同 profile
// 的第二个进程起不来；而同一进程里的多个 CefBrowser 天然共享全局请求上下文
// （cookies / 缓存），正好就是旧版 WebView2 多窗口的语义。
//
// 每个外壳窗口有自己的主/副游戏窗格、CDP 通道、页面消息桥、地址栏状态和
// FedCM 状态；静音、滚动条、拖动、右键菜单这些开关属于进程，所有窗口共用。
//
// 本文件里其余不带窗口参数的 API 都作用于**活动窗口**（最后一个拿到输入
// 焦点 / 被外壳激活的窗口），保持单窗口调用方的用法不变。

using ShellWindowId = uint64_t;

// 一个窗口的回调集合。全部在 UI 线程调用。
//
// 每个窗口各注册一份：cef_host 内部把当前处理事件所属窗口的全局状态换上，
// 所以回调触发时一定是它自己的窗口。
struct ShellWindowCallbacks {
  std::function<void(const BrowserState&)> primary_state;
  std::function<void(const BrowserState&)> secondary_state;
  // 该窗口的主 / 副窗格已彻底销毁。外壳等这个回调再删承载视口的控件。
  std::function<void()> primary_closed;
  std::function<void()> secondary_closed;
  std::function<void(int pane, bool visible)> identity_dialog;
  std::function<void(int pane)> game_focus;
};

// 为新外壳窗口建主浏览器。返回值是窗口 id（0 表示失败）。异步创建，
// 建好后会调用该窗口注册的回调。
ShellWindowId CreateShellWindowBrowser(HWND parent,
                                       const RECT& bounds,
                                       const CefHostConfig& config,
                                       std::string* error);
// 注册回调。可以在 CreateShellWindowBrowser 之前调用（外壳拿到 id 之后
// 立刻注册，保证首屏事件不丢），窗口关闭后自动失效。
void SetShellWindowCallbacks(ShellWindowId window,
                             ShellWindowCallbacks callbacks);

// 外壳窗口被激活 / 用户点进来了。之后的「不带窗口参数」的 API 都指向它。
void ActivateShellWindow(ShellWindowId window);
// 当前活动窗口；没有窗口时返回 0。
ShellWindowId ActiveShellWindow();
// 窗口是否还在（浏览器已创建且尚未销毁完成）。
bool IsShellWindowOpen(ShellWindowId window);

void ResizeShellWindowBrowser(ShellWindowId window, const RECT& bounds);
// 关闭整个窗口：先关它的网页弹窗和副窗格，再关主窗格；每步都等
// OnBeforeClose 回来。销毁完成触发 primary_closed。
void CloseShellWindow(ShellWindowId window);

CefRefPtr<CefBrowser> ShellWindowBrowser(ShellWindowId window);
// 该窗口**活动窗格**的浏览器：分屏时按该窗口的窗格焦点选，单窗格就是主浏览器。
CefRefPtr<CefBrowser> ShellWindowGameBrowser(ShellWindowId window);
// 该窗口**活动窗格**浏览器的开发者工具（DevTools）窗口开关：已开着就关，
// 关着就打开。返回切换后的状态，true = 已打开。对应旧版的 F12 和
// 「更多 → 开发者工具」。必须在 UI 线程调用——Qt 主循环就是 CEF 的消息泵
// （见 PumpCefMessageLoop），外壳的快捷键回调本来就跑在这条线程上。
bool ToggleShellWindowDevTools(ShellWindowId window);
// 活动窗格的历史导航：offset=-1 后退，+1 前进。返回 false 表示没有活动
// 浏览器或那个方向没有历史。原因见 cef_host.cc 的定义处。
bool ShellNavigateHistory(ShellWindowId window, int offset);
// 主游戏浏览器的原生窗口句柄；窗口还没建好时返回 nullptr。
HWND ShellWindowHandle(ShellWindowId window);

// 该窗口的副窗格。返回 false 表示没建 / 已存在 / 内核未初始化。
bool CreateShellWindowSecondary(ShellWindowId window,
                                HWND parent,
                                const RECT& bounds,
                                const CefHostConfig& config,
                                std::string* error);
void ResizeShellWindowSecondary(ShellWindowId window, const RECT& bounds);
void CloseShellWindowSecondary(ShellWindowId window);
bool ShellWindowHasSecondary(ShellWindowId window);
void ClosePrimaryShellWindowAndPromoteSecondary(ShellWindowId window);
void SetShellWindowActivePane(ShellWindowId window, int pane);
void RequestShellWindowGameFit(ShellWindowId window, bool force,
                               bool from_window_drag = false);
void ApplyShellWindowIdentityDialogGuard(ShellWindowId window,
                                         bool active,
                                         std::function<void()> done);

// ===========================================================================
// 辅助浏览器（扩展的 popup / 侧边栏）
// ===========================================================================
//
// Chrome 的扩展 popup 和 side panel 都是**浏览器 UI**：由 browser 进程在
// 浏览器窗口里建一个气泡 / 一条侧栏。CEF 的 CHROME + SetAsChild 模式下没有
// 浏览器 UI（我们只有一个挂在外壳里的原生子窗口），实测：
//
//   * `chrome.action.openPopup()` → 返回成功，但只多出一个**空白**的
//     Chrome_WidgetWin，内容不渲染；
//   * `chrome.sidePanel.open()`   → 返回成功，什么都不建。
//
// 所以这两块 UI 只能由**外壳自己**做：再开一个 CEF 浏览器，指向
// `chrome-extension://<id>/popup.html`，挂在一个 Qt 原生子窗口上，
// 位置由外壳摆。它和主 browser 的关系只有「同一个进程」——
// 不共享 CDP 通道、不共享页面消息桥、不参与地址栏状态，
// 因为这些全局状态全部属于主 browser（见 AuxClient 的注释）。
//
// |parent| 是 Qt 控件的 `winId()`（原生子窗口的父）。|bounds| 是**物理像素**，
// 相对 parent 客户区。|take_focus| 为 true 时浏览器建好就把键盘焦点拿过来
// ——扩展 popup 需要（否则焦点一直留在主浏览器，「点游戏区」不会产生焦点
// 变化，外壳也就收不到收起信号）；侧边栏不需要，不该抢焦点。
// |on_closed| 在浏览器销毁后回调一次（UI 线程）。返回 0 表示失败。
// |show_status_bubble| 控制内核的「链接悬停地址气泡」。Chrome 风格的 CEF 默认
// 开着它，但 Chrome 自己不在 action popup / side panel 里画——扩展界面传 false。
using AuxBrowserId = int;
AuxBrowserId CreateAuxBrowser(void* parent, const RECT& bounds,
                              const std::string& url,
                              std::function<void()> on_closed,
                              bool take_focus = false,
                              std::function<void(int, int)> on_resize = {},
                              std::function<void()> on_ready = {},
                              bool show_status_bubble = true);
// 调整位置尺寸（物理像素）。id 失效时什么也不做。
void ResizeAuxBrowser(AuxBrowserId id, const RECT& bounds);
// 关闭并释放。异步，销毁完成会触发 CreateAuxBrowser 的 on_closed。
void CloseAuxBrowser(AuxBrowserId id);
bool HasPendingAuxBrowserClosures();
void FocusAuxBrowser(AuxBrowserId id);
void NavigateAuxBrowser(AuxBrowserId id, const std::string& url);
void SetAuxBrowserStyleScript(AuxBrowserId id, const std::string& script);
void SetAuxBrowserConsoleHandler(AuxBrowserId id, std::function<void(const std::string&)> handler);

// 扩展界面页（外壳自己开的 popup / 侧栏）每**开始加载**一次就回调一次：初次
// 打开、用户重载、页内导航都算。UI 线程调用。
//
// 宿主要它干嘛：赶在这个页面把扩展后台叫醒之前，把「当前页面」垫片投进后台。
// MV3 的后台三十秒就停，而它睁眼的第一句就是「用户现在在看哪个网页」——那一拍
// 内核答的是弹窗自己那个标签页，篡改猴菜单上「没有访问此页面的权限」就是这么
// 来的（见 extension_badge.h 的 EnsureExtensionUiShim）。
//
// 为什么挂在「开始加载」而不是「打开界面页」：重载不重建 browser，那一次照样
// 会把后台重新叫醒一遍，而外壳这边没有任何「打开」动作发生。
//
// |ui_page_url| 形如 `chrome-extension://<id>/action.html`；|current_page_url|
// 是这一刻活动窗格在看的网页（空串 = 说不准，垫片自己按活动标签页挑）。
//
// **回调里只许排队**：browser 级 CDP 要回 UI 线程应答，在这儿同步等就是自己等
// 自己（见 extension_host.h 的「为什么必须异步」）。
void SetExtensionUiPageLoadingHandler(
    std::function<void(const std::string& ui_page_url,
                       const std::string& current_page_url)> handler);

// ===========================================================================
// 网页弹窗（window.open）的宿主窗口
// ===========================================================================
//
// 旧版在 WebView2 下把网页弹窗放进自己的 BrowserPopupWindow：独立顶层窗口、
// 自绘标题栏。这里同样不交给 CEF 建 Chrome UI 窗口，而是让外壳先建一个
// 带 Grancypher 边框的顶层窗口，CEF 再把弹窗 browser 作为它的原生子窗口
// 挂进去。
//
// 为什么必须在 OnBeforePopup 里就给出父窗口：只有让 CEF 创建这个弹窗
// browser，window.opener / postMessage 才和普通浏览器一致（Mobage 登录靠
// 它们把授权结果传回游戏页）。另一种做法是取消弹窗、宿主另建 browser，
// 但那样 opener 关系就断了。
//
// 回调全部在 UI 线程（也就是 Qt 主线程）调用。|create| 返回承载浏览器的
// 原生窗口句柄，返回 nullptr 时回落到 CEF 默认弹窗。
struct PopupWindowRequest {
  ShellWindowId window = 0;  // 发起弹窗的外壳窗口（多窗口时用来定位）
  int pane = 0;       // 发起弹窗的游戏窗格：0 主窗格，1 副窗格
  int width = 800;    // window.open features 的目标尺寸（DIP）
  int height = 600;
  std::string name;   // 目标窗口名（Mobage 是 authorize_consent_window）
  std::string url;    // 目标 URL，标题加载出来之前做兜底
};

// 弹窗窗口的几何（DIP，和 Qt 的 resize/move 同一套单位）。
//
// 外壳按弹窗身份记住用户上次摆的位置：窗口栏、战斗面板这类一开就是整天，
// 每次回到扩展请求的 360x800 就得重摆一遍。
struct PopupWindowGeometry {
  int width = 0;
  int height = 0;
  // 没记过位置时由调用方按请求尺寸居中。
  bool has_position = false;
  int x = 0;
  int y = 0;
};

struct PopupWindowHost {
  std::function<HWND(const PopupWindowRequest&)> create;
  std::function<void(HWND, int browser_id)> show;
  std::function<void(HWND, const std::string& title)> set_title;
  std::function<void(HWND)> destroy;
  std::function<std::string(const std::string& url)> extension_style_script;
  std::function<void(HWND)> loaded;
  // 几何记忆的读写。|key| 是弹窗身份（见 popup_window.cc 的 PopupGeometryKey），
  // 为空表示这一类窗口不记（非扩展页面）。restore 没命中时原样返回 |requested|。
  std::function<PopupWindowGeometry(ShellWindowId window, const std::string& key,
                                    const PopupWindowGeometry& requested)>
      restore_geometry;
  std::function<void(ShellWindowId window, const std::string& key, const PopupWindowGeometry&)>
      remember_geometry;
};

void SetPopupWindowHost(PopupWindowHost host);
bool OpenShellWindowPopup(ShellWindowId window, const std::string& url,
                          int width = 800, int height = 600);

// 宿主窗口要关了：异步关闭对应的弹窗 browser。销毁完成会回调 destroy，
// 外壳等那个回调再删窗口——父窗口不能比 CEF 子窗口先消失。
void ClosePopupBrowserWindow(HWND host_window);
void SetPopupContentZoom(HWND host_window, int percent);

// 宿主窗口尺寸变化：把弹窗 browser 对齐到相对宿主窗口客户区的 |bounds|
// （物理像素）。
void ResizePopupBrowser(HWND host_window, const RECT& bounds);

// 几何记忆：|key| 为空或没装配回调时原样返回 |requested|。
// 两个函数都在 UI 线程调用（弹窗窗口自己的回调里）。
PopupWindowGeometry RestorePopupGeometry(const std::string& key,
                                         const PopupWindowGeometry& requested,
                                         ShellWindowId window = 0);
void RememberPopupGeometry(const std::string& key,
                           const PopupWindowGeometry& geometry,
                           ShellWindowId window = 0);

// 请求关闭 browser（异步）。真正的退出在 OnBeforeClose 里触发。
void CloseCefBrowser();

// 跑 CEF 消息循环，直到 CloseCefBrowser 完成。
void RunCefMessageLoop();

// 手动驱动一次 CEF 的任务队列。
//
// 只在**还没进入** CefRunMessageLoop 之前需要：那段时间外壳自己在
// PeekMessage 泵消息，但 PeekMessage 只处理 Win32 消息，不会跑 CEF 内部的
// 任务队列，于是 OnAfterCreated 之类的回调永远不会触发（表现就是
// 「等 20 秒内核窗口没出现，然后突然出现」）。
void PumpCefMessageLoop();

// 关闭 CEF。必须在消息循环退出、browser 全部关闭之后调用。
void ShutdownCef();

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_CEF_HOST_H_
