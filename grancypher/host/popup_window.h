// Copyright 2026 Grancypher. All rights reserved.
//
// 网页弹窗（window.open）的宿主窗口。
//
// 旧版在 WebView2 下把网页弹窗放进自己的 BrowserPopupWindow：独立顶层窗口、
// 自绘标题栏、可缩放。这里照旧版做同样的东西：Grancypher 自绘的顶层窗口，
// 内容区挂一个原生子窗口承载 CEF 的弹窗 browser。
//
// 生命周期由 cef_host 驱动：
//   OnBeforePopup  → CreatePopupWindow()     建窗口（隐藏）
//   弹窗 browser 建好 → ShowPopupWindow()    显示并激活
//   页面/用户关闭    → DestroyPopupWindow()  销毁 Qt 窗口
//
// 关闭按钮不直接删 Qt 对象：先让 CEF 关掉 browser，等 OnBeforeClose 回调
// 再删——和副窗格同一套时序，避免父窗口比 CEF 子窗口先消失。

#ifndef GRANCYPHER_HOST_POPUP_WINDOW_H_
#define GRANCYPHER_HOST_POPUP_WINDOW_H_

#include <windows.h>

#include <string>

#include <QtWidgets/QWidget>

#include "grancypher/host/cef_host.h"
#include "grancypher/core/app_settings.h"

namespace grancypher {
struct TarouPopupDockState {
  TarouDockMode mode = TarouDockMode::kNone;
  bool auto_flip = true;
  QRect bookmarks;
};
struct PopupWindowOptions {
  bool tarou_panel = false;
  bool tarou_group_with_main_window = true;
  std::function<void(bool)> set_tarou_always_on_top;
  std::function<TarouPopupDockState()> tarou_docking;
};
bool ActivateTarouPopup(QWidget* owner);
bool CloseTarouPopup(QWidget* owner);
void RefreshTarouPopupDocking(QWidget* owner);
void SetTarouPopupAlwaysOnTop(QWidget* owner, bool enabled);

// 建窗口并登记。返回承载 CEF browser 的原生窗口句柄；owner 为空时返回
// nullptr（cef_host 会回落到游戏区子窗口）。
HWND CreatePopupWindow(QWidget* owner, const PopupWindowRequest& request,
                       bool always_on_top, PopupWindowOptions options = {});

// 弹窗 browser 已建好：显示、激活，并把 CEF 窗口对齐到内容区。
void ShowPopupWindow(HWND host_window);
void FinishPopupWindowLoading(HWND host_window);

// 页面标题变化（document.title）。
void SetPopupWindowPageTitle(HWND host_window, const std::string& title);

// 弹窗 browser 已销毁：关掉并释放 Qt 窗口。
void DestroyPopupWindow(HWND host_window);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_POPUP_WINDOW_H_
