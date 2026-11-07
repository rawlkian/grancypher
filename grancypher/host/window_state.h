// Copyright 2026 Grancypher. All rights reserved.
//
// 窗口几何的持久化。对应旧版 MainWindow 的 SaveWindowState /
// RestoreWindowPosition（功能清单 A2）。
//
// 三个容易做错的地方：
//
//   1. **最大化时不能存当前矩形。** 最大化后 GetWindowRect 拿到的是屏幕尺寸，
//      存下去下次「还原」就变成一个铺满屏幕的普通窗口。要用
//      GetWindowPlacement 的 rcNormalPosition——那是「还原态」的矩形。
//
//   2. **必须跨屏 clamp。** 用户可能把窗口拖到副屏，然后拔掉副屏/改分辨率。
//      这时存的坐标落在所有显示器之外，下次启动窗口就「不见了」（实际上
//      在屏幕外）。旧版有 RestoreWindowPosition 做这件事，新版同样要做。
//
//   3. **负坐标是合法的。** 副屏在主屏左边时 x 是负的。旧版把
//      WindowX/WindowY 定义成可空（`int?`），null 表示「没记录过」，
//      0 表示「真的在 0」。所以这里用 std::optional<int> 而不是 -1 之类的哨兵。
//
//   4. **最大化状态不跨启动记。** 用户要的是「下次打开还是上次的大小和位置」，
//      而不是上次最大化、这次一上来就铺满。所以只存正常态矩形，
//      启动一律走普通显示；运行中点最大化不受影响。

#ifndef GRANCYPHER_HOST_WINDOW_STATE_H_
#define GRANCYPHER_HOST_WINDOW_STATE_H_

#include <windows.h>

#include "grancypher/core/app_settings.h"

namespace grancypher {

struct WindowGeometry {
  int x = 0;
  int y = 0;
  int width = 850;
  int height = 1100;
};

// 从设置还原几何。没有记录（或记录明显非法）时用 |fallback| 并居中。
WindowGeometry RestoreWindowGeometry(const AppSettings& settings,
                                     int fallback_width,
                                     int fallback_height);

// 把矩形拉回可见工作区。已经完全在某个显示器内时原样返回。
//
// 规则：
//   * 尺寸不超过工作区（但保底 400x300，避免出现不可用的窗口）；
//   * 若矩形与任何工作区的交集小于「一个可抓取的标题栏区域」，就居中到
//     离它最近的那个显示器。
void ClampToVisibleWorkArea(WindowGeometry* geometry);

// 把当前窗口几何写回设置。调用时机是关闭之前（此时窗口还活着）。
// 最大化状态下写的也是 rcNormalPosition，下次启动回到普通态。
void SaveWindowGeometry(HWND window, AppSettings* settings);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_WINDOW_STATE_H_
