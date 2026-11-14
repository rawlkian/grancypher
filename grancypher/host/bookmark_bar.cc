#include <ElaSoftHighlight.h>
// Copyright 2026 Grancypher. All rights reserved.
//
// 内嵌书签栏实现。设计说明见头文件。

#include "grancypher/host/bookmark_bar.h"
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
#include <QtGui/QFontMetrics>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QPen>
#include <QtGui/QResizeEvent>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>

#include <ElaFluentIcon.h>
#include <ElaTheme.h>

#include "grancypher/core/bookmark_store.h"
#include "grancypher/host/bookmark_actions.h"
#include "grancypher/host/bookmark_visuals.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/nav_rail.h"

namespace grancypher {
namespace {

// 旧版 MainWindow 里的那一套基准尺寸（scale = 1）。
constexpr double kRowHeight = 24;
constexpr double kCell = 22;
constexpr double kIcon = 20;
constexpr double kCorner = 5;
constexpr double kIconMarginX = 1;
constexpr double kFullMarginX = 2;
constexpr double kFullMaxWidth = 102;
constexpr double kFullTextMaxWidth = 60;
constexpr double kFullFontSize = 12;
constexpr double kFullSpacing = 4;
// 贴边栏的内边距。顶部/底部栏直接夹在标题栏和页面内容之间，没有这圈
// 留白时图标会顶在边上；水平方向只留一点，太宽会和竖栏的缩进打架。
constexpr double kBarPadX = 6;
constexpr double kBarPadY = 4;
// 单行横向滚动的步长：完整模式 106 / 图标模式 24。
constexpr double kWheelStepFull = 106;
constexpr double kWheelStepIcon = 24;

QFont UiFont(double pixel_size, bool bold = false) {
  QFont font = QApplication::font();
  font.setPixelSize(std::max(1, static_cast<int>(std::lround(pixel_size))));
  font.setBold(bold);
  return font;
}

bool DarkMode() { return eTheme->getThemeMode() == ElaThemeType::Dark; }

// 旧版 CompactBookmarkTitle：逐字量宽，超过 max_width 就截断并补省略号。
// 省略号自己也要占宽，得先从 max_width 里扣掉，否则截出来的字符串会比
// 预留宽度更宽——格子宽现在是照着文字量的，多出来的那点会直接压到下一格。
QString CompactTitle(const QString& title, const QFont& font, double max_width) {
  const QFontMetrics metrics(font);
  if (metrics.horizontalAdvance(title) <= max_width) {
    return title;
  }
  const double keep = std::max(
      0.0, max_width - metrics.horizontalAdvance(QString::fromUtf8("…")));
  QString visible;
  for (int i = 0; i < title.size(); ++i) {
    const int step =
        (title.at(i).isHighSurrogate() && i + 1 < title.size()) ? 2 : 1;
    const QString next = visible + title.mid(i, step);
    if (metrics.horizontalAdvance(next) > keep) {
      return visible + QString::fromUtf8("…");
    }
    visible = next;
    i += step - 1;
  }
  return visible;
}

}  // namespace

BookmarkBar::BookmarkBar(QWidget* parent) : QWidget(parent) {
  setAcceptDrops(true);
  // 不能设 WA_OpaquePaintEvent：paintEvent 故意不铺底色（要和标题栏、竖栏
  // 共用同一块窗口表面），再声明「每个像素我自己画」就等于谁都不画——
  // 纯色模式下 backing store 里这块从没被写过，量出来是 (0,0,0) 一条黑带，
  // 而标题栏是 (29,49,63)。交给 Qt 擦背景，和 NavRail 走同一条路径。
  setMouseTracking(true);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setCursor(Qt::ArrowCursor);
}

BookmarkBar::~BookmarkBar() {
  if (icons_ != nullptr && icon_observer_ != 0) {
    icons_->RemoveObserver(icon_observer_);
  }
}

void BookmarkBar::SetStore(BookmarkStore* store) {
  store_ = store;
  Reload();
}

void BookmarkBar::SetIconCache(BookmarkIconCache* icons) {
  if (icons_ != nullptr && icon_observer_ != 0) {
    icons_->RemoveObserver(icon_observer_);
    icon_observer_ = 0;
  }
  icons_ = icons;
  if (icons_ != nullptr) {
    // 远程图标下载完要重画。用观察者 token 注册，析构时能精确注销。
    icon_observer_ = icons_->AddObserver([this] { update(); });
  }
  update();
}

void BookmarkBar::SetScale(double scale) {
  scale_ = std::clamp(scale, 0.5, 3.0);
  Reload();
}

void BookmarkBar::ApplyIconSettings(const AppSettings& settings) {
  const auto hidden = [&settings](const char* id) {
    return std::find(settings.hidden_tools.begin(), settings.hidden_tools.end(),
                     id) != settings.hidden_tools.end();
  };
  const bool show_menu = !hidden(kBookmarkMenuIconId);
  const bool show_add = !hidden(kAddBookmarkIconId);
  const auto order = NormalizeItemOrder(
      settings.tool_order, {kBookmarkMenuIconId, kAddBookmarkIconId});
  const bool menu_first =
      order.empty() || order.front() == kBookmarkMenuIconId;
  if (show_menu == show_menu_ && show_add == show_add_ &&
      menu_first == menu_first_) {
    return;
  }
  show_menu_ = show_menu;
  show_add_ = show_add;
  menu_first_ = menu_first;
  Reload();
}

void BookmarkBar::SetDisplay(BookmarkFloatDisplay display) {
  if (display_ == display) {
    return;
  }
  display_ = display;
  Reload();
}

void BookmarkBar::SetMaxRows(int rows) {
  max_rows_ = std::clamp(rows, 1, 3);
  Reload();
}

void BookmarkBar::SetDragReorderEnabled(bool enabled) {
  drag_reorder_enabled_ = enabled;
}

void BookmarkBar::SetPopupBelow(bool below) { popup_below_ = below; }

void BookmarkBar::SetNavigateCallback(
    std::function<void(const std::string& url)> callback) {
  on_navigate_ = std::move(callback);
}

void BookmarkBar::SetAddCallback(std::function<void()> callback) {
  on_add_ = std::move(callback);
}

void BookmarkBar::SetMenuCallback(
    std::function<void(const QRect&)> callback) {
  on_menu_ = std::move(callback);
}

void BookmarkBar::SetCurrentUrlCallback(std::function<std::string()> callback) {
  on_current_url_ = std::move(callback);
}

void BookmarkBar::SetChangedCallback(std::function<void()> callback) {
  on_changed_ = std::move(callback);
}

int BookmarkBar::Scaled(double base) const {
  return std::max(1, static_cast<int>(std::lround(base * scale_)));
}

void BookmarkBar::Reload() {
  scroll_x_ = 0;
  scroll_row_ = 0;
  drag_source_ = -1;
  drag_target_ = -1;
  dragging_ = false;
  hover_ = -1;
  pressed_ = -1;
  Layout();
  updateGeometry();
  update();
}

void BookmarkBar::Layout() {
  items_.clear();
  content_width_ = 0;
  content_rows_ = 1;

  const int row_h = Scaled(kRowHeight);
  const int cell = Scaled(kCell);
  const int pad_x = Scaled(kBarPadX);
  const int pad_y = Scaled(kBarPadY);
  const bool full = display_ == BookmarkFloatDisplay::kFull;
  // 完整模式的最大格子宽还要受可用宽度约束，别让一个书签把整条占满。
  const int available = std::max(cell, width() - pad_x);
  const int icon_width = cell + Scaled(kIconMarginX) * 2;
  // 完整模式里除文字之外的那一圈：左右留白 + 图标 + 图标两侧间距。
  const int full_chrome = Scaled(kFullMarginX) * 2 + Scaled(kIcon) +
                          Scaled(kFullSpacing) * 2;
  const int max_full_width =
      std::max(icon_width, std::min(Scaled(kFullMaxWidth), available - Scaled(4)));
  // 文字能占多宽：102 那套上限和「栏快被一个书签占满」哪个更紧就用哪个。
  full_text_max_ = std::max(0, std::min(Scaled(kFullTextMaxWidth),
                                        max_full_width - full_chrome));

  if (store_ == nullptr) {
    return;
  }

  const QFont text_font = UiFont(Scaled(kFullFontSize));
  const QFontMetrics text_metrics(text_font);

  int row = 0;
  int x = pad_x;
  const auto append = [&](Item item, int width) {
    // 折行规则与旧版一致：只有 maxRows>1 才折，且当前行已经有东西。
    if (max_rows_ > 1 && !items_.empty() && x + width > available) {
      ++row;
      x = pad_x;
    }
    item.rect = QRectF(x, pad_y + row * row_h, width, row_h);
    items_.push_back(item);
    x += width;
  };

  // 书签区两个工具按钮的显隐和先后跟图标管理一致：竖栏、贴边栏、悬浮栏
  // 读的是同一份 HiddenTools / ToolOrder。
  for (int pass = 0; pass < 2; ++pass) {
    const int tool = menu_first_ ? pass + 1 : 2 - pass;
    if ((tool == 1 && !show_menu_) || (tool == 2 && !show_add_)) {
      continue;
    }
    Item item;
    item.tool = tool;
    append(item, icon_width);
  }

  for (const Bookmark* bookmark : store_->SidebarBookmarks()) {
    if (bookmark == nullptr) {
      continue;
    }
    Item item;
    item.bookmark = bookmark;
    int width = icon_width;
    if (full) {
      // 102 是上限不是定宽：两个字的主页不该和十个字的长标题占一样大的格子。
      const int text_width = std::min(
          text_metrics.horizontalAdvance(
              QString::fromStdString(bookmark->title)),
          full_text_max_);
      width = std::max(icon_width, full_chrome + text_width);
    }
    append(item, width);
  }

  // 右侧也留出同样的白：滚到底时最后一格不贴边。
  content_width_ = x + pad_x;
  content_rows_ = row + 1;

  // 排查用：星标是书签栏的第一格，探测脚本照着这个坐标点它。
  static const bool log_geometry = [] {
    wchar_t flag[4] = {};
    return ::GetEnvironmentVariableW(L"GRANCYPHER_LOG_SIDEBAR", flag, 4) > 0;
  }();
  if (log_geometry && !items_.empty()) {
    QWidget* top = window();
    if (top == nullptr) {
      top = this;
    }
    const QPoint origin =
        mapTo(top, QPoint(static_cast<int>(std::lround(items_[0].rect.left())),
                          static_cast<int>(std::lround(items_[0].rect.top()))));
    LogApp("书签栏星标 @ " + std::to_string(origin.x()) + "," +
           std::to_string(origin.y()) + " " +
           std::to_string(static_cast<int>(items_[0].rect.width())) + "x" +
           std::to_string(static_cast<int>(items_[0].rect.height())));
    // 每格宽度按顺序再列一遍：前两格是星标和加号，之后就是书签本身，
    // 顺序和 bookmarks.json 一致，探测脚本据此核对「格子有没有跟着标题收」。
    std::string widths = "书签栏格子宽:";
    for (const Item& item : items_) {
      widths += " " + std::to_string(static_cast<int>(item.rect.width()));
    }
    LogApp(std::move(widths));
  }

  // 夹住滚动量：内容变少（删了书签、窗口变宽）之后不能让视图停在空白处。
  if (max_rows_ > 1) {
    const int visible_rows = std::min(max_rows_, content_rows_);
    scroll_row_ = std::clamp(scroll_row_, 0, std::max(0, content_rows_ - visible_rows));
  } else {
    scroll_x_ = std::clamp(scroll_x_, 0, std::max(0, content_width_ - width()));
  }

  // 栏高跟着折行结果走。必须判等再设：值不变时 setFixedHeight 不会发新事件，
  // 但无条件设会在「resizeEvent → setFixedHeight → resizeEvent」之间来回绕。
  const int target_height = PreferredHeight();
  if (height() != target_height) {
    setFixedHeight(target_height);
  }
}

QRectF BookmarkBar::VisibleItemRect(int index) const {
  if (index < 0 || index >= static_cast<int>(items_.size())) {
    return QRectF();
  }
  // 折行模式按行滚、单行模式按像素横滚，和 paintEvent 用同一套偏移。
  const QPointF offset =
      max_rows_ > 1 ? QPointF(0, scroll_row_ * Scaled(kRowHeight))
                    : QPointF(scroll_x_, 0);
  return items_[static_cast<size_t>(index)].rect.translated(-offset);
}

int BookmarkBar::PreferredHeight() const {
  const int row_h = Scaled(kRowHeight);
  const int rows = std::min(max_rows_, std::max(1, content_rows_));
  return rows * row_h + Scaled(kBarPadY) * 2;
}

QSize BookmarkBar::sizeHint() const {
  return QSize(std::max(1, content_width_), PreferredHeight());
}

QSize BookmarkBar::minimumSizeHint() const {
  // 至少放得下两个工具按钮，否则滚轮也没得滚。
  return QSize(Scaled(kCell) * 4, PreferredHeight());
}

void BookmarkBar::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  Layout();
}

void BookmarkBar::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  // 不铺底色：书签栏和标题栏、侧栏共用同一块窗口表面（纯色时是
  // ElaWindow 的渐变色，材质生效时是底下的系统材质）。也不画分隔线：
  // 栏和游戏区之间留的是同一块表面，硬画一条 BasicBorder 会平白多出
  // 一道横线。

  const int row_h = Scaled(kRowHeight);
  const int cell = Scaled(kCell);
  const int icon_side = Scaled(kIcon);
  const int corner = Scaled(kCorner);
  const bool dark = DarkMode();
  // 星标和加号跟竖栏里那两个固定行一致，用强调色而不是正文色。
  const QColor accent = ElaThemeColor(eTheme->getThemeMode(), PrimaryNormal);
  const QPointF offset = max_rows_ > 1
                             ? QPointF(0, scroll_row_ * row_h)
                             : QPointF(scroll_x_, 0);

  painter.setFont(UiFont(Scaled(kFullFontSize)));
  // 截断阈值和 Layout() 量格子宽用的是同一个数，两边不会一个截得早一个留白。
  const int text_max = full_text_max_;

  for (size_t index = 0; index < items_.size(); ++index) {
    const Item& item = items_[index];
    const QRectF box = item.rect.translated(-offset);
    if (!event->region().intersects(box.adjusted(-3, -3, 3, 3).toAlignedRect())) continue;
    if (box.right() < 0 || box.left() > width() || box.bottom() < 0 ||
        box.top() > height()) {
      continue;
    }

    // 格子内部再缩一圈当按钮底，图标模式左右各留 1px，完整模式留 2px。
    const int inset = display_ == BookmarkFloatDisplay::kFull
                          ? Scaled(kFullMarginX)
                          : Scaled(kIconMarginX);
    const QRectF button = box.adjusted(inset, Scaled(1), -inset, -Scaled(1));

    const bool is_hover = static_cast<int>(index) == hover_;
    const bool is_pressed = static_cast<int>(index) == pressed_;
    if (is_hover || is_pressed) {
      painter.setPen(Qt::NoPen);
      // ElaThemeColor 是宏，第二个参数会被拼成 ElaThemeType::<名字>，
      // 所以不能塞三元表达式。
      if (is_pressed) {
        painter.setBrush(ElaThemeColor(eTheme->getThemeMode(), BasicPress));
      } else {
        painter.setBrush(ElaThemeColor(eTheme->getThemeMode(), BasicHover));
      }
      painter.drawRoundedRect(button, Scaled(kCorner), Scaled(kCorner));
    }

    if (item.tool != 0) {
      // 工具按钮：打开书签（星标）/ 收藏当前页（加号）。
      const char16_t glyph = ElaFluentIcon::GlyphFor(
          item.tool == 1 ? ElaIconType::BookBookmark : ElaIconType::Star);
      const QRectF icon_box(button.center().x() - icon_side / 2.0,
                            button.center().y() - icon_side / 2.0, icon_side,
                            icon_side);
      painter.setPen(accent);
      if (ElaFluentIcon::PaintLegacyTool(painter,
              item.tool == 1 ? ElaIconType::BookBookmark : ElaIconType::Star, icon_box, accent)) {
      } else if (glyph != 0) {
        QFont font = ElaFluentIcon::FontFamily().isEmpty()
                         ? UiFont(icon_side)
                         : QFont(ElaFluentIcon::FontFamily());
        font.setPixelSize(icon_side);
        painter.setFont(font);
        painter.drawText(icon_box, Qt::AlignCenter, QString(QChar(glyph)));
      } else {
        // 系统没有 Fluent 字体时退化成一个简单的圆点，不会出现方框。
        painter.setBrush(accent);
        painter.setPen(Qt::NoPen);
        painter.drawEllipse(icon_box.adjusted(icon_side * 0.3, icon_side * 0.3,
                                             -icon_side * 0.3, -icon_side * 0.3));
      }
      painter.setFont(UiFont(Scaled(kFullFontSize)));
      continue;
    }

    if (item.bookmark == nullptr) {
      continue;
    }

    const bool full = display_ == BookmarkFloatDisplay::kFull;
    QRectF icon_box;
    if (full) {
      const double pad = Scaled(kFullSpacing);
      icon_box = QRectF(button.left() + pad,
                        button.center().y() - icon_side / 2.0, icon_side,
                        icon_side);
    } else {
      icon_box = QRectF(button.center().x() - icon_side / 2.0,
                        button.center().y() - icon_side / 2.0, icon_side,
                        icon_side);
    }
    if (icons_ != nullptr) {
      icons_->Paint(&painter, icon_box, *item.bookmark, dark);
    }

    if (full) {
      const double text_left = icon_box.right() + Scaled(kFullSpacing);
      const QRectF text_box(text_left, button.top(),
                            std::max(0.0, button.right() - text_left),
                            button.height());
      painter.setPen(ElaThemeColor(eTheme->getThemeMode(), BasicText));
      painter.setFont(UiFont(Scaled(kFullFontSize)));
      painter.drawText(text_box, Qt::AlignLeft | Qt::AlignVCenter,
                       CompactTitle(QString::fromStdString(item.bookmark->title),
                                    painter.font(), text_max));
    }
  }

  // 拖动排序的插入位置指示条。
  if (dragging_ && drag_target_ >= 0 &&
      drag_target_ < static_cast<int>(items_.size())) {
    const QRectF target = items_[drag_target_].rect.translated(-offset);
    const double x = drag_after_ ? target.right() : target.left();
    painter.setPen(QPen(ElaThemeColor(eTheme->getThemeMode(), PrimaryNormal),
                        std::max(2.0, 2.0 * scale_)));
    painter.drawLine(QPointF(x, target.top() + Scaled(2)),
                     QPointF(x, target.bottom() - Scaled(2)));
  }
}

int BookmarkBar::HitTest(const QPointF& point) const {
  const int row_h = Scaled(kRowHeight);
  const QPointF offset = max_rows_ > 1
                             ? QPointF(0, scroll_row_ * row_h)
                             : QPointF(scroll_x_, 0);
  const QPointF local = point + offset;
  for (size_t index = 0; index < items_.size(); ++index) {
    if (items_[index].rect.contains(local)) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

QPointF BookmarkBar::ClampToBar(const QPointF& point) const {
  const double max_x = std::max(0.0, width() - 1.0);
  const double max_y = std::max(0.0, height() - 1.0);
  return QPointF(std::clamp(point.x(), 0.0, max_x),
                 std::clamp(point.y(), 0.0, max_y));
}

void BookmarkBar::mousePressEvent(QMouseEvent* event) {
  const int index = HitTest(event->position());
  pressed_ = index;
  drag_origin_ = event->position();
  if (event->button() == Qt::RightButton) {
    if (index >= 0 && items_[index].bookmark != nullptr) {
      ShowContextMenu(index, event->globalPosition().toPoint());
    }
    pressed_ = -1;
    return;
  }
  if (event->button() != Qt::LeftButton) {
    QWidget::mousePressEvent(event);
    return;
  }
  if (index >= 0 && items_[index].bookmark != nullptr && drag_reorder_enabled_) {
    drag_source_ = index;
  }
  update();
}

void BookmarkBar::mouseMoveEvent(QMouseEvent* event) {
  // 命中测试用夹进栏内的坐标：拖动时鼠标稍微滑出这条细栏很常见，
  // 直接拿越界坐标 HitTest 会得到 -1，目标一丢松手就什么都不会发生。
  const QPointF point = ClampToBar(event->position());
  const int index = HitTest(point);
  if (index != hover_) {
    hover_ = index;
    update();
  }
  if (drag_source_ < 0 || !drag_reorder_enabled_) {
    return;
  }
  // 4px 死区：手抖一下不该被当成拖动。
  if (!dragging_ &&
      (event->position() - drag_origin_).manhattanLength() < 4.0) {
    return;
  }
  dragging_ = true;
  if (!rect().adjusted(-8, -8, 8, 8).contains(event->position().toPoint()) &&
      items_[drag_source_].bookmark != nullptr) {
    const std::string id = items_[drag_source_].bookmark->id;
    dragging_ = false; drag_source_ = -1; drag_target_ = -1; pressed_ = -1;
    auto* data = new QMimeData(); data->setText(QString::fromStdString(id));
    QDrag drag(this); drag.setMimeData(data); drag.exec(Qt::MoveAction);
    update(); return;
  }
  if (index >= 0) {
    drag_target_ = index;
    // 横向栏：落在格子左半 → 插到前面，右半 → 插到后面。
    const QRectF box = items_[index].rect;
    drag_after_ = point.x() + (max_rows_ > 1 ? 0 : scroll_x_) > box.center().x();
  }
  // index < 0（滑到最右侧空白）时保留上一次的目标，松手仍然按它排序。
  update();
}

void BookmarkBar::mouseReleaseEvent(QMouseEvent* event) {
  const QPointF point = ClampToBar(event->position());
  const int index = HitTest(point);
  if (dragging_ && drag_source_ >= 0 && drag_target_ >= 0) {
    // 用拖动过程中记录的目标：松手瞬间偏出目标格也不该把整次拖动丢掉。
    CommitDrag(drag_source_, drag_target_, point);
  } else if (!dragging_ && index >= 0 && index == pressed_) {
    // 单击：工具按钮走各自回调，书签走导航或文件夹菜单。
    const Item& item = items_[index];
    if (item.tool == 1) {
      if (on_menu_) {
        const QRectF box = VisibleItemRect(index);
        on_menu_(QRect(mapToGlobal(
                           QPoint(static_cast<int>(std::lround(box.left())), 0)),
                       QSize(static_cast<int>(std::lround(box.width())),
                             height())));
      }
    } else if (item.tool == 2) {
      if (on_add_) {
        on_add_();
      }
    } else if (item.bookmark != nullptr) {
      if (item.bookmark->is_folder) {
        ShowFolderMenu(index);
      } else if (on_navigate_) {
        on_navigate_(item.bookmark->url);
      }
    }
  }
  dragging_ = false;
  drag_source_ = -1;
  drag_target_ = -1;
  pressed_ = -1;
  update();
}

void BookmarkBar::CommitDrag(int source_index, int target_index,
                             const QPointF& point) {
  if (store_ == nullptr || source_index == target_index) {
    return;
  }
  if (source_index < 0 || source_index >= static_cast<int>(items_.size()) ||
      target_index < 0 || target_index >= static_cast<int>(items_.size())) {
    return;
  }
  const Bookmark* source = items_[source_index].bookmark;
  const Bookmark* target = items_[target_index].bookmark;
  if (source == nullptr || target == nullptr) {
    return;
  }
  // Move() 会重排 store_ 里的数组，之后 source/target 这两个指针指向的内容
  // 就不再是原来那两条了（甚至可能已经失效）。先把要用的字段拷出来。
  const std::string source_id = source->id;
  const std::string source_title = source->title;
  const std::string target_id = target->id;
  const std::string target_title = target->title;
  const QRectF box = items_[target_index].rect;
  const bool after =
      point.x() + (max_rows_ > 1 ? 0 : scroll_x_) > box.center().x();
  std::string error;
  if (store_->Move(source_id, target_id,
                   after ? DropPosition::kAfter : DropPosition::kBefore,
                   &error)) {
    LogApp("书签重排: " + source_title + (after ? " → " : " ← ") +
           target_title);
    if (on_changed_) {
      on_changed_();
    }
  } else if (!error.empty()) {
    LogApp("书签重排失败: " + error);
  }
}

void BookmarkBar::dragEnterEvent(QDragEnterEvent* event) {
  if (!store_ || !drag_reorder_enabled_ ||
      !store_->Find(event->mimeData()->text().toStdString())) { event->ignore(); return; }
  event->setDropAction(Qt::MoveAction); event->accept();
}

void BookmarkBar::dragMoveEvent(QDragMoveEvent* event) {
  if (!store_ || !drag_reorder_enabled_ ||
      !store_->Find(event->mimeData()->text().toStdString())) { event->ignore(); return; }
  drag_target_ = HitTest(event->position());
  drag_after_ = drag_target_ >= 0 && event->position().x() > VisibleItemRect(drag_target_).center().x();
  dragging_ = true;
  event->setDropAction(Qt::MoveAction); event->accept(); update();
}

void BookmarkBar::dragLeaveEvent(QDragLeaveEvent* event) {
  dragging_ = false; drag_target_ = -1; update(); event->accept();
}

void BookmarkBar::dropEvent(QDropEvent* event) {
  if (!store_ || !drag_reorder_enabled_) { event->ignore(); return; }
  const std::string source = event->mimeData()->text().toStdString();
  const int index = HitTest(event->position());
  std::string target;
  bool after = false;
  if (index >= 0 && items_[index].bookmark) {
    target = items_[index].bookmark->id;
    after = event->position().x() > VisibleItemRect(index).center().x();
  } else if (index < 0) {
    for (auto it = items_.rbegin(); it != items_.rend(); ++it)
      if (it->bookmark && it->bookmark->id != source) { target = it->bookmark->id; after = true; break; }
  }
  std::string error;
  const bool changed = store_->MovePinned(source, target, after, &error);
  dragging_ = false; drag_target_ = -1;
  if (changed) { Reload(); if (on_changed_) on_changed_(); }
  if (!error.empty()) LogApp("书签栏拖放失败: " + error);
  if (changed) { event->setDropAction(Qt::MoveAction); event->accept(); }
  else event->ignore();
  update();
}

void BookmarkBar::ShowFolderMenu(int index) {
  if (store_ == nullptr || index < 0 ||
      index >= static_cast<int>(items_.size())) {
    return;
  }
  const Bookmark* folder = items_[index].bookmark;
  if (folder == nullptr) {
    return;
  }
  const std::string folder_id = folder->id;
  const QRectF box = VisibleItemRect(index);
  ShowBookmarkFolderMenu(
      this,
      [this, box](const QSize& size) {
        QPoint point(static_cast<int>(std::lround(box.left())),
                     popup_below_ ? height() : 0);
        point = mapToGlobal(point);
        if (!popup_below_) {
          point.ry() -= size.height();
        }
        return point;
      },
      store_, folder_id, on_navigate_);
}

void BookmarkBar::ShowContextMenu(int index, const QPoint& global) {
  if (index < 0 || index >= static_cast<int>(items_.size())) {
    return;
  }
  const Bookmark* bookmark = items_[index].bookmark;
  if (bookmark == nullptr) {
    return;
  }
  const std::string id = bookmark->id;
  ShowBookmarkContextMenu(this, global, store_, id, on_current_url_,
                          on_changed_);
}

void BookmarkBar::wheelEvent(QWheelEvent* event) {
  const int delta = event->angleDelta().y();
  if (delta == 0) {
    QWidget::wheelEvent(event);
    return;
  }
  const int direction = delta > 0 ? -1 : 1;
  if (max_rows_ == 1) {
    const int step = Scaled(display_ == BookmarkFloatDisplay::kFull
                                ? kWheelStepFull
                                : kWheelStepIcon);
    const int limit = std::max(0, content_width_ - width());
    scroll_x_ = std::clamp(scroll_x_ + direction * step, 0, limit);
  } else {
    const int limit = std::max(0, content_rows_ - max_rows_);
    scroll_row_ = std::clamp(scroll_row_ + direction, 0, limit);
  }
  update();
  event->accept();
}

void BookmarkBar::leaveEvent(QEvent* event) {
  QWidget::leaveEvent(event);
  if (hover_ != -1) {
    const int previous = hover_;
    hover_ = -1;
    update(VisibleItemRect(previous).adjusted(-3, -3, 3, 3).toAlignedRect());
  }
}

}  // namespace grancypher
