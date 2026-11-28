// Copyright 2026 Grancypher. All rights reserved.
//
// 悬浮书签栏（BookmarkBarMode::kFloating）。
//
// ===========================================================================
// 它是什么
// ===========================================================================
//
// 一个无边框、置顶、不抢焦点的**竖排**小面板，贴在主窗口左/右侧（或者自由
// 摆放），每一行是一个书签。对应旧版 FloatingBookmarkWindow.cs（904 行）。
//
// 行结构（自上而下，与旧版 RefreshBookmarks 的 entries 顺序一致）：
//
//   [拖动把手]       BookmarkFloatDragHandleEnabled 且行数够多时才有；
//                    位置由 BookmarkFloatDragHandleOnTop 决定在上还是在下
//   书签            点开完整的书签菜单
//   收藏            把当前页面加进书签
//   <书签>…         最多到可用行数，多出来的收进「更多」
//   更多书签        溢出菜单
//
// ===========================================================================
// 三种显示方式
// ===========================================================================
//
//   * 图标形态：一条窄条，宽度 BookmarkFloatIconWidth（44~120 夹取）
//   * 完整形态：图标 + 文字，宽度 BookmarkFloatFullWidth（76~360 夹取）
//
// 紧凑模式悬停后以 200ms 缓动向外展开，离开 150ms 后收回；左侧固定右边缘，
// 右侧固定左边缘。仅图标模式始终保持窄栏，不预留侧边缩放区域。
// 鼠标在菜单打开期间、拖动/缩放期间不收起。
//
// ===========================================================================
// 为什么这里可以用 WA_TranslucentBackground
// ===========================================================================
//
// MEMORY 里那条「透明背景 = 游戏区全空」是针对主窗口的：分层窗口不绘制它的
// **原生子窗口**，而 CEF 内核正是挂在主窗口上的原生子窗口。这个悬浮面板里
// 全是 Qt 自绘，没有原生子窗口，所以分层窗口反而是正确做法——圆角和
// BookmarkFloatSurfaceTransparency 都靠它。

#ifndef GRANCYPHER_HOST_FLOATING_BOOKMARKS_H_
#define GRANCYPHER_HOST_FLOATING_BOOKMARKS_H_

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <QRectF>
#include <QWidget>

#include "grancypher/core/app_settings.h"

class QTimer;
class QVariantAnimation;

namespace grancypher {

class BookmarkIconCache;
class BookmarkStore;

class FloatingBookmarks : public QWidget {
 public:
  // |owner| 是主窗口，用来算贴边位置和「相对偏移」。可以为空（自由摆放）。
  explicit FloatingBookmarks(QWidget* owner);
  ~FloatingBookmarks() override;

  void SetStore(BookmarkStore* store);
  void SetIconCache(BookmarkIconCache* icons);
  // 设置对象由调用方持有，这里只读 + 写回偏移/宽度。
  void SetSettings(AppSettings* settings);

  void SetNavigateCallback(std::function<void(const std::string& url)> callback);
  void SetAddCallback(std::function<void()> callback);
  void SetMenuCallback(std::function<void(const QPoint& global)> callback);
  void SetCurrentUrlCallback(std::function<std::string()> callback);
  void SetChangedCallback(std::function<void()> callback);
  // 偏移 / 宽度被拖动改过，需要落盘。
  void SetSettingsChangedCallback(std::function<void()> callback);

  // 重建行并重新定位。数据或设置变了都调。
  void Reload();
  // 只重新定位（主窗口移动/改尺寸时调）。
  void Reposition();
  void FollowOwnerNative();
  void SetAlwaysOnTop(bool enabled);
  // Occupied dock strip, for extension-popup placement (global logical units).
  QRect DockSpan() const;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void enterEvent(QEnterEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  enum class RowKind { kHandle, kHeader, kAdd, kBookmark, kOverflow };

  struct Row {
    RowKind kind = RowKind::kBookmark;
    const Bookmark* bookmark = nullptr;
    int skip = 0;  // kOverflow 用：跳过前多少条
    QRectF rect;
  };

  int Scaled(double base) const;
  int RowHeight() const;
  int HandleHeight() const;
  int RestingWidth() const;
  QRectF RowIconRect(const QRectF& row) const;
  QRectF PanelRect() const;
  void SetPanelWidth(int width);
  bool ExpandedNow() const;
  void BuildRows();
  void AlignNativeDockEdge();
  void RepositionInternal(bool rebuild_rows, bool animate = false);
  void SetExpanded(bool expanded);
  int HitTest(const QPointF& point) const;
  void ActivateRow(int index);
  void ShowRowContextMenu(int index, const QPoint& global);
  void BeginDrag(const QPoint& global);
  void UpdateDrag(const QPoint& global);
  void EndDrag();
  void StoreCurrentOffset(const QRect& owner_bounds);
  void BeginResize(const QPoint& global);
  void UpdateResize(const QPoint& global);
  void EndResize();
  bool GripOnLeft() const;
  bool OnResizeGrip(const QPointF& point) const;
  QString RowTitle(int index) const;

  QWidget* owner_ = nullptr;
  BookmarkStore* store_ = nullptr;
  BookmarkIconCache* icons_ = nullptr;
  AppSettings* settings_ = nullptr;

  std::function<void(const std::string&)> on_navigate_;
  std::function<void()> on_add_;
  std::function<void(const QPoint&)> on_menu_;
  std::function<std::string()> on_current_url_;
  std::function<void()> on_changed_;
  std::function<void()> on_settings_changed_;

  std::vector<Row> rows_;
  int visible_count_ = 0;
  int total_pinned_ = 0;

  bool expanded_ = false;
  bool menu_open_ = false;
  QTimer* collapse_timer_ = nullptr;
  QVariantAnimation* expansion_animation_ = nullptr;
  QRect animation_target_;
  int panel_width_ = 0;
  QString applied_layout_;

  int hover_ = -1;
  int pressed_ = -1;

  bool dragging_ = false;
  QPoint drag_origin_;
  QPoint drag_window_origin_;

  bool resizing_ = false;
  QPoint resize_origin_;
  int resize_start_width_ = 0;
  double resize_start_offset_x_ = 0;
  bool dock_left_ = true;
  bool resize_start_left_ = false;
  bool has_positioned_ = false;
  bool last_docked_ = true;
  std::optional<QPoint> follow_owner_native_origin_;
  QPointF drag_start_offset_;
  QPoint bookmark_drag_start_;
  bool bookmark_dragging_ = false;
  int drop_row_ = -1;
  bool drop_after_ = false;
  int tooltip_row_ = -1;
  int tooltip_grip_ = -1;

  int icon_observer_ = 0;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_FLOATING_BOOKMARKS_H_
