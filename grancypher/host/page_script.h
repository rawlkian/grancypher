// Copyright 2026 Grancypher. All rights reserved.
//
// 注入到游戏页面的脚本（对应旧版 PageCustomizationService）。
//
// ===========================================================================
// 为什么要整段搬旧版的 JS，而不是重写
// ===========================================================================
//
// 旧版 `PageCustomizationService.GameViewportScript` 里那 200 行 JS 不是
// 「随手写的适配逻辑」，而是**对 GBF 页面 DOM 的逆向结论**：
//
//   * `#mobage-game-container` / `#gree-game-container` / `#wrapper` 三层结构；
//   * 左侧菜单是 game 容器的**上一个兄弟节点**，宽度 40~100px 时才是菜单；
//   * Size 档位靠改 CSS `zoom` 实现，中间档会把 inline zoom **整个删掉**
//     （所以必须读 computed style，不能假设「没写就是最大档」）；
//   * Size 切换时容器可能被**整个替换**而不是改样式，所以基线不能重置；
//   * 页面加载时会自己恢复上次的 Size，那也会改 zoom，不能当成用户点了档位。
//
// 这些结论每一条都是踩出来的。重写等于重新踩一遍，而且没法验证。
// 所以这里只做**最小改写**：把 `window.chrome.webview.postMessage` 换成
// `window.cefQuery`，其余逻辑逐行保留。
//
// ===========================================================================
// 注入时机
// ===========================================================================
//
// CEF 没有 WebView2 的 `AddScriptToExecuteOnDocumentCreated`，等价物是
// `CefRenderProcessHandler::OnContextCreated`——V8 上下文刚建好、页面脚本
// 一行都还没跑的时候。这正是 `document_start` 的语义，也是隐藏 Mobage
// 左侧菜单能「不闪一下」的前提。
//
// 见 cef_host.cc 里的 RenderApp::OnContextCreated。

#ifndef GRANCYPHER_HOST_PAGE_SCRIPT_H_
#define GRANCYPHER_HOST_PAGE_SCRIPT_H_

#include <string>

#include "grancypher/core/app_settings.h"

namespace grancypher {

// 游戏页 host。脚本内部还会再判一次，这里只是给宿主做 URL 判断用。
extern const char kGameHost[];

// 注入脚本要读的配置。
//
// 这些值在**渲染进程**里生效，所以不能直接读宿主的 AppSettings——必须由
// 浏览器进程通过 CreateBrowser 的 extra_info 传过去。
struct PageScriptConfig {
  bool dark_scrollbars = false;
  bool hide_scrollbars = false;
  // 自动裁切游戏内容（A8）。脚本本身不判断这一项（它只负责测量和上报），
  // 但会把开关记到 window 上，方便调试。
  bool auto_crop = true;
  GameFitMode game_fit_mode = GameFitMode::kAutomatic;

  // 允许拖拽页面元素（A13）。false 时拦掉 dragstart。
  bool element_dragging = false;

  // 禁用页面弹出的右键菜单。默认禁用，和旧版一致：游戏里的右键菜单
  // 一旦误触就会打断操作。
  bool context_menus_disabled = true;

  // 安装身份验证对话框的 resize 守卫。
  //
  // 为什么需要：账号切换/身份验证弹窗出现时宿主会临时把窗口撑宽，
  // 关掉弹窗再收回来。这一收一放会派发 resize，GBF 收到 resize 会重排
  // 游戏画面，看起来像「关个弹窗游戏就错位了」。守卫在窗口尺寸变化期间
  // 把 resize 事件吞掉。
  bool identity_resize_guard = true;
};

// 生成 document-start 注入的完整脚本。
std::string BuildDocumentStartScript(const PageScriptConfig& config);
std::string BuildScrollbarStyleScript(bool dark);
std::string BuildScrollbarVisibilityScript(bool hidden);

// 生成「重新适配一次」的脚本。
//
// |force| = true 走 `grancypher:game-fit-now:`（忽略自动裁切开关和防抖死区），
// false 走 `grancypher:game-refit:`。
//
// 前提是 document-start 脚本已经跑过；没跑过时什么也不发生（页面不是游戏页
// 或者还没加载到）。脚本是幂等的，重复注入不会叠加定时器和监听器。
std::string BuildRefitScript(bool force, bool from_window_drag = false);
std::string BuildGameFitModeScript(GameFitMode mode);

// 运行时切换元素拖拽开关（不重载页面）。
std::string BuildElementDraggingScript(bool enabled);

// 扩展的「当前页面」垫片：把扩展眼里的「用户在看哪个页面」还给真正的网页。
//
// 内核把外壳另开的扩展界面也算成一个窗口 + 一个标签页，所以它一显示就抢走
// `lastFocusedWindow` 的活动位。实测（probe_extension_active_tab_model.py，
// 2026-11-01）：popup 和**不抢焦点的侧栏**都会抢，游戏页从活动位上掉下去。
// Tampermonkey 这类扩展判断「用户在看哪个页面」用的正是
// `tabs.query({active:true,lastFocusedWindow:true})`，于是它解析出自己
// （chrome-extension://…/popup.html），popup 当场显示「篡改猴没有访问此页面
// 的权限」。真 Chrome 里 action 气泡不是标签页、也不会成为 focused window。
//
// 装两层窄过滤，只改两类答案：
//   * 「当前页面」这一类问法（active / lastFocusedWindow / currentWindow /
//     windowId）里落在扩展界面上的那一条，换成真正的网页 tab；界面页自己的
//     tab / 窗口从 windows.getAll、getCurrent、getLastFocused 里摘掉；
//   * 关于扩展界面页的事件（onActivated / onUpdated / onFocusChanged /
//     onRemoved），Chrome 不会发，这里也不让扩展收到。
// 其余查询（比如 `tabs.query({})`）原样返回，不替扩展虚构它没问的东西。
//
// 同一段脚本里还装第二件事：`chrome.debugger.getTargets()` 的 `attached` 标志。
// 内核给网页目标恒报 attached=true（2026-11-02 受控 + 实机两份实测），太郎这种
// 先 `getTargets().some(t => t.attached) || attach(...)` 再去重的扩展因此永远跳过
// attach，接着 `sendCommand` 报 "Debugger is not attached to the tab with id: N."，
// 战斗数据（贡献度）再也不更新。这里把 page 目标的 `attached` 收成「本上下文自己
// attach 成功过的才算」，其余目标原样返回；attach / detach 仍走原生，真冲突照样
// 抛错。理由和边界写在 page_script.cc 的 `installDebugger` 里。
//
// |current_page_url| 是外壳认定的活动窗格 URL，用来在多个网页 tab（双视图）
// 里挑对那一个；对不上或为空时退化成「活动的那个非扩展界面 tab」。
//
// 投哪些上下文：
//   * 界面页（popup / 侧栏）——内核在 document-start 注入，带活动窗格 URL；
//   * service worker 和后台页——角标轮询经 CDP 每轮顺带投一次（见
//     extension_badge.cc），不带 URL 提示。界面页只是外壳看到的两种入口，背
//     后的判定逻辑（TM 的 getSelected）大多跑在 SW 里：实测 popup 里的菜单文
//     案「篡改猴没有访问此页面的权限」只在 background.js 里生成，只修界面页
//     清不掉那一行。所以两头都装。
//
// 注入的两条硬约束（都踩过，细节记在 docs/12 第六节）：
//   * 只能用 `CefV8Context::Eval`。`frame->ExecuteJavaScript` 相当于往页面塞
//     inline 脚本，扩展页的 MV3 默认 CSP（`script-src 'self'`）会整段拦掉。
//   * `OnContextCreated` 这一拍 `chrome.tabs` 还没挂上来，所以脚本自己
//     `setTimeout` 重试。装到哪一步写在 `__grancypherExtUiShimmed` 上，
//     探针读它，不靠日志（渲染进程这边没有日志通路）。
//   * 同一个上下文里只装一次（哨兵判据先于赋值）：CDP 通路会把这段反复投进
//     同一个 SW，装两遍就会把 `tabs.query` 套成两层、三层。
std::string BuildExtensionUiShimScript(const std::string& current_page_url);

// 运行时切换右键菜单拦截（不重载页面）。
std::string BuildContextMenuScript(bool disabled);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_PAGE_SCRIPT_H_
