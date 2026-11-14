// Copyright 2026 Grancypher. All rights reserved.
//
// 内嵌书签栏（BookmarkBarMode 的 Top / Bottom 两种形态）。
//
// ===========================================================================
// 为什么自绘而不是摆一排 QToolButton
// ===========================================================================
//
// 旧版是一个 Canvas + 手工量宽（MainWindow.RefreshEmbeddedBookmarks），因为
// 它要在「一行装不下」时按 maxRows 折行、还要用滚轮横向滚动。QHBoxLayout
// 做不了折行，QFlowLayout 又没法精确控制「每个格子多宽」——图标模式 22、
// 完整模式最多 102 且随可用宽度收缩，这些数都得自己算。
//
// 所以这里也是自绘：一次 Layout() 算出所有格子的 QRect，paintEvent 照着画，
// 鼠标事件按同一份 rect 做命中。好处是折行、滚动、拖动排序全都只依赖这一份
// 几何，不会出现「画的位置和点的位置不一致」。
//
// ===========================================================================
// 尺寸全部来自旧版，单位是 scale=1 时的像素
// ===========================================================================
//
//   行高 24   图标格 22×22   图标 16   圆角 5
//   完整模式：格子宽 = 留白 + 图标 + 间距 + 标题实宽（按字体度量逐格量），
//     标题最多 60、整格最多 102，字号 12、图标与文字间距 4
//   工具按钮（打开书签 / 收藏当前页）与图标格同尺寸
//
// 折行规则：maxRows>1 且 x>0 且 x+格子宽 > 可用宽 → 换行。
// maxRows==1 时单行横向滚动，滚轮步长 完整模式 106 / 图标模式 24。

#ifndef GRANCYPHER_HOST_BOOKMARK_BAR_H_
#define GRANCYPHER_HOST_BOOKMARK_BAR_H_

#include <functional>
#include <string>
#include <vector>

#include <QPoint>
#include <QRectF>
#include <QWidget>

#include "grancypher/core/app_settings.h"

namespace grancypher {

class BookmarkIconCache;
class BookmarkStore;

class BookmarkBar : public QWidget {
 public:
  explicit BookmarkBar(QWidget* parent = nullptr);
  ~BookmarkBar() override;

  // |store| / |icons| 都由调用方持有，这里只读。
  void SetStore(BookmarkStore* store);
  void SetIconCache(BookmarkIconCache* icons);

  void SetScale(double scale);
  void SetDisplay(BookmarkFloatDisplay display);
  void SetMaxRows(int rows);
  void SetDragReorderEnabled(bool enabled);
  // 「书签区」在图标管理里的显隐和顺序。竖栏、贴边栏、悬浮栏共用同一份
  // ToolOrder / HiddenTools，三种形态必须表现一致。
  void ApplyIconSettings(const AppSettings& settings);
  // 栏在窗口顶部时菜单往下弹，在底部时往上弹。
  void SetPopupBelow(bool below);

  void SetNavigateCallback(std::function<void(const std::string& url)> callback);
  void SetAddCallback(std::function<void()> callback);
  // 星标（打开书签）被点击。|global_rect| 是星标在屏幕上的矩形，调用方
  // 据此决定菜单往下弹（顶部栏）还是往上弹（底部栏）。
  void SetMenuCallback(std::function<void(const QRect& global_rect)> callback);
  void SetCurrentUrlCallback(std::function<std::string()> callback);
  // 书签被改过（拖动排序 / 隐藏 / 删除 / 编辑）。调用方负责落盘并重建。
  void SetChangedCallback(std::function<void()> callback);

  // 重新读 store 并重排。数据或设置变了都要调。
  void Reload();
  // 按当前可用宽度算出来的栏高（外部据此 setFixedHeight）。
  int PreferredHeight() const;

  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  struct Item {
    // 工具按钮时为空，用 |tool| 区分。
    const Bookmark* bookmark = nullptr;
    int tool = 0;  // 0 = 书签, 1 = 打开书签, 2 = 收藏当前页面
    QRectF rect;
  };

  int Scaled(double base) const;
  void Layout();
  QRectF VisibleItemRect(int index) const;
  int HitTest(const QPointF& point) const;
  // 把坐标夹进栏内再命中测试：拖动时指针滑出这条细栏是常态。
  QPointF ClampToBar(const QPointF& point) const;
  void ShowFolderMenu(int index);
  void ShowContextMenu(int index, const QPoint& global);
  void CommitDrag(int source_index, int target_index, const QPointF& point);

  BookmarkStore* store_ = nullptr;
  BookmarkIconCache* icons_ = nullptr;

  double scale_ = 1.0;
  BookmarkFloatDisplay display_ = BookmarkFloatDisplay::kIcons;
  int max_rows_ = 1;
  bool drag_reorder_enabled_ = true;
  bool popup_below_ = true;
  bool show_menu_ = true;
  bool show_add_ = true;
  bool menu_first_ = true;

  std::function<void(const std::string&)> on_navigate_;
  std::function<void()> on_add_;
  std::function<void(const QRect&)> on_menu_;
  std::function<std::string()> on_current_url_;
  std::function<void()> on_changed_;

  std::vector<Item> items_;
  int content_width_ = 0;   // 未折行时的总宽
  int content_rows_ = 1;
  int full_text_max_ = 0;   // Layout() 算出的文字上限宽，paintEvent 照着截断
  int scroll_x_ = 0;        // maxRows==1 的横向滚动
  int scroll_row_ = 0;      // maxRows>1 的纵向滚动（单位：行）

  int hover_ = -1;
  int pressed_ = -1;
  int drag_source_ = -1;
  int drag_target_ = -1;
  bool drag_after_ = false;
  bool dragging_ = false;
  QPointF drag_origin_;

  int icon_observer_ = 0;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_BOOKMARK_BAR_H_
