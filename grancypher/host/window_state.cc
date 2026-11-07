// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/window_state.h"

#include <algorithm>

#include "grancypher/host/host_log.h"

namespace grancypher {
namespace {

constexpr int kMinWidth = 400;
constexpr int kMinHeight = 300;

// 判断窗口是否「够得着」：只要标题栏区域有足够一块落在某个工作区里，
// 用户就能抓住它拖回来。
bool IsReachable(const RECT& rect) {
  // 只看顶部 40px 的一条带子——那是标题栏所在，也是唯一能拖动的地方。
  RECT bar = rect;
  bar.bottom = rect.top + 40;

  HMONITOR monitor =
      ::MonitorFromRect(&bar, MONITOR_DEFAULTTONEAREST);
  MONITORINFO info = {};
  info.cbSize = sizeof(info);
  if (!::GetMonitorInfoW(monitor, &info)) {
    return false;
  }
  RECT overlap = {};
  if (!::IntersectRect(&overlap, &bar, &info.rcWork)) {
    return false;
  }
  // 至少露出 80x20，否则基本抓不到。
  return (overlap.right - overlap.left) >= 80 &&
         (overlap.bottom - overlap.top) >= 20;
}

}  // namespace

WindowGeometry RestoreWindowGeometry(const AppSettings& settings,
                                     int fallback_width,
                                     int fallback_height) {
  WindowGeometry geometry;
  geometry.width = settings.window_width > 0 ? settings.window_width
                                             : fallback_width;
  geometry.height = settings.window_height > 0 ? settings.window_height
                                               : fallback_height;

  if (settings.window_x.has_value() && settings.window_y.has_value()) {
    geometry.x = *settings.window_x;
    geometry.y = *settings.window_y;
    // 有记录也要过一遍 clamp：副屏可能已经不在了。
    ClampToVisibleWorkArea(&geometry);
    return geometry;
  }

  // 没记录：居中到主显示器工作区。
  RECT work = {};
  if (::SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
    const int work_width = work.right - work.left;
    const int work_height = work.bottom - work.top;
    geometry.width = std::min(geometry.width, work_width);
    geometry.height = std::min(geometry.height, work_height);
    geometry.x = work.left + (work_width - geometry.width) / 2;
    geometry.y = work.top + (work_height - geometry.height) / 2;
  }
  ClampToVisibleWorkArea(&geometry);
  return geometry;
}

void ClampToVisibleWorkArea(WindowGeometry* geometry) {
  if (geometry == nullptr) {
    return;
  }

  RECT rect = {geometry->x, geometry->y, geometry->x + geometry->width,
               geometry->y + geometry->height};

  if (IsReachable(rect)) {
    // 位置没问题，只把尺寸夹到工作区以内——防止「窗口比屏幕还高，
    // 底部的按钮永远点不到」。
    HMONITOR monitor = ::MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (::GetMonitorInfoW(monitor, &info)) {
      const int work_width = info.rcWork.right - info.rcWork.left;
      const int work_height = info.rcWork.bottom - info.rcWork.top;
      if (geometry->width > work_width) {
        geometry->width = work_width;
      }
      if (geometry->height > work_height) {
        geometry->height = work_height;
      }
    }
  } else {
    // 位置不可达：居中到最近的那个显示器。MonitorFromRect 的
    // MONITOR_DEFAULTTONEAREST 会挑最近的，正好是我们想要的语义。
    HMONITOR monitor = ::MonitorFromRect(&rect, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {};
    info.cbSize = sizeof(info);
    if (::GetMonitorInfoW(monitor, &info)) {
      const int work_width = info.rcWork.right - info.rcWork.left;
      const int work_height = info.rcWork.bottom - info.rcWork.top;
      geometry->width = std::min(geometry->width, work_width);
      geometry->height = std::min(geometry->height, work_height);
      geometry->x = info.rcWork.left + (work_width - geometry->width) / 2;
      geometry->y = info.rcWork.top + (work_height - geometry->height) / 2;
      LogWin("窗口位置不可达，已居中到最近的显示器");
    }
  }

  geometry->width = std::max(geometry->width, kMinWidth);
  geometry->height = std::max(geometry->height, kMinHeight);
}

void SaveWindowGeometry(HWND window, AppSettings* settings) {
  if (window == nullptr || settings == nullptr) {
    return;
  }

  // 最大化时 GetWindowRect 给的是铺满屏幕的矩形，存下去下次就还原不回
  // 原来的大小。rcNormalPosition 才是「还原态」。
  WINDOWPLACEMENT placement = {};
  placement.length = sizeof(placement);
  RECT rect = {};
  if (::GetWindowPlacement(window, &placement)) {
    rect = placement.rcNormalPosition;
  } else if (!::GetWindowRect(window, &rect)) {
    return;
  }

  settings->window_x = rect.left;
  settings->window_y = rect.top;
  settings->window_width = rect.right - rect.left;
  settings->window_height = rect.bottom - rect.top;

  LogWin("已记录窗口几何 " + std::to_string(rect.left) + "," +
         std::to_string(rect.top) + " " +
         std::to_string(settings->window_width) + "x" +
         std::to_string(settings->window_height));
}

}  // namespace grancypher
