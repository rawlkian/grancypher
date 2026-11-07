// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher_window.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "build/build_config.h"
#include "content/public/browser/browser_context.h"
#include "grancypher_shell_view.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(IS_WIN)
#include <windows.h>

#include "ui/views/win/hwnd_util.h"
#endif

namespace grancypher {

namespace {

// 旧版默认窗口尺寸（settings.json 的 WindowWidth/WindowHeight）。
constexpr int kDefaultWidth = 560;
constexpr int kDefaultHeight = 1000;

// 窗口圆角，取自 Grancypher_frame.svg。
constexpr int kCornerRadiusDip = 13;

constexpr char kGameUrl[] = "https://game.granbluefantasy.jp/#mypage";

#if BUILDFLAG(IS_WIN)
// L2 兜底：用 SetWindowRgn 做硬边异形。
//
// 注意：这是「硬切」，边缘没有抗锯齿。L3 逐像素异形依赖的是
// params.transparent 带来的合成器 alpha，不是这个函数。
// 两者可以叠加：先用区域切出轮廓，再靠透明窗口让内部逐像素生效。
void ApplyRoundedRegion(views::Widget* widget, int radius_dip, float scale) {
  HWND hwnd = views::HWNDForWidget(widget);
  if (!hwnd)
    return;
  RECT rect{};
  GetWindowRect(hwnd, &rect);
  const int radius = static_cast<int>(radius_dip * scale);
  HRGN region = CreateRoundRectRgn(0, 0, rect.right - rect.left + 1,
                                   rect.bottom - rect.top + 1, radius * 2,
                                   radius * 2);
  if (region) {
    // SetWindowRgn 接管 region 所有权，失败时才需要自己删。
    if (!SetWindowRgn(hwnd, region, TRUE))
      DeleteObject(region);
  }
}
#endif

}  // namespace

GrancypherWindow::GrancypherWindow(content::BrowserContext* context,
                                   const gfx::Rect& bounds) {
  views::Widget::InitParams params(views::Widget::InitParams::TYPE_WINDOW);
  params.name = "GrancypherWindow";

  // 自绘边框：不要系统标题栏。
  params.remove_standard_frame = true;

  // 这两个是「异形外壳」的地基：
  //   transparent  —— 让合成器输出带 alpha 的帧
  //   kTranslucent —— 窗口按半透明处理（Windows 上走 layered window）
  params.transparent = true;
  params.opacity = views::Widget::InitParams::WindowOpacity::kTranslucent;

  params.bounds = bounds;
  params.delegate = nullptr;  // S1 不需要 WidgetDelegate

  widget_ = new views::Widget;
  widget_->Init(std::move(params));

  auto shell = std::make_unique<GrancypherShellView>(context, GURL(kGameUrl));
  shell_view_ = widget_->SetContentsView(std::move(shell));
}

GrancypherWindow::~GrancypherWindow() {
  if (widget_)
    widget_->CloseNow();
}

void GrancypherWindow::Show() {
  if (!widget_)
    return;
  widget_->Show();

#if BUILDFLAG(IS_WIN)
  // 只在 Windows 上补一层硬边轮廓。macOS 用 layer mask，后续在平台文件里加。
  // TODO(s1): 高 DPI 下按 widget 的 device scale factor 换算，先按 1.0 验证主流程。
  ApplyRoundedRegion(widget_, kCornerRadiusDip, 1.0f);
#endif
}

GrancypherWindow* OpenGrancypherWindow(content::BrowserContext* context) {
  auto* window = new GrancypherWindow(
      context, gfx::Rect(0, 0, kDefaultWidth, kDefaultHeight));
  window->Show();
  return window;
}

}  // namespace grancypher
