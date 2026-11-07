// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher_shell_view.h"

#include <memory>
#include <utility>

#include "content/public/browser/browser_context.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/webview/webview.h"

namespace grancypher {

namespace {
// S4 之前侧栏先用一个占位页面，验证"第二个 WebContents 能在同一窗口里跑"。
constexpr char kRailPlaceholderUrl[] = "chrome://version";
}  // namespace

GrancypherShellView::GrancypherShellView(content::BrowserContext* context,
                                         const GURL& game_url) {
  // 游戏区：这是唯一真正重要的 WebContents。
  auto content = std::make_unique<views::WebView>(context);
  content->LoadInitialURL(game_url);
  content_ = AddChildView(std::move(content));

  // 侧栏：S1 只证明它能和游戏区共存于同一 Widget。
  auto rail = std::make_unique<views::WebView>(context);
  rail->LoadInitialURL(GURL(kRailPlaceholderUrl));
  rail_ = AddChildView(std::move(rail));

  // 侧栏压在游戏区上层，避免游戏页的重绘盖住它。
  rail_->SetPaintToLayer();
  rail_->layer()->SetFillsBoundsOpaquely(false);
}

GrancypherShellView::~GrancypherShellView() = default;

void GrancypherShellView::SetRailWidth(int width_dip) {
  rail_width_ = std::clamp(width_dip, 28, 68);
  InvalidateLayout();
}

void GrancypherShellView::Layout(PassKey) {
  const gfx::Rect bounds = GetLocalBounds();

  // 侧栏贴左，游戏区吃掉剩余空间。
  rail_->SetBounds(bounds.x(), bounds.y(), rail_width_, bounds.height());
  content_->SetBounds(bounds.x() + rail_width_, bounds.y(),
                      bounds.width() - rail_width_, bounds.height());
}

}  // namespace grancypher
