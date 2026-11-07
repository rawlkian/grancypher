// Copyright 2026 Grancypher. All rights reserved.
//
// 窗口整体透明度（A5）。
//
// ===========================================================================
// 为什么用分层窗口，而不是给每个控件画半透明
// ===========================================================================
//
// 要让游戏画面一起变淡，只能改**整个顶层窗口**的 alpha。Qt 的
// `setWindowOpacity` 在 Windows 上就是加 `WS_EX_LAYERED` +
// `SetLayeredWindowAttributes(LWA_ALPHA)`，和旧版 C# 掉的
// `WindowInterop.SetOpacity`（`Interop/WindowInterop.cs`）是同一组 API。
//
// 区别要分清：第二节那个「分层窗口画不出原生子窗口」的坑说的是
// `WA_TranslucentBackground`（创建时就是带 alpha 的逐像素分层窗口）。
// `LWA_ALPHA` 只给窗口整体乘一个常量 alpha，不换表面格式。CEF 的渲染子窗口
// 是否参与这次合成，取决于 DWM 对 DirectComposition 子窗口的处理；旧版对
// 挂着 WebView2 的主窗口做过同样的事并作为功能发布，所以按同一路径实现。
// 本机是无显示器会话（桌面截图全黑、BitBlt 失败），像素级验证做不了，
// 见 docs/10 第二十五节「验证到哪一步」。
//
// ===========================================================================
// 取值范围
// ===========================================================================
//
// 和旧版一致：0.35 ~ 1.0，步进 0.1，落盘保留两位小数。低于 0.35 就基本
// 看不清内容了，旧版也是在这里夹住的。
//
// 低占用模式开着时一律按 1.0 生效（设置里存的偏好不动，关掉模式就回来），
// 连带的透明度快捷键也会空转——见 low_usage.h。

#ifndef GRANCYPHER_HOST_WINDOW_OPACITY_H_
#define GRANCYPHER_HOST_WINDOW_OPACITY_H_

#include <QPointer>
#include <QWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>
#include <vector>

#include "grancypher/host/low_usage.h"

namespace grancypher {

// 0.35 = 最淡，1.0 = 不透明。四舍五入到两位小数，和 settings.json 里的
// 存储精度一致。
inline constexpr double kMinWindowOpacity = 0.35;

inline double NormalizeWindowOpacity(double value) {
  if (!(value > 0.0)) {
    // NaN 或 0：当成最淡，而不是把窗口弄成完全看不见。
    return kMinWindowOpacity;
  }
  return std::clamp(std::round(value * 100.0) / 100.0, kMinWindowOpacity, 1.0);
}

// 需要跟主窗口同步透明度的窗口（书签管理器、悬浮书签栏、设置窗口）。
// 旧版在 `RefreshAppearance()` 里逐个刷这几扇窗口，这里换成登记表：
// 任何一次 ApplyWindowOpacity 都会把表里的窗口一起刷成同一个值。
inline std::vector<QPointer<QWidget>>& TrackedOpacityWindows() {
  static std::vector<QPointer<QWidget>> windows;
  return windows;
}

inline void TrackWindowOpacity(QWidget* window) {
  if (window == nullptr) {
    return;
  }
  for (const QPointer<QWidget>& tracked : TrackedOpacityWindows()) {
    if (tracked == window) {
      return;
    }
  }
  TrackedOpacityWindows().emplace_back(window);
}

// 不跟着 setWindowOpacity 走的窗口用钩子：地址栏悬浮窗自己要用
// windowOpacity 做淡入淡出的中间值，得知道「基准值」是多少，否则显隐
// 动画结束会把它拉回 100%。钩子和宿主对象一起失效（QPointer）。
struct WindowOpacityHook {
  QPointer<QObject> owner;
  std::function<void(double)> apply;
};

inline std::vector<WindowOpacityHook>& WindowOpacityHooks() {
  static std::vector<WindowOpacityHook> hooks;
  return hooks;
}

inline void AttachWindowOpacityHook(QObject* owner,
                                    std::function<void(double)> hook) {
  if (owner == nullptr || !hook) {
    return;
  }
  WindowOpacityHooks().push_back(WindowOpacityHook{owner, std::move(hook)});
}

// 透明度 < 1 会把窗口变成 WS_EX_LAYERED，系统材质在分层窗口上不生效，
// 表面必须退回不透明渐变；回到 100% 时再把材质挂回去。系统材质那边
// 靠这个钩子重算，不直接依赖 window_opacity 的实现细节。
inline std::vector<std::function<void()>>& SurfaceRefreshHooks() {
  static std::vector<std::function<void()>> hooks;
  return hooks;
}

inline void AttachSurfaceRefreshHook(std::function<void()> hook) {
  if (hook) {
    SurfaceRefreshHooks().push_back(std::move(hook));
  }
}

// 最后一次应用的值。新开的窗口（设置、书签管理器、关于、小对话框）
// 建出来时用它对齐，不会出现「主窗口 80%、新弹窗 100%」的瞬间。
inline double& LastWindowOpacity() {
  static double value = 1.0;
  return value;
}

// 应用到某个顶层窗口，返回真正生效的值（已归一化）。登记过的其他窗口
// 一起去掉已销毁的项后同步。
inline double ApplyWindowOpacity(QWidget* window, double value) {
  // 低占用模式：整窗 alpha 混合是分层窗口（WS_EX_LAYERED + LWA_ALPHA）的固定
  // 开销，窗口每重画一次就要把整张表面重新合成一遍。模式开着时这里一律按
  // 100% 应用，所以任何调用方（包括新开窗口自己读设置值）都不会漏掉这个规则。
  const double next = NormalizeWindowOpacity(LowUsageMode() ? 1.0 : value);
  LastWindowOpacity() = next;
  if (window != nullptr) {
    window->setWindowOpacity(next);
  }
  std::vector<QPointer<QWidget>>& tracked = TrackedOpacityWindows();
  for (size_t i = 0; i < tracked.size();) {
    QWidget* other = tracked[i].data();
    if (other == nullptr) {
      tracked.erase(tracked.begin() + static_cast<ptrdiff_t>(i));
      continue;
    }
    if (other != window) {
      other->setWindowOpacity(next);
    }
    ++i;
  }
  std::vector<WindowOpacityHook>& hooks = WindowOpacityHooks();
  for (size_t i = 0; i < hooks.size();) {
    if (hooks[i].owner.isNull()) {
      hooks.erase(hooks.begin() + static_cast<ptrdiff_t>(i));
      continue;
    }
    hooks[i].apply(next);
    ++i;
  }
  for (const auto& hook : SurfaceRefreshHooks()) {
    hook();
  }
  return next;
}

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_WINDOW_OPACITY_H_
