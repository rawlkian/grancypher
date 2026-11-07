// Copyright 2026 Grancypher. All rights reserved.
//
// 低占用模式的应用级开关。
//
// ===========================================================================
// 为什么是 qApp 属性，而不是把 AppSettings 传给每个窗口
// ===========================================================================
//
// 被它接管的是四个**画法原语**：DWM 系统材质（ApplyShellSurface）、整窗
// 透明度（ApplyWindowOpacity）、卡片投影（ui::AttachCardShadow）和地址栏
// 显隐动画。这些原语的调用方有一半根本拿不到 AppSettings——网页弹窗、小
// 对话框只读 LastWindowOpacity()，投影挂在 SettingsCard / AboutCard 的构造
// 函数里。逐个加参数会让「新开一扇窗口要不要遵守低占用」变成每个调用方自
// 己记得做的事，漏一个就是一处不生效。
//
// 这和 GrancypherSurfaceMode / GrancypherMaterialStrength 走的是同一条通道
// （见 native_backdrop_probe.h）：启动时和「应用」时写一次，之后所有窗口
// 建出来就自动遵守，不需要重启。
//
// ===========================================================================
// 它接管什么、不碰什么
// ===========================================================================
//
// 接管：材质（强制 Skybound，连 DWM backdrop 一起摘掉）、窗口不透明度
// （强制 100%，不再做整窗 alpha 混合）、卡片投影、地址栏显隐动画。
// 不碰：GPU 硬件加速、图形后端、本地/内存缓存与预取、网页内的渲染——那些
// 各有自己的开关，而且关掉硬件加速只会把合成从 GPU 挪到 CPU 上，更费。
// 用户存的那些值都原样留着，关掉低占用就回到原来的外观。

#ifndef GRANCYPHER_HOST_LOW_USAGE_H_
#define GRANCYPHER_HOST_LOW_USAGE_H_

#include <QtWidgets/QApplication>

namespace grancypher {

inline bool LowUsageMode() {
  return qApp != nullptr && qApp->property("GrancypherLowUsage").toBool();
}

// 只写属性。画面要立刻跟上，调用方接着走既有的三条重刷路径：
// ApplyShellSurface（材质）、ApplyWindowOpacity（透明度）、
// ui::RefreshCardShadows（已经建好的卡片投影）。
inline void SetLowUsageMode(bool enabled) {
  if (qApp == nullptr) {
    return;
  }
  qApp->setProperty("GrancypherLowUsage", enabled);
}

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_LOW_USAGE_H_
