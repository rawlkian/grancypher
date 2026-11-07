// Copyright 2026 Grancypher. All rights reserved.
//
// S1 空壳：左侧栏 + 游戏区。
// S2 会在这里加分隔条、悬浮面板；S4 把 rail 换成真 WebUI。

#ifndef GRANCYPHER_SHELL_VIEWS_GRANCYPHER_SHELL_VIEW_H_
#define GRANCYPHER_SHELL_VIEWS_GRANCYPHER_SHELL_VIEW_H_

#include "ui/views/view.h"

namespace content {
class BrowserContext;
}
namespace views {
class WebView;
}

namespace grancypher {

// 外壳布局容器。
//
//   +------------------------------------------+
//   | rail (34dip) | game WebContents           |
//   +------------------------------------------+
//
// 侧栏和游戏区都是 views::WebView，所以两者都是独立的 WebContents，
// 扩展（太郎）在两个 WebContents 上都能正常注入。
class GrancypherShellView : public views::View {
 public:
  // |context| 是当前 Profile 的 BrowserContext。
  // |game_url| 通常是 https://game.granbluefantasy.jp/
  GrancypherShellView(content::BrowserContext* context, const GURL& game_url);
  GrancypherShellView(const GrancypherShellView&) = delete;
  GrancypherShellView& operator=(const GrancypherShellView&) = delete;
  ~GrancypherShellView() override;

  // 侧栏宽度可调（对应旧版 SidebarWidth，28–68dip）。
  void SetRailWidth(int width_dip);
  int rail_width() const { return rail_width_; }

  views::WebView* content_view() { return content_; }

  // views::View:
  void Layout(PassKey) override;

 private:
  raw_ptr<views::WebView> rail_ = nullptr;
  raw_ptr<views::WebView> content_ = nullptr;
  int rail_width_ = 34;
};

}  // namespace grancypher

#endif  // GRANCYPHER_SHELL_VIEWS_GRANCYPHER_SHELL_VIEW_H_
