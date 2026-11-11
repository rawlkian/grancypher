// Copyright 2026 Grancypher. All rights reserved.
//
// 最大化矩形对齐到工作区（A6 的「全屏」就是最大化）。
//
// ===========================================================================
// 症状
// ===========================================================================
//
// 主窗口最大化后，屏幕最底下压着任务栏那一条会出现一条没有内容的带子
// （深色模式下偏黑、浅色下偏白），而且肉眼在真实屏幕上也看得见。
//
// ===========================================================================
// 成因
// ===========================================================================
//
// 外壳窗口为了保住 Qt 的非分层 BitBlt 透明通道，保留了原生边框样式
// （`native_backdrop_probe.h` 里 `ApplyWindowChrome` 的注释），非客户区由
// Ela 接管 `WM_NCCALCSIZE`。问题是 Windows 算「最大化放在哪」用的是
// `WM_GETMINMAXINFO` 的默认值——整个**显示器**矩形，客户区收不收由
// NCCALCSIZE 说话。Ela 只能把客户区收回工作区（`ElaAppBar.cpp` 里
// `rgrc[0] = monitor.rcWork`），收不掉顶层 HWND 自己的矩形。
//
// 于是：客户区 = 工作区，窗口矩形 = 显示器 + 一圈边框，多出来那一条不属于
// 任何 Qt 控件，由 DWM 的默认非客户区绘制填色——就是那条带子，正好盖住任务栏。
//
// ===========================================================================
// 做法
// ===========================================================================
//
// 拦 `WM_GETMINMAXINFO`，把 `ptMaxPosition` / `ptMaxSize` 直接写成
// `MONITORINFO::rcWork`。窗口矩形 == 客户区 == 工作区，多出来的一条没了，
// 任务栏按标准最大化语义自然露出来。
//
// `ptMaxTrackSize` 不动：它限制的是普通状态下能拖到的尺寸，而 Windows 本来
// 就允许一个普通窗口比工作区大。
//
// 只管登记过的窗口（带 `GrancypherShellWindow` 属性的顶层窗口）。地址栏悬浮
// 窗、菜单、弹层没有最大化一说，不掺和进来。

#ifndef GRANCYPHER_HOST_MAXIMIZE_BOUNDS_H_
#define GRANCYPHER_HOST_MAXIMIZE_BOUNDS_H_

#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <vector>

#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QByteArray>
#include <QtCore/QVariant>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include "grancypher/host/host_log.h"

namespace grancypher {

// 已登记的顶层窗口 HWND。Qt 换过顶层 HWND（改窗口标志、DPI 变化）后旧句柄
// 会失效，靠 IsWindow + 进程号在扫描时顺手清掉。
inline std::vector<HWND>& MaximizeClampWindows() {
  static std::vector<HWND> windows;
  return windows;
}

// 命中则返回 true；扫描时顺手把已经销毁或不属于本进程的句柄摘掉。
inline bool IsMaximizeClampWindow(HWND hwnd) {
  std::vector<HWND>& tracked = MaximizeClampWindows();
  bool found = false;
  for (size_t i = 0; i < tracked.size();) {
    const HWND candidate = tracked[i];
    DWORD pid = 0;
    ::GetWindowThreadProcessId(candidate, &pid);
    const bool alive =
        ::IsWindow(candidate) && pid == ::GetCurrentProcessId();
    if (!alive) {
      tracked.erase(tracked.begin() + static_cast<ptrdiff_t>(i));
      continue;
    }
    if (candidate == hwnd) {
      found = true;
    }
    ++i;
  }
  return found;
}

class MaximizeBoundsFilter : public QAbstractNativeEventFilter {
 public:
  MaximizeBoundsFilter() {
    if (qApp != nullptr) {
      qApp->installNativeEventFilter(this);
    }
  }

  // 返回 false：改的是 lParam 指向的 MINMAXINFO 本身，消息继续交给
  // DefWindowProc，由它按改过的值摆放最大化窗口。
  bool nativeEventFilter(const QByteArray& event_type, void* message,
                         qintptr* result) override {
    static_cast<void>(result);
    if (event_type != "windows_generic_MSG" || message == nullptr) {
      return false;
    }
    const MSG* msg = static_cast<const MSG*>(message);
    if (msg->message != WM_GETMINMAXINFO || !IsMaximizeClampWindow(msg->hwnd)) {
      return false;
    }
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (!::GetMonitorInfoW(
            ::MonitorFromWindow(msg->hwnd, MONITOR_DEFAULTTONEAREST),
            &monitor)) {
      return false;
    }
    const RECT& work = monitor.rcWork;
    auto* info = reinterpret_cast<MINMAXINFO*>(msg->lParam);
    info->ptMaxPosition.x = work.left;
    info->ptMaxPosition.y = work.top;
    info->ptMaxSize.x = work.right - work.left;
    info->ptMaxSize.y = work.bottom - work.top;
    return false;
  }
};

inline MaximizeBoundsFilter* EnsureMaximizeBoundsFilter() {
  static MaximizeBoundsFilter* filter = nullptr;
  if (filter == nullptr) {
    filter = new MaximizeBoundsFilter();
  }
  return filter;
}

// 登记一扇外壳窗口；必须在它第一次 showMaximized 之前调到，否则那一次最大化
// 用的还是系统的默认值。
inline void TrackMaximizeClampWindow(QWidget* window) {
  if (window == nullptr || !window->isWindow()) {
    return;
  }
  if (!window->property("GrancypherShellWindow").toBool()) {
    return;
  }
  EnsureMaximizeBoundsFilter();
  const HWND hwnd = reinterpret_cast<HWND>(window->winId());
  for (const HWND tracked : MaximizeClampWindows()) {
    if (tracked == hwnd) {
      return;
    }
  }
  MaximizeClampWindows().push_back(hwnd);
  // 只在登记这一刻写一行。WM_GETMINMAXINFO 一次最大化里就来好几轮，Qt 查
  // 边框尺寸时也会发一条，逐条记会把日志刷成几千行。
  if (!HostLogEnabled()) return;
  char line[96];
  snprintf(line, sizeof(line), "maximize clamp registered hwnd=0x%lx",
           static_cast<unsigned long>(reinterpret_cast<uintptr_t>(hwnd)));
  AppendLogLine("win", line);
}

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_MAXIMIZE_BOUNDS_H_
