// Copyright 2026 Grancypher. All rights reserved.
//
// 测量内核窗口里「真正的网页内容区」相对窗口矩形的内缩量。
//
// 为什么需要这个：
//   Chromium 的 --app 窗口在**客户区内部**自绘了一条标题栏（页面标题 +
//   最小化/最大化/关闭）。它不属于 Win32 非客户区，所以剥 WS_CAPTION /
//   WS_THICKFRAME 一点用都没有——实测 Chrome 141 的 --app 窗口，剥完样式
//   后窗口矩形到内容区仍有 top=36px 的自绘标题栏。
//
//   不改内核的前提下，唯一能去掉它的办法是：把内核窗口整体往左上顶出去，
//   让它自绘的标题栏落到父窗口客户区之外，被 Win32 的子窗口裁剪规则吃掉。
//   要做到这一点，就必须先量出这条标题栏有多高——而且不能写死，因为它随
//   Chrome 版本和 DPI 变化。
//
// 测量方式：找 Chrome_RenderWidgetHostHWND 子窗口。那是 Chromium 真正
// 渲染网页内容的 HWND，它相对内核窗口的偏移就是我们要的 inset。

#ifndef GRANCYPHER_HOST_KERNEL_CONTENT_INSET_H_
#define GRANCYPHER_HOST_KERNEL_CONTENT_INSET_H_

#include <windows.h>

namespace grancypher {

// 单位：物理像素。
struct KernelContentInset {
  int left = 0;
  int top = 0;
  int right = 0;
  int bottom = 0;
};

// 找不到内容区（窗口还没建好）时返回 false，inset 保持全 0。
bool MeasureKernelContentInset(HWND kernel_window, KernelContentInset* inset);

// 等内核把网页内容区建出来。期间会泵消息，避免外壳假死。
bool WaitForKernelContent(HWND kernel_window, int timeout_ms);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_KERNEL_CONTENT_INSET_H_
