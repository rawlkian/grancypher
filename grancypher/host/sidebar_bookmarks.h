// Copyright 2026 Grancypher. All rights reserved.
//
// 侧栏书签段：把 ShowInSidebar 的书签常驻显示在竖栏里。
//
// ===========================================================================
// 为什么放在书签段里而不是弹菜单
// ===========================================================================
//
// 旧版的 BookmarkBarMode=Integrated 就是「书签聚合进侧栏」：书签图标直接
// 铺在书签段，点一下即导航；侧栏高度不够时才把剩下的收进溢出菜单。
// 之前这里只有一颗星标按钮 + 弹出菜单，功能能到但不算还原。
//
// 图标、文件夹、右键菜单全部复用 bookmark_visuals / bookmark_actions，
// 不另写一套：右键菜单项、文件夹层级和书签栏必须完全一致。
//
// 可见的书签操作排在条目前面，书签条目按剩余高度显示。

#ifndef GRANCYPHER_HOST_SIDEBAR_BOOKMARKS_H_
#define GRANCYPHER_HOST_SIDEBAR_BOOKMARKS_H_

#include <functional>
#include <string>
#include <vector>
#include <map>
#include <QtCore/QPointer>
class QVariantAnimation;

#include <QPoint>
#include <QRect>
#include <QSize>
#include <QString>
#include <QWidget>

#include "grancypher/core/app_settings.h"

namespace grancypher {

class BookmarkIconCache;
class BookmarkStore;

class SidebarBookmarks : public QWidget {
 public:
  explicit SidebarBookmarks(QWidget* parent = nullptr);
  ~SidebarBookmarks() override;

  void SetStore(BookmarkStore* store);
  void SetIconCache(BookmarkIconCache* icons);
  void SetNavigateCallback(std::function<void(const std::string& url)> callback);
  void SetCurrentUrlCallback(std::function<std::string()> callback);
  void SetChangedCallback(std::function<void()> callback);
  // 「收藏当前页面」：竖栏书签段里的加号按钮走这里。和书签栏的加号、
  // Ctrl+D 是同一个入口。
  void SetAddCallback(std::function<void()> callback);
  // 菜单往哪一侧弹：竖栏在左往右、在右往左。|rect| 是条目在全局坐标里的
  // 位置，宽高是菜单的实际尺寸，返回值是菜单左上角（调用方负责夹进窗口）。
  void SetPopupAnchor(
      std::function<QPoint(const QRect& rect, int menu_width, int menu_height)>
          anchor);

  // Integrated 模式显示条目；其它模式只保留星标菜单，避免和顶部 / 底部 /
  // 悬浮书签栏重复占位。
  void SetShowItems(bool show);
  void ApplyIconSettings(const AppSettings& settings);
  bool HasContent() const;
  void SetDragReorderEnabled(bool enabled) { drag_reorder_enabled_ = enabled; }

  // 重新读 BookmarkStore。书签被改动后由 qt_main 调。
  void Reload();

  QSize sizeHint() const override;
  QSize minimumSizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void leaveEvent(QEvent* event) override;
  void dragEnterEvent(QDragEnterEvent* event) override;
  void dragMoveEvent(QDragMoveEvent* event) override;
  void dragLeaveEvent(QDragLeaveEvent* event) override;
  void dropEvent(QDropEvent* event) override;

 private:
  struct Item {
    // 存副本：BookmarkStore 增删后 vector 会重新分配，指针随时失效。
    Bookmark bookmark;
    QString label;
  };

  int Cell() const;
  int IconSide() const;
  int Spacing() const;
  int Radius() const;
  int RowCount() const;
  int ActionRowCount() const;
  QRect RowRect(int index) const;
  int IndexAt(const QPoint& point) const;
  int Capacity() const;
  void UpdateVisibleCount();
  void SetHover(int index);
  QPoint AnchorGlobal(const QRect& rect, int menu_width, int menu_height) const;
  void Activate(int index);
  // 拖动插入位置（书签条目的下标，0..visible_）。-1 表示不在拖动。
  int DragGapAt(int y) const;
  void ShowMoreMenu(int index);
  void ShowContextMenu(int index, const QPoint& global);
  bool LogEnabled() const;
  void LogSummary();
  void LogGeometry() const;

  BookmarkStore* store_ = nullptr;
  BookmarkIconCache* icons_ = nullptr;
  int icon_observer_ = 0;
  std::function<void(const std::string&)> navigate_;
  std::function<std::string()> current_url_;
  std::function<void()> changed_;
  std::function<void()> add_;
  std::function<QPoint(const QRect&, int, int)> popup_anchor_;

  std::vector<Item> items_;
  int menu_row_ = 0;
  int add_row_ = 1;
  int visible_ = 0;
  int logged_visible_ = -1;
  bool show_items_ = true;
  bool drag_reorder_enabled_ = true;
  int hover_ = -1;
  std::map<int,qreal> hover_opacities_;
  QPointer<QVariantAnimation> hover_animation_;
  int pressed_ = -1;
  int tooltip_ = -1;
  // 拖动排序：按下的条目、按下位置和当前插入缝。
  bool dragging_ = false;
  int drag_row_ = -1;
  QPoint drag_start_;
  int drag_gap_ = -1;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SIDEBAR_BOOKMARKS_H_
