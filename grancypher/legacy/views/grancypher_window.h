// Copyright 2026 Grancypher. All rights reserved.
//
// S1 的唯一目标：在 Chromium 里弹出一个「无边框 + 透明」的窗口，
// 里面一个 WebContents 打开 GBF，能登录、能玩。
//
// 如果这一步跑不通（透明窗口、输入、DPI、扩展注入任一失效），
// 整个「外壳长在 Chromium 里」的方案就要重新评估 —— 所以它必须最先做。

#ifndef GRANCYPHER_SHELL_VIEWS_GRANCYPHER_WINDOW_H_
#define GRANCYPHER_SHELL_VIEWS_GRANCYPHER_WINDOW_H_

#include "ui/gfx/geometry/rect.h"

namespace content {
class BrowserContext;
}
namespace views {
class Widget;
}

namespace grancypher {

class GrancypherShellView;

class GrancypherWindow {
 public:
  // |context| 为当前 Profile 的 BrowserContext。
  GrancypherWindow(content::BrowserContext* context, const gfx::Rect& bounds);
  GrancypherWindow(const GrancypherWindow&) = delete;
  GrancypherWindow& operator=(const GrancypherWindow&) = delete;
  ~GrancypherWindow();

  void Show();

  views::Widget* widget() { return widget_; }
  GrancypherShellView* shell_view() { return shell_view_; }

 private:
  raw_ptr<views::Widget> widget_ = nullptr;
  raw_ptr<GrancypherShellView> shell_view_ = nullptr;
};

// 打开默认主页（GBF mypage），尺寸对齐旧版默认窗口。
GrancypherWindow* OpenGrancypherWindow(content::BrowserContext* context);

}  // namespace grancypher

#endif  // GRANCYPHER_SHELL_VIEWS_GRANCYPHER_WINDOW_H_
