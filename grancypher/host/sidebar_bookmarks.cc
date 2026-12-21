// Copyright 2026 Grancypher. All rights reserved.
//
// 侧栏书签段实现。设计说明见头文件。

#include "grancypher/host/sidebar_bookmarks.h"
#include <QtCore/QMimeData>
#include <QtGui/QDrag>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDragLeaveEvent>
#include <QtGui/QDropEvent>

#include <windows.h>

#include <algorithm>
#include <cmath>

#include <QtCore/QEvent>
#include <QtCore/QVariantAnimation>
#include <ElaSoftHighlight.h>
#include <QtGui/QFont>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QToolTip>

#include <ElaFluentIcon.h>
#include <ElaTheme.h>

#include "grancypher/core/bookmark_store.h"
#include "grancypher/host/bookmark_actions.h"
#include "grancypher/host/bookmark_visuals.h"
#include "grancypher/host/nav_rail.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace {

// 与 nav_rail.cc 的基准一致：竖栏 34 宽时按钮 28、图标 16、间距 2、圆角 4。
constexpr double kBaseCell = 28;
constexpr double kBaseIcon = 16;
constexpr double kBaseSpacing = 2;
constexpr double kBaseRadius = 4;

bool DarkMode() { return eTheme->getThemeMode() == ElaThemeType::Dark; }

void PaintGlyph(QPainter& painter, const QRectF& box, ElaIconType::IconName icon,
                const QColor& color, int pixel) {
  if (ElaFluentIcon::PaintLegacyTool(painter, icon, box, color)) return;
  const char16_t glyph = ElaFluentIcon::GlyphFor(icon);
  if (glyph != 0) {
    QFont font = ElaFluentIcon::FontFamily().isEmpty()
                     ? QApplication::font()
                     : QFont(ElaFluentIcon::FontFamily());
    font.setPixelSize(pixel);
    painter.setFont(font);
    painter.setPen(color);
    painter.drawText(box, Qt::AlignCenter, QString(QChar(glyph)));
    return;
  }
  painter.setBrush(color);
  painter.setPen(Qt::NoPen);
  painter.drawEllipse(box.adjusted(pixel * 0.3, pixel * 0.3, -pixel * 0.3,
                                   -pixel * 0.3));
}

QString LabelOf(const Bookmark& bookmark) {
  QString label = QString::fromStdString(bookmark.title);
  if (label.isEmpty()) {
    label = QString::fromStdString(bookmark.url);
  }
  if (label.isEmpty()) {
    label = QString::fromStdString(bookmark.id);
  }
  return label;
}

}  // namespace

SidebarBookmarks::SidebarBookmarks(QWidget* parent) : QWidget(parent) {
  setAcceptDrops(true);
  // 悬浮底色和工具提示都靠 mouseMoveEvent 里的 hover_ 决定。只设 WA_Hover
  // 只会收到 HoverEnter/HoverMove/HoverLeave，不会被当成鼠标移动事件，
  // 悬停时 hover_ 一直是 -1，整段书签看起来「没有反馈」。
  setMouseTracking(true);
  setCursor(Qt::ArrowCursor);
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                   [this] { update(); });
}

SidebarBookmarks::~SidebarBookmarks() {
  if(hover_animation_){hover_animation_->disconnect(this);hover_animation_->stop();delete hover_animation_;}
  if (icons_ != nullptr && icon_observer_ != 0) {
    icons_->RemoveObserver(icon_observer_);
  }
}

void SidebarBookmarks::SetStore(BookmarkStore* store) { store_ = store; }

void SidebarBookmarks::SetIconCache(BookmarkIconCache* icons) {
  if (icons_ != nullptr && icon_observer_ != 0) {
    icons_->RemoveObserver(icon_observer_);
    icon_observer_ = 0;
  }
  icons_ = icons;
  if (icons_ != nullptr) {
    // 远程图标下载完成后要重画；token 在析构时注销。
    icon_observer_ = icons_->AddObserver([this] { update(); });
  }
}

void SidebarBookmarks::SetNavigateCallback(
    std::function<void(const std::string& url)> callback) {
  navigate_ = std::move(callback);
}

void SidebarBookmarks::SetCurrentUrlCallback(
    std::function<std::string()> callback) {
  current_url_ = std::move(callback);
}

void SidebarBookmarks::SetChangedCallback(std::function<void()> callback) {
  changed_ = std::move(callback);
}

void SidebarBookmarks::SetAddCallback(std::function<void()> callback) {
  add_ = std::move(callback);
}

void SidebarBookmarks::SetPopupAnchor(
    std::function<QPoint(const QRect&, int, int)> anchor) {
  popup_anchor_ = std::move(anchor);
}

void SidebarBookmarks::SetShowItems(bool show) {
  if (show_items_ == show) {
    return;
  }
  show_items_ = show;
  UpdateVisibleCount();
  update();
}

void SidebarBookmarks::ApplyIconSettings(const AppSettings& settings) {
  const auto order = NormalizeItemOrder(
      settings.tool_order, {kBookmarkMenuIconId, kAddBookmarkIconId});
  int next_menu = -1;
  int next_add = -1;
  int row = 0;
  for (const auto& id : order) {
    if (std::find(settings.hidden_tools.begin(), settings.hidden_tools.end(),
                  id) != settings.hidden_tools.end()) {
      continue;
    }
    (id == kBookmarkMenuIconId ? next_menu : next_add) = row++;
  }
  if (menu_row_ == next_menu && add_row_ == next_add) {
    return;
  }
  menu_row_ = next_menu;
  add_row_ = next_add;
  SetHover(-1);
  if (hover_animation_) hover_animation_->stop();
  hover_opacities_.clear();
  pressed_ = tooltip_ = drag_row_ = drag_gap_ = -1;
  dragging_ = false;
  QToolTip::hideText();
  UpdateVisibleCount();
  updateGeometry();
  update();
  if (LogEnabled()) LogGeometry();
}

bool SidebarBookmarks::HasContent() const {
  return ActionRowCount() > 0 || (show_items_ && !items_.empty());
}

int SidebarBookmarks::Cell() const { return std::max(1, width()); }

int SidebarBookmarks::IconSide() const {
  return std::max(1, static_cast<int>(
                         std::lround(Cell() * kBaseIcon / kBaseCell)));
}

int SidebarBookmarks::Spacing() const {
  return std::max(0, static_cast<int>(
                         std::lround(Cell() * kBaseSpacing / kBaseCell)));
}

int SidebarBookmarks::Radius() const {
  return std::max(1, static_cast<int>(
                         std::lround(Cell() * kBaseRadius / kBaseCell)));
}

int SidebarBookmarks::Capacity() const {
  const int step = Cell() + Spacing();
  if (step <= 0) {
    return 1;
  }
  return std::max(1, (height() + Spacing()) / step);
}

int SidebarBookmarks::RowCount() const {
  return visible_ + ActionRowCount();
}

int SidebarBookmarks::ActionRowCount() const {
  return (menu_row_ >= 0) + (add_row_ >= 0);
}

QRect SidebarBookmarks::RowRect(int index) const {
  if (index < 0) {
    return QRect();
  }
  return QRect(0, index * (Cell() + Spacing()), width(), Cell());
}

int SidebarBookmarks::IndexAt(const QPoint& point) const {
  if (point.x() < 0 || point.x() >= width() || point.y() < 0) {
    return -1;
  }
  const int step = Cell() + Spacing();
  if (step <= 0) {
    return -1;
  }
  const int row = point.y() / step;
  if (row >= RowCount()) {
    return -1;
  }
  // 行间距不算命中区域。
  if (point.y() - row * step > Cell()) {
    return -1;
  }
  return row;
}

void SidebarBookmarks::UpdateVisibleCount() {
  const int room = std::max(0, Capacity() - ActionRowCount());
  visible_ = show_items_
                 ? std::min(static_cast<int>(items_.size()), room)
                 : 0;
  if (hover_ >= RowCount()) {
    SetHover(-1);
  }
  if (pressed_ >= RowCount()) {
    pressed_ = -1;
  }
}

void SidebarBookmarks::Reload() {
  items_.clear();
  if (store_ != nullptr) {
    for (const Bookmark* bookmark : store_->SidebarBookmarks()) {
      if (bookmark == nullptr) {
        continue;
      }
      items_.push_back(Item{*bookmark, LabelOf(*bookmark)});
    }
  }
  UpdateVisibleCount();
  update();
  if (LogEnabled()) {
    LogSummary();
  }
}

QSize SidebarBookmarks::sizeHint() const {
  const int rows = std::max(1, RowCount());
  return QSize(Cell(), Cell() * rows + Spacing() * (rows - 1));
}

QSize SidebarBookmarks::minimumSizeHint() const {
  // 书签条目按剩余高度显示，最小高度只保留可见操作或首条书签。
  const int rows = std::max(ActionRowCount(), HasContent() ? 1 : 0);
  return QSize(0, rows * Cell() + std::max(0, rows - 1) * Spacing());
}

void SidebarBookmarks::SetHover(int index) {
  if(index==hover_)return;
  hover_=index;
  if(hover_animation_){hover_animation_->stop();hover_animation_->deleteLater();}
  if(index>=0)hover_opacities_.try_emplace(index,0.);
  const auto starts=hover_opacities_;
  auto* fade=new QVariantAnimation(this);hover_animation_=fade;
  fade->setStartValue(0.);fade->setEndValue(1.);fade->setDuration(190);
  fade->setEasingCurve(QEasingCurve::OutCubic);
  connect(fade,&QVariantAnimation::valueChanged,this,[this,starts,index](const QVariant& value){
    const qreal t=value.toReal();
    for(const auto& [row,start]:starts)hover_opacities_[row]=start+((row==index?1.:0.)-start)*t;
    update();
  });
  connect(fade,&QVariantAnimation::finished,this,[this]{
    for(auto it=hover_opacities_.begin();it!=hover_opacities_.end();) {
      if(it->second<=0)it=hover_opacities_.erase(it);else ++it;
    }
  });
  fade->start(QAbstractAnimation::DeleteWhenStopped);
}

void SidebarBookmarks::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.translate(property("GrancypherIconOffsetX").toDouble(), 0);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const int icon = IconSide();
  const bool dark = DarkMode();
  // 固定行的图标跟随强调色，和竖栏工具按钮一致；书签条目仍是各自的图标。
  // 强调色要先按当前窗口底色抬到可读对比度，否则浅色主题下发灰。
  const QColor accent = ElaThemeColor(eTheme->getThemeMode(), PrimaryNormal);
  const QColor icon_ink = ui::ReadableAccentInk(
      accent, ui::Role(ElaThemeType::WindowBase), 4.5);

  for (int index = 0; index < RowCount(); ++index) {
    const QRect box = RowRect(index);
    const qreal hover_alpha=hover_opacities_.count(index)?hover_opacities_.at(index):0;
    const bool is_pressed = index == pressed_;
    if (hover_alpha > 0 || is_pressed) {
      painter.setPen(Qt::NoPen);
      // ElaThemeColor 是宏，第二个参数不能塞三元表达式。
      if (is_pressed) {
        painter.setBrush(ElaThemeColor(eTheme->getThemeMode(), BasicPress));
      } else {
        painter.setBrush(ElaThemeColor(eTheme->getThemeMode(), BasicHover));
      }
      QColor fill=painter.brush().color();
      fill.setAlphaF(fill.alphaF()*(is_pressed?1.:hover_alpha));
      ElaPaintSoftHighlight(painter,box,fill);
    }

    const QPointF center = QRectF(box).center();
    const QRectF icon_box(center.x() - icon / 2.0,
                          center.y() - icon / 2.0, icon, icon);
    if (index == menu_row_) {
      // 星标：完整书签菜单（未显示的书签 + 管理书签…）。
      PaintGlyph(painter, icon_box, ElaIconType::BookBookmark, icon_ink, icon);
      continue;
    }
    if (index == add_row_) {
      // 加号：收藏当前页面。
      PaintGlyph(painter, icon_box, ElaIconType::Star, icon_ink, icon);
      continue;
    }

    if (icons_ != nullptr) {
      icons_->Paint(&painter, icon_box,
                    items_[static_cast<size_t>(index - ActionRowCount())].bookmark,
                    dark);
    }
  }

  // 拖动排序：在插入缝上画一条强调色横线。
  if (dragging_ && drag_gap_ >= 0 && visible_ > 0) {
    const int row = ActionRowCount() + drag_gap_;
    const int y = drag_gap_ < visible_ ? RowRect(row).top()
                                       : RowRect(row - 1).bottom();
    QColor line = icon_ink;
    line.setAlpha(DarkMode() ? 235 : 210);
    painter.setPen(QPen(line, 2));
    painter.drawLine(4, y, std::max(4, width() - 5), y);
  }
}

void SidebarBookmarks::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  UpdateVisibleCount();
  if (LogEnabled()) {
    // Reload 时控件还没拿到最终高度，可见条数会在首次 layout 后变化；
    // 变化了就补一行，日志里的汇总才和下面的几何一致。
    if (visible_ != logged_visible_) {
      LogSummary();
    }
    LogGeometry();
  }
}

void SidebarBookmarks::mousePressEvent(QMouseEvent* event) {
  const int index = IndexAt(event->position().toPoint());
  if (event->button() == Qt::RightButton) {
    if (index >= ActionRowCount() && index < RowCount()) {
      ShowContextMenu(index, event->globalPosition().toPoint());
      event->accept();
      return;
    }
    event->ignore();
    return;
  }
  if (event->button() != Qt::LeftButton || index < 0) {
    event->ignore();
    return;
  }
  pressed_ = index;
  SetHover(index);
  if (index >= ActionRowCount()) {
    drag_row_ = index;
    drag_start_ = event->position().toPoint();
    dragging_ = false;
    drag_gap_ = -1;
  } else {
    drag_row_ = -1;
  }
  update();
  event->accept();
}

void SidebarBookmarks::mouseMoveEvent(QMouseEvent* event) {
  const QPoint point = event->position().toPoint();
  const int index = IndexAt(point);
  if (index != hover_) {
    SetHover(index);
    update();
  }
  // 按住书签条目并拖过阈值进入排序。书签操作在图标管理里排序。
  if (drag_reorder_enabled_ && !dragging_ && (event->buttons() & Qt::LeftButton) &&
      pressed_ >= ActionRowCount() && drag_row_ >= 0 &&
      (point - drag_start_).manhattanLength() >=
          QApplication::startDragDistance()) {
    dragging_ = true;
    QToolTip::hideText();
    tooltip_ = -1;
  }
  if (dragging_) {
    if (!rect().adjusted(-8, -8, 8, 8).contains(point) && drag_row_ >= ActionRowCount()) {
      const auto id = items_[static_cast<size_t>(drag_row_ - ActionRowCount())].bookmark.id;
      dragging_ = false; drag_row_ = -1; drag_gap_ = -1; pressed_ = -1;
      auto* data = new QMimeData(); data->setText(QString::fromStdString(id));
      QDrag drag(this); drag.setMimeData(data); drag.exec(Qt::MoveAction);
      update(); return;
    }
    const int gap = DragGapAt(point.y());
    if (gap != drag_gap_) {
      drag_gap_ = gap;
      update();
    }
  }
  if (index != tooltip_ && !dragging_) {
    tooltip_ = index;
    if (index >= 0) {
      QString text;
      if (index == menu_row_) {
        const int hidden = static_cast<int>(items_.size()) - visible_;
        text = hidden > 0 ? QString::fromUtf8("书签菜单（另有 %1 条）").arg(hidden)
                          : QString::fromUtf8("书签菜单");
      } else if (index == add_row_) {
        text = QString::fromUtf8("收藏当前页面");
      } else {
        text = items_[static_cast<size_t>(index - ActionRowCount())].label;
      }
      QToolTip::showText(event->globalPosition().toPoint(), text, this,
                         RowRect(index));
    } else {
      QToolTip::hideText();
    }
  }
  QWidget::mouseMoveEvent(event);
}

void SidebarBookmarks::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton) {
    event->ignore();
    return;
  }
  if (dragging_) {
    const int source = pressed_ - ActionRowCount();
    const int gap = drag_gap_;
    dragging_ = false;
    drag_gap_ = -1;
    drag_row_ = -1;
    pressed_ = -1;
    update();
    // 落回原位（前后两道缝）就不用动数据。
    if (store_ != nullptr && source >= 0 && source < visible_ && gap >= 0 &&
        gap != source && gap != source + 1) {
      const std::string source_id =
          items_[static_cast<size_t>(source)].bookmark.id;
      const std::string target_id =
          items_[static_cast<size_t>(gap < visible_ ? gap : visible_ - 1)]
              .bookmark.id;
      const DropPosition position =
          gap < visible_ ? DropPosition::kBefore : DropPosition::kAfter;
      std::string error;
      if (store_->Move(source_id, target_id, position, &error)) {
        if (changed_) {
          changed_();
        }
      } else if (!error.empty()) {
        LogApp("侧栏书签拖动失败: " + error);
      }
    }
    event->accept();
    return;
  }
  const int index = IndexAt(event->position().toPoint());
  if (pressed_ >= 0 && index == pressed_) {
    Activate(index);
  }
  pressed_ = -1;
  update();
  event->accept();
}

void SidebarBookmarks::dragEnterEvent(QDragEnterEvent* event) {
  if (!store_ || !drag_reorder_enabled_ || !store_->Find(event->mimeData()->text().toStdString())) {
    event->ignore(); return;
  }
  event->setDropAction(Qt::MoveAction); event->accept();
}
void SidebarBookmarks::dragMoveEvent(QDragMoveEvent* event) {
  if (!store_ || !drag_reorder_enabled_ || !store_->Find(event->mimeData()->text().toStdString())) {
    event->ignore(); return;
  }
  drag_gap_ = DragGapAt(qRound(event->position().y()));
  event->setDropAction(Qt::MoveAction); event->accept(); update();
}
void SidebarBookmarks::dragLeaveEvent(QDragLeaveEvent* event) {
  drag_gap_ = -1; update(); event->accept();
}
void SidebarBookmarks::dropEvent(QDropEvent* event) {
  if (!store_ || !drag_reorder_enabled_) { event->ignore(); return; }
  const std::string source = event->mimeData()->text().toStdString();
  const int gap = DragGapAt(qRound(event->position().y()));
  std::string target;
  bool after = false;
  if (gap >= 0 && gap < visible_) target = items_[gap].bookmark.id;
  else if (visible_ > 0) { target = items_[visible_ - 1].bookmark.id; after = true; }
  std::string error;
  const bool changed = store_->MovePinned(source, target, after, &error);
  drag_gap_ = -1;
  if (changed) { Reload(); if (changed_) changed_(); event->setDropAction(Qt::MoveAction); event->accept(); }
  else event->ignore();
  update();
}

void SidebarBookmarks::leaveEvent(QEvent* event) {
  // 不清 pressed_：按下后 Qt 持有鼠标抓取，真正松开时 release 仍会送到这里
  // （坐标可能在控件外，index=-1 自然作废）。而工具提示、合成鼠标消息都可能
  // 触发一次瞬时 Leave，清掉会让一次正常的点击收不到 Activate。
  SetHover(-1);
  tooltip_ = -1;
  QToolTip::hideText();
  update();
  QWidget::leaveEvent(event);
}

QPoint SidebarBookmarks::AnchorGlobal(const QRect& rect, int menu_width,
                                      int menu_height) const {
  const QRect global_rect(mapToGlobal(rect.topLeft()), rect.size());
  if (popup_anchor_) {
    return popup_anchor_(global_rect, menu_width, menu_height);
  }
  return global_rect.bottomLeft() + QPoint(2, 2);
}

void SidebarBookmarks::Activate(int index) {
  if (index < 0) {
    return;
  }
  if (index == menu_row_) {
    ShowMoreMenu(index);
    return;
  }
  if (index == add_row_) {
    if (add_) {
      add_();
    }
    return;
  }
  if (store_ == nullptr) {
    return;
  }
  const Item& item = items_[static_cast<size_t>(index - ActionRowCount())];
  if (item.bookmark.is_folder) {
    ShowBookmarkFolderMenu(
        this,
        [this, index](const QSize& size) {
          return AnchorGlobal(RowRect(index), size.width(), size.height());
        },
        store_, item.bookmark.id, navigate_);
    return;
  }
  if (navigate_ && !item.bookmark.url.empty()) {
    navigate_(item.bookmark.url);
  }
}

int SidebarBookmarks::DragGapAt(int y) const {
  if (visible_ <= 0) {
    return -1;
  }
  for (int index = 0; index < visible_; ++index) {
    if (y < RowRect(ActionRowCount() + index).center().y()) {
      return index;
    }
  }
  return visible_;
}

void SidebarBookmarks::ShowMoreMenu(int index) {
  if (store_ == nullptr) {
    return;
  }
  ShowBookmarkOverflowMenu(
      this,
      [this, index](const QSize& size) {
        return AnchorGlobal(RowRect(index), size.width(), size.height());
      },
      store_, visible_, navigate_);
}

void SidebarBookmarks::ShowContextMenu(int index, const QPoint& global) {
  const int item = index - ActionRowCount();
  if (store_ == nullptr || item < 0 ||
      item >= static_cast<int>(items_.size())) {
    return;
  }
  ShowBookmarkContextMenu(this, global, store_,
                          items_[static_cast<size_t>(item)].bookmark.id,
                          current_url_, changed_);
}

bool SidebarBookmarks::LogEnabled() const {
  static const bool enabled = [] {
    wchar_t flag[4] = {};
    return ::GetEnvironmentVariableW(L"GRANCYPHER_LOG_SIDEBAR", flag, 4) > 0;
  }();
  return enabled;
}

void SidebarBookmarks::LogSummary() {
  logged_visible_ = visible_;
  LogApp("侧栏书签: 共 " + std::to_string(items_.size()) + " 条，显示 " +
         std::to_string(visible_) + " 条" +
         (show_items_ ? "" : "（非聚合模式，仅保留菜单按钮）"));
}

void SidebarBookmarks::LogGeometry() const {
  QWidget* top = window();
  if (top == nullptr) {
    return;
  }
  for (int index = 0; index < RowCount(); ++index) {
    const QRect box = RowRect(index);
    const QPoint origin = mapTo(top, box.topLeft());
    if (index == menu_row_) {
      LogApp("侧栏书签菜单 @ " + std::to_string(origin.x()) + "," +
             std::to_string(origin.y()) + " " + std::to_string(box.width()) +
             "x" + std::to_string(box.height()));
      continue;
    }
    if (index == add_row_) {
      LogApp("侧栏书签加号 @ " + std::to_string(origin.x()) + "," +
             std::to_string(origin.y()) + " " + std::to_string(box.width()) +
             "x" + std::to_string(box.height()));
      continue;
    }
    LogApp("侧栏书签项 " + std::to_string(index - ActionRowCount()) + " @ " +
           std::to_string(origin.x()) + "," + std::to_string(origin.y()) + " " +
           std::to_string(box.width()) + "x" + std::to_string(box.height()));
  }
}

}  // namespace grancypher
