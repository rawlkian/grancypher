// Copyright 2026 Grancypher. All rights reserved.
//
// 把内核的顶层窗口变成我们的子窗口（进程外嵌入）。
//
// 这是整个外壳的地基：内核在独立进程里渲染网页，我们把它整个窗口
// "挂"进自己的窗口，于是外壳可以随意在外围画侧栏、书签栏、标题栏，
// 而内核完全不知道自己在被谁包着。
//
// 三个必须知道的坑：
//
//   1. **样式必须先改再 SetParent**。跨进程 SetParent 不会自动把
//      WS_POPUP 改成 WS_CHILD。顺序错了会得到一个"浮在外面但声称是子窗口"
//      的怪东西，表现为位置乱跳、点击穿透。
//
//   2. **DPI 感知必须两边一致**。Chromium 是 Per-Monitor V2 aware。
//      如果外壳是 System aware，DWM 会把内核窗口当低 DPI 内容拉伸，
//      结果就是整个游戏画面糊掉。外壳必须在创建任何窗口之前调
//      SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)——见 main.cc。
//
//   3. **不要用 SetWindowPos 的 SWP_NOZORDER 之外的花样**。子窗口的
//      z-order 由父窗口的子窗口链表决定，跨进程强行调 z-order 会闪。
//
// 已知限制：嵌入后的区域**必然是矩形且不透明**。异形和半透明只能作用在
// 外壳自己画的区域上。旧版 WebView2 同样如此，所以不算功能退步。

#ifndef GC_HOST_WINDOW_EMBED_H_
#define GC_HOST_WINDOW_EMBED_H_

#include <windows.h>

#include <string>

namespace grancypher {

// 把外部顶层窗口嵌入为 parent 的子窗口，并铺满 bounds（客户区坐标）。
// 成功返回 true；失败时 error 说明原因。
bool EmbedExternalWindow(HWND child, HWND parent, const RECT& bounds,
                         std::string* error);

// 解除嵌入，把窗口还原成独立的顶层窗口（用于内核重启、调试）。
void UnembedExternalWindow(HWND child);

// 内核窗口嵌入后，它的样式已经被改过。重新定位用这个，
// 不要直接对子窗口调 MoveWindow——那样不会处理 DPI 取整。
void LayoutEmbeddedWindow(HWND child, const RECT& bounds);

}  // namespace grancypher

#endif  // GC_HOST_WINDOW_EMBED_H_
