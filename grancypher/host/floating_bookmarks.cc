#include <ElaSoftHighlight.h>
// Copyright 2026 Grancypher. All rights reserved.
//
// 悬浮书签栏实现。设计说明见头文件。

#include "grancypher/host/floating_bookmarks.h"

#include <algorithm>
#include <cmath>

#include <QtCore/QTimer>
#include <QtCore/QMimeData>
#include <QtGui/QDrag>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDragLeaveEvent>
#include <QtGui/QDropEvent>
#include <QtWidgets/QToolTip>
#include "grancypher/core/floating_bookmark_policy.h"
#include <QtGui/QEnterEvent>
#include <QtGui/QFontMetrics>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QScreen>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>

#include <ElaFluentIcon.h>
#include <ElaTheme.h>

#include "grancypher/core/bookmark_store.h"
#include "grancypher/host/bookmark_actions.h"
#include "grancypher/host/bookmark_visuals.h"
#include "grancypher/host/host_log.h"

namespace grancypher {
namespace {

// 旧版 FloatingBookmarkWindow 的基准尺寸（scale = 1）。
constexpr double kRowHeight = 28;
constexpr double kHandleHeight = 12;
constexpr double kIconSize = 16;
constexpr double kCorner = 4;
constexpr double kSurfaceRadius = 8;
constexpr double kResizeGrip = 10;
constexpr double kRowPadding = 7;
constexpr double kMinFullWidth = 76;
constexpr double kMaxFullWidth = 360;
constexpr double kMinIconWidth = 44;
constexpr double kMaxIconWidth = 120;
constexpr double kFontSize = 12;

QFont UiFont(double pixel_size) {
  QFont font = QApplication::font();
  font.setPixelSize(std::max(1, static_cast<int>(std::lround(pixel_size))));
  return font;
}

QString ElideTitle(const QString& title, const QFont& font, double max_width) {
  const QFontMetrics metrics(font);
  if (metrics.horizontalAdvance(title) <= max_width) {
    return title;
  }
  return metrics.elidedText(title, Qt::ElideRight, static_cast<int>(max_width));
}

bool DarkMode() { return eTheme->getThemeMode() == ElaThemeType::Dark; }

}  // namespace

FloatingBookmarks::FloatingBookmarks(QWidget* owner)
    : QWidget(owner,
              Qt::Tool | Qt::FramelessWindowHint |
                  Qt::WindowDoesNotAcceptFocus),
      owner_(owner) {
  // 这里用分层窗口是**正确**的：面板里没有原生子窗口（见头文件注释）。
  setAttribute(Qt::WA_TranslucentBackground, true);
  setAttribute(Qt::WA_ShowWithoutActivating, true);
  setMouseTracking(true);
  setAcceptDrops(true);
  setWindowTitle(QString::fromUtf8("Grancypher · 书签栏"));

  // 调试开关：沙箱里无法移动真实光标，PostMessage 的 WM_MOUSEMOVE 也不会
  // 产生 Qt 的 enter 事件，所以用这个开关强制展开，专门用来核对展开态布局。
  if (qEnvironmentVariableIsSet("GRANCYPHER_FLOAT_EXPANDED")) {
    expanded_ = true;
  }

  collapse_timer_ = new QTimer(this);
  collapse_timer_->setSingleShot(true);
  collapse_timer_->setInterval(150);
  QObject::connect(collapse_timer_, &QTimer::timeout, this, [this] {
    if (expanded_ && !underMouse() && !menu_open_ && !dragging_ && !resizing_ && !bookmark_dragging_) {
      expanded_ = false;
      Reload();
    }
  });

  // Opt-in integration regression; runs only in an isolated probe profile.
  if (qEnvironmentVariableIsSet("GRANCYPHER_FLOAT_SELFTEST")) {
    QTimer::singleShot(600, this, [this] {
      if (!settings_ || !store_ || !owner_) return;
      const AppSettings saved_settings = *settings_;
      const auto saved_bookmarks = store_->bookmarks();
      const QRect saved_owner = owner_->geometry();
      const auto changed = on_changed_;
      const auto settings_changed = on_settings_changed_;
      on_changed_ = {}; on_settings_changed_ = {};
      int checks = 0, failures = 0;
      const auto check = [&](bool ok, const char* name) {
        ++checks; if (!ok) ++failures;
        LogApp(std::string("[float-test] ") + name + (ok ? " PASS" : " FAIL"));
      };
      settings_->bookmark_bar_scale = 1.5;
      settings_->bookmark_float_display = BookmarkFloatDisplay::kIcons;
      settings_->bookmark_float_side = BookmarkFloatSide::kLeft;
      settings_->bookmark_float_docked = true;
      settings_->auto_flip_docked_panels = false;
      settings_->bookmark_float_offset_x = 0; settings_->bookmark_float_offset_y = 0;
      settings_->bookmark_float_full_width = 160;
      settings_->bookmark_drag_reorder_enabled = true;
      owner_->setGeometry(300, 60, 500, 600);
      std::vector<Bookmark> many;
      for (int i = 0; i < 64; ++i) {
        Bookmark b; b.id = "float-test-" + std::to_string(i);
        b.title = b.id; b.url = "https://example.invalid/" + b.id;
        many.push_back(b);
      }
      *store_ = BookmarkStore(many); expanded_ = false; Reload();
      check(width() == Scaled(44), "compact-default-width");
      const int collapsed_x = x();
      QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(mapToGlobal(QPoint(10, 10))));
      enterEvent(&enter);
      check(expanded_ && width() == Scaled(160) && x() == collapsed_x, "left-hover-expands-right");
      setAttribute(Qt::WA_UnderMouse, false);
      menu_open_ = true;
      QMetaObject::invokeMethod(collapse_timer_, "timeout", Qt::DirectConnection);
      check(expanded_, "menu-holds-expanded");
      menu_open_ = false;
      QMetaObject::invokeMethod(collapse_timer_, "timeout", Qt::DirectConnection);
      check(!expanded_ && width() == Scaled(44), "leave-collapses");
      const int before = visible_count_;
      owner_->resize(owner_->width(), 300); Reposition();
      check(visible_count_ < before, "owner-shrink-rebuilds-capacity");
      owner_->resize(owner_->width(), 600); Reposition();
      check(visible_count_ == before, "owner-grow-restores-capacity");
      const int dock_x = x();
      BeginDrag(QPoint(0, 0)); UpdateDrag(QPoint(90, 60)); EndDrag();
      check(settings_->bookmark_float_docked && x() == dock_x &&
            settings_->bookmark_float_offset_x == 0, "handle-keeps-docking");
      settings_->bookmark_float_docked = false;
      settings_->bookmark_float_display = BookmarkFloatDisplay::kFull;
      Reload();
      BeginResize(QPoint(0, 0)); UpdateResize(QPoint(60, 0)); EndResize();
      const int resized = width();
      check(settings_->bookmark_float_full_width == 200 && resized == 300, "scale-normalized-resize");
      Reload(); check(width() == resized, "reload-keeps-resized-width");
      settings_->bookmark_float_docked = true;
      settings_->bookmark_float_offset_y = 0; Reload();
      check(GripOnLeft(), "left-full-mode-grip");
      const int left_width = width();
      BeginResize(QPoint(0, 0)); UpdateResize(QPoint(-30, 0)); EndResize();
      check(width() == left_width + 30, "left-grip-resize-direction");
      Bookmark folder; folder.id = "folder"; folder.title = "Folder";
      folder.is_folder = true; folder.show_in_sidebar = false;
      Bookmark source; source.id = "source"; source.title = "Source";
      source.url = "https://example.invalid/source"; source.parent_id = "folder";
      source.show_in_sidebar = false;
      Bookmark target; target.id = "target"; target.title = "Target";
      target.url = "https://example.invalid/target";
      *store_ = BookmarkStore({folder, source, target}); Reload();
      QMimeData mime; mime.setText("source");
      QDragEnterEvent drag_enter(QPoint(10, 10), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
      dragEnterEvent(&drag_enter); check(drag_enter.isAccepted(), "accept-external-bookmark");
      int target_row = -1;
      for (int i = 0; i < static_cast<int>(rows_.size()); ++i)
        if (rows_[i].bookmark && rows_[i].bookmark->id == "target") target_row = i;
      const QPoint point(20, target_row >= 0 ? qRound(rows_[target_row].rect.center().y()) : 60);
      QDragMoveEvent drag_move(point, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
      dragMoveEvent(&drag_move);
      QDropEvent drop(point, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
      dropEvent(&drop);
      const Bookmark* moved = store_->Find("source");
      check(drop.isAccepted() && moved && moved->show_in_sidebar &&
          moved->parent_id == std::optional<std::string>("folder") &&
          store_->bookmarks().back().id == "source", "drop-sorts-pins-and-keeps-parent");
      QDropEvent background(QPointF(15, 20), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
      dropEvent(&background);
      const auto pinned = store_->SidebarBookmarks();
      check(!pinned.empty() && pinned.front()->id == "source", "background-drop-pins-first");
      settings_->bookmark_drag_reorder_enabled = false;
      QDropEvent disabled(point, Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
      dropEvent(&disabled); check(!disabled.isAccepted(), "reorder-switch-respected");
      SetAlwaysOnTop(true); check(windowFlags().testFlag(Qt::WindowStaysOnTopHint), "topmost-on");
      SetAlwaysOnTop(false); check(!windowFlags().testFlag(Qt::WindowStaysOnTopHint), "topmost-off");
      check(!RowTitle(0).isEmpty(), "row-tooltips");
      *settings_ = saved_settings; *store_ = BookmarkStore(saved_bookmarks);
      expanded_ = false; owner_->setGeometry(saved_owner);
      on_changed_ = changed; on_settings_changed_ = settings_changed;
      Reload(); if (on_changed_) on_changed_();
      LogApp("[float-test] checks=" + std::to_string(checks) + " failures=" + std::to_string(failures));
    });
  }
}

FloatingBookmarks::~FloatingBookmarks() {
  if (owner_) owner_->setProperty("GrancypherBookmarkDockSpan", QRect());
  if (icons_ != nullptr && icon_observer_ != 0) {
    icons_->RemoveObserver(icon_observer_);
  }
}

void FloatingBookmarks::SetStore(BookmarkStore* store) {
  store_ = store;
  Reload();
}

void FloatingBookmarks::SetIconCache(BookmarkIconCache* icons) {
  if (icons_ != nullptr && icon_observer_ != 0) {
    icons_->RemoveObserver(icon_observer_);
    icon_observer_ = 0;
  }
  icons_ = icons;
  if (icons_ != nullptr) {
    icon_observer_ = icons_->AddObserver([this] { update(); });
  }
  update();
}

void FloatingBookmarks::SetSettings(AppSettings* settings) {
  settings_ = settings;
  last_docked_ = settings && settings->bookmark_float_docked;
  if (settings) SetAlwaysOnTop(settings->window_always_on_top);
}

void FloatingBookmarks::SetAlwaysOnTop(bool enabled) {
  if (windowFlags().testFlag(Qt::WindowStaysOnTopHint) == enabled) return;
  const bool visible = isVisible();
  setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
  if (visible) show();
}

bool FloatingBookmarks::GripOnLeft() const {
  return settings_ && settings_->bookmark_float_docked && dock_left_ &&
      settings_->bookmark_float_display != BookmarkFloatDisplay::kIcons;
}

bool FloatingBookmarks::OnResizeGrip(const QPointF& point) const {
  const int row = HitTest(point);
  if (row >= 0 && rows_[row].kind == RowKind::kHandle) return false;
  return GripOnLeft() ? point.x() < Scaled(kResizeGrip)
                      : point.x() >= width() - Scaled(kResizeGrip);
}

QRect FloatingBookmarks::DockSpan() const {
  if (!settings_ || !owner_) return {};
  const QRect owner = owner_->frameGeometry();
  const bool opens_right = settings_->bookmark_float_docked && dock_left_ &&
      settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons;
  const int occupied = opens_right ? Scaled(kMinIconWidth) : width();
  const qreal dpi = owner_->devicePixelRatioF();
  const qreal tolerance = 8 / dpi;
  if (!opens_right && std::abs(x() + width() - owner.left()) > tolerance &&
      std::abs(x() - owner.right() - 1) > tolerance) return {};
  return QRect(x(), owner.top(), std::max(0, occupied - std::max(1, qRound(2 / dpi))), owner.height());
}

void FloatingBookmarks::SetNavigateCallback(
    std::function<void(const std::string& url)> callback) {
  on_navigate_ = std::move(callback);
}

void FloatingBookmarks::SetAddCallback(std::function<void()> callback) {
  on_add_ = std::move(callback);
}

void FloatingBookmarks::SetMenuCallback(std::function<void(const QPoint&)> callback) {
  on_menu_ = std::move(callback);
}

void FloatingBookmarks::SetCurrentUrlCallback(
    std::function<std::string()> callback) {
  on_current_url_ = std::move(callback);
}

void FloatingBookmarks::SetChangedCallback(std::function<void()> callback) {
  on_changed_ = std::move(callback);
}

void FloatingBookmarks::SetSettingsChangedCallback(
    std::function<void()> callback) {
  on_settings_changed_ = std::move(callback);
}

int FloatingBookmarks::Scaled(double base) const {
  const double scale = settings_ != nullptr ? settings_->bookmark_bar_scale : 1.0;
  return std::max(1, static_cast<int>(std::lround(base * scale)));
}

int FloatingBookmarks::RowHeight() const { return Scaled(kRowHeight); }

int FloatingBookmarks::HandleHeight() const { return Scaled(kHandleHeight); }

bool FloatingBookmarks::ExpandedNow() const {
  if (settings_ == nullptr) {
    return false;
  }
  if (settings_->bookmark_float_display == BookmarkFloatDisplay::kFull) {
    return true;
  }
  return expanded_;
}

int FloatingBookmarks::RestingWidth() const {
  if (settings_ == nullptr) {
    return Scaled(118);
  }
  const bool full = ExpandedNow();
  // 旧版 CurrentWidth：图标态恒为 MinIconWidth（44×scale）。
  // BookmarkFloatIconWidth 在旧版里只写不读（拖动缩放会写，但宽度不读它），
  // 这里保持一致，避免「拖完图标宽度就停在新宽度」的行为差异。
  if (!full) {
    return Scaled(kMinIconWidth);
  }
  const int value = settings_->bookmark_float_full_width;
  const int low = Scaled(kMinFullWidth);
  const int high = Scaled(kMaxFullWidth);
  return std::clamp(Scaled(value), low, high);
}

void FloatingBookmarks::Reload() {
  if (settings_) SetAlwaysOnTop(settings_->window_always_on_top);
  RepositionInternal(true);
  update();
}

void FloatingBookmarks::Reposition() { RepositionInternal(true); update(); }

void FloatingBookmarks::BuildRows() {
  rows_.clear();
  visible_count_ = 0;
  total_pinned_ = 0;
  if (store_ == nullptr || settings_ == nullptr) {
    return;
  }

  const std::vector<const Bookmark*> pinned = store_->SidebarBookmarks();
  total_pinned_ = static_cast<int>(pinned.size());

  const int row_h = RowHeight();
  const int handle_h = HandleHeight();

  // 可用高度：不超出主窗口，也不超出屏幕工作区。
  int available = owner_ != nullptr ? owner_->height() : 600;
  if (QScreen* screen = QGuiApplication::primaryScreen()) {
    available = std::min(available, screen->availableGeometry().height());
  }
  if (owner_ != nullptr) {
    if (QScreen* screen = QGuiApplication::screenAt(owner_->frameGeometry().center())) {
      available = std::min(available, screen->availableGeometry().height());
    }
  }
  const int max_height = std::max(Scaled(58), available - Scaled(16));
  const int max_rows = std::max(2, static_cast<int>((max_height - 2) / row_h));

  // 行数预算与旧版 RefreshBookmarks 完全一致：先保「书签」头行和「收藏」行，
  // 剩下的给书签；书签放不下时留一行做「更多」。
  bool show_handle =
      settings_->bookmark_float_drag_handle_enabled && max_rows >= 3;
  bool show_add =
      max_rows - (show_handle ? 1 : 0) >= (total_pinned_ > 0 ? 3 : 2);
  int fixed = 1 + (show_add ? 1 : 0) + (show_handle ? 1 : 0);
  // 变量不能叫 slots —— 那是 Qt 的宏（Q_SLOTS），会被展开成空。
  int slot_count = std::max(0, max_rows - fixed);
  int visible =
      total_pinned_ <= slot_count ? total_pinned_ : std::max(0, slot_count - 1);
  if (total_pinned_ > 0 && slot_count == 0) {
    show_handle = false;
    show_add = false;
    slot_count = std::max(1, max_rows - 1);
    visible = total_pinned_ <= slot_count ? total_pinned_
                                          : std::max(0, slot_count - 1);
  }
  visible_count_ = visible;

  int y = 0;
  const auto push = [&](RowKind kind, const Bookmark* bookmark, int skip) {
    Row row;
    row.kind = kind;
    row.bookmark = bookmark;
    row.skip = skip;
    const int height = kind == RowKind::kHandle ? handle_h : row_h;
    row.rect = QRectF(0, y, 0, height);
    rows_.push_back(row);
    y += height;
  };

  if (show_handle && settings_->bookmark_float_drag_handle_on_top) {
    push(RowKind::kHandle, nullptr, 0);
  }
  push(RowKind::kHeader, nullptr, 0);
  if (show_add) {
    push(RowKind::kAdd, nullptr, 0);
  }
  for (int index = 0; index < visible; ++index) {
    push(RowKind::kBookmark, pinned[static_cast<size_t>(index)], 0);
  }
  if (visible < total_pinned_) {
    push(RowKind::kOverflow, nullptr, visible);
  }
  if (show_handle && !settings_->bookmark_float_drag_handle_on_top) {
    push(RowKind::kHandle, nullptr, 0);
  }
}

void FloatingBookmarks::RepositionInternal(bool rebuild_rows) {
  if (rebuild_rows) BuildRows();
  if (!settings_) return;
  int height = 2;
  for (const Row& row : rows_) height += qRound(row.rect.height());
  const QRect owner = owner_ ? owner_->frameGeometry() : QRect(0, 0, 800, 600);
  QScreen* screen = QGuiApplication::screenAt(owner.center());
  if (!screen) screen = QGuiApplication::primaryScreen();
  const QRect work = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
  const qreal dpi = owner_ ? owner_->devicePixelRatioF() : devicePixelRatioF();
  const bool docked = settings_->bookmark_float_docked;
  const bool compact = settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons;
  const bool preferred = settings_->bookmark_float_side == BookmarkFloatSide::kLeft ||
      (settings_->bookmark_float_side == BookmarkFloatSide::kOpposite && !settings_->sidebar_on_left);
  // Legacy offsets are physical pixels. Keep that representation on disk.
  if (!docked && last_docked_ && has_positioned_) {
    settings_->bookmark_float_offset_x = (x() - owner.left()) * dpi;
    settings_->bookmark_float_offset_y = (y() - owner.top()) * dpi;
  } else if (!docked && !has_positioned_ && settings_->bookmark_float_offset_x == 0) {
    settings_->bookmark_float_offset_x =
        ((preferred ? owner.left() - RestingWidth() + 2 : owner.right() - 1) - owner.left()) * dpi;
  }
  const auto placement = PlaceFloatingBookmarks(owner.x(), owner.y(), owner.width(), owner.height(),
      work.x(), work.y(), work.width(), work.height(), RestingWidth(), height,
      Scaled(kMinIconWidth), std::clamp(Scaled(settings_->bookmark_float_full_width),
          Scaled(kMinFullWidth), Scaled(kMaxFullWidth)),
      qRound(settings_->bookmark_float_offset_x / dpi), qRound(settings_->bookmark_float_offset_y / dpi),
      compact, docked, settings_->auto_flip_docked_panels,
      resizing_ ? resize_start_left_ : preferred, resizing_, std::max(1, qRound(2 / dpi)));
  dock_left_ = placement.left;
  const QRect target(placement.x, placement.y, placement.width, height);
  if (geometry() != target) setGeometry(target);
  last_docked_ = docked;
  has_positioned_ = true;
  if (owner_) {
    const QRect span = DockSpan();
    owner_->setProperty("GrancypherBookmarkDockSpan", span);
    owner_->setProperty("GrancypherBookmarkAutoFlip", settings_->auto_flip_docked_panels);
  }
  if (qEnvironmentVariableIsSet("GRANCYPHER_LOG_FLOAT"))
    LogApp("悬浮窗几何: -> " + std::to_string(x()) + "," + std::to_string(y()) + " " +
           std::to_string(width()) + "x" + std::to_string(this->height()) +
           (dock_left_ ? " 左" : " 右") + " docked=" + std::to_string(docked));
}

int FloatingBookmarks::HitTest(const QPointF& point) const {
  for (size_t index = 0; index < rows_.size(); ++index) {
    const QRectF box(0, rows_[index].rect.top(), width(),
                     rows_[index].rect.height());
    if (box.contains(point)) {
      return static_cast<int>(index);
    }
  }
  return -1;
}

void FloatingBookmarks::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);

  if (settings_ == nullptr) {
    return;
  }

  // 面板底色与边框都受 BookmarkFloatSurfaceTransparency 影响（1 = 全透明）。
  const double alpha = std::clamp(1.0 - settings_->bookmark_float_surface_transparency,
                                  0.0, 1.0);
  QColor surface = ElaThemeColor(eTheme->getThemeMode(), BasicBase);
  surface.setAlphaF(alpha);
  QColor border = ElaThemeColor(eTheme->getThemeMode(), BasicBorder);
  border.setAlphaF(alpha);

  const QRectF frame = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  painter.setBrush(surface);
  painter.setPen(QPen(border, 1));
  painter.drawRoundedRect(frame, kSurfaceRadius, kSurfaceRadius);

  const int row_h = RowHeight();
  const int icon_side = Scaled(kIconSize);
  const int corner = Scaled(kCorner);
  const int padding = Scaled(kRowPadding);
  const int grip = Scaled(kResizeGrip);
  const bool full = settings_->bookmark_float_display == BookmarkFloatDisplay::kFull ||
                    expanded_;
  const bool show_icons = settings_->bookmark_float_show_icons ||
      settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons;
  const bool dark = DarkMode();
  const int content_right = width() - grip;
  const int content_left = GripOnLeft() ? grip : 0;

  painter.setFont(UiFont(Scaled(kFontSize)));

  for (size_t index = 0; index < rows_.size(); ++index) {
    const Row& row = rows_[index];
    const QRectF box(content_left, row.rect.top(), content_right, row.rect.height());
    if (!event->region().intersects(box.adjusted(-3, -3, 3, 3).toAlignedRect())) continue;

    if (row.kind == RowKind::kHandle) {
      // 把手：贴着面板上/下缘的一条低矮全宽区域，中间三个小点提示可以拖。
      // 色带按面板圆角裁剪，四角才不会露出直角。
      painter.save();
      QPainterPath clip;
      clip.addRoundedRect(frame, kSurfaceRadius, kSurfaceRadius);
      painter.setClipPath(clip);
      painter.setPen(Qt::NoPen);
      painter.setBrush(ElaThemeColor(eTheme->getThemeMode(), BasicHoverAlpha));
      // 贴顶的把手从 0 画到行底，贴底的画到窗口底边：色带和面板边沿重合，
      // 底角的圆角由上面的裁剪直接取自面板路径。
      const bool at_top = row.rect.top() <= 0.5;
      painter.drawRect(QRectF(0, at_top ? 0 : row.rect.top(), width(),
                              at_top ? row.rect.bottom() : height()));

      QColor dot_color = ElaThemeColor(eTheme->getThemeMode(), BasicText);
      dot_color.setAlphaF(0.5);
      painter.setBrush(dot_color);
      const double dot_radius =
          std::max(1.0, static_cast<double>(Scaled(1.5)));
      const double gap = std::max(3.0, static_cast<double>(Scaled(4.0)));
      const double total = dot_radius * 6 + gap * 2;
      double dot_x = (width() - total) / 2 + dot_radius;
      const double dot_y = row.rect.center().y();
      for (int dot = 0; dot < 3; ++dot) {
        painter.drawEllipse(QPointF(dot_x, dot_y), dot_radius, dot_radius);
        dot_x += dot_radius * 2 + gap;
      }
      painter.restore();
      continue;
    }

    const bool is_hover = static_cast<int>(index) == hover_;
    const bool is_pressed = static_cast<int>(index) == pressed_;
    if (is_hover || is_pressed) {
      painter.setPen(Qt::NoPen);
      // ElaThemeColor 是宏，第二个参数会被拼成 ElaThemeType::<名字>，
      // 所以这里不能塞三元表达式，只能分支写。
      if (is_pressed) {
        painter.setBrush(ElaThemeColor(eTheme->getThemeMode(), BasicPress));
      } else {
        painter.setBrush(ElaThemeColor(eTheme->getThemeMode(), BasicHover));
      }
      ElaPaintSoftHighlight(painter, box.adjusted(padding * 0.4, 1, -padding * 0.4, -1), painter.brush().color());
    }

    // 图标与文字。图标模式（未展开）只画图标并居中。
    const QRectF icon_box(box.left() + padding,
                          box.center().y() - icon_side / 2.0, icon_side,
                          icon_side);
    const double text_left = icon_box.right() + Scaled(6);
    const QRectF text_box(text_left, box.top(),
                          std::max(0.0, box.right() - padding - text_left),
                          box.height());

    QString title;
    char16_t glyph = 0;
    switch (row.kind) {
      case RowKind::kHeader:
        glyph = ElaFluentIcon::GlyphFor(ElaIconType::Star);
        title = QString::fromUtf8("书签");
        break;
      case RowKind::kAdd:
        glyph = ElaFluentIcon::GlyphFor(ElaIconType::Plus);
        title = QString::fromUtf8("收藏当前页面");
        break;
      case RowKind::kOverflow:
        glyph = ElaFluentIcon::GlyphFor(ElaIconType::ChevronDown);
        title = QString::fromUtf8("更多书签");
        break;
      case RowKind::kBookmark:
        if (row.bookmark != nullptr) {
          title = row.bookmark->title.empty()
                      ? QString::fromStdString(row.bookmark->url)
                      : QString::fromStdString(row.bookmark->title);
        }
        break;
      case RowKind::kHandle:
        break;
    }

    const bool centred = !full;
    if (row.kind == RowKind::kBookmark) {
      if (show_icons && icons_ != nullptr && row.bookmark != nullptr) {
        const QRectF target =
            centred ? QRectF(box.center().x() - icon_side / 2.0,
                             box.center().y() - icon_side / 2.0, icon_side,
                             icon_side)
                    : icon_box;
        icons_->Paint(&painter, target, *row.bookmark, dark);
      }
      if (!full && !show_icons) {
        // 图标关掉、又是图标形态：只画标题首字，至少还认得出是哪条。
        painter.setPen(ElaThemeColor(eTheme->getThemeMode(), BasicText));
        painter.drawText(box, Qt::AlignCenter, title.left(1));
      }
    } else if (glyph != 0) {
      QFont font = ElaFluentIcon::FontFamily().isEmpty()
                       ? UiFont(icon_side)
                       : QFont(ElaFluentIcon::FontFamily());
      font.setPixelSize(icon_side);
      painter.setFont(font);
      // 星标和加号跟竖栏、内嵌书签栏一致走强调色；ElaThemeColor 是宏，
      // 第二个参数不能塞三元表达式，所以两支颜色分开取。
      const bool is_tool = row.kind == RowKind::kHeader ||
                           row.kind == RowKind::kAdd;
      const QColor normal =
          ElaThemeColor(eTheme->getThemeMode(), BasicText);
      const QColor accent =
          ElaThemeColor(eTheme->getThemeMode(), PrimaryNormal);
      painter.setPen(is_tool ? accent : normal);
      const QRectF target = centred
                                ? QRectF(box.center().x() - icon_side / 2.0,
                                         box.center().y() - icon_side / 2.0,
                                         icon_side, icon_side)
                                : icon_box;
      const auto tool = row.kind == RowKind::kHeader ? ElaIconType::BookBookmark
          : row.kind == RowKind::kAdd ? ElaIconType::Star : ElaIconType::Ellipsis;
      if (!ElaFluentIcon::PaintLegacyTool(painter, tool, target, is_tool ? accent : normal))
        painter.drawText(target, Qt::AlignCenter, QString(QChar(glyph)));
      painter.setFont(UiFont(Scaled(kFontSize)));
    }

    if (full && !title.isEmpty()) {
      painter.setPen(ElaThemeColor(eTheme->getThemeMode(), BasicText));
      painter.drawText(text_box, Qt::AlignLeft | Qt::AlignVCenter,
                       ElideTitle(title, painter.font(), text_box.width()));
    }
  }

  if (drop_row_ >= 0 && drop_row_ < static_cast<int>(rows_.size()) && rows_[drop_row_].bookmark) {
    painter.setPen(QPen(ElaThemeColor(eTheme->getThemeMode(), PrimaryNormal), 2));
    const qreal y = drop_after_ ? rows_[drop_row_].rect.bottom() : rows_[drop_row_].rect.top();
    painter.drawLine(QPointF(content_left + padding, y), QPointF(content_left + content_right - padding, y));
  }
  // Retain the existing grip style, using the outward edge when docked left.
  if (underMouse() || resizing_) {
    QColor grip_color = ElaThemeColor(eTheme->getThemeMode(), BasicText);
    grip_color.setAlphaF(resizing_ ? 0.9 : 0.5);
    painter.setPen(Qt::NoPen);
    painter.setBrush(grip_color);
    const double bar_h = std::min<double>(height() * 0.4, Scaled(48));
    const QRectF bar((GripOnLeft() ? grip / 2.0 : width() - grip / 2.0) - 1, height() / 2.0 - bar_h / 2.0, 2,
                     bar_h);
    painter.drawRoundedRect(bar, 1, 1);
  }
}

void FloatingBookmarks::mousePressEvent(QMouseEvent* event) {
  if (settings_ == nullptr) {
    return;
  }
  if (event->button() == Qt::LeftButton &&
      OnResizeGrip(event->position())) {
    BeginResize(event->globalPosition().toPoint());
    return;
  }

  const int index = HitTest(event->position());
  pressed_ = index;
  bookmark_drag_start_ = event->position().toPoint();
  if (event->button() == Qt::RightButton) {
    if (index >= 0) {
      ShowRowContextMenu(index, event->globalPosition().toPoint());
    }
    pressed_ = -1;
    return;
  }
  if (event->button() != Qt::LeftButton || index < 0) {
    QWidget::mousePressEvent(event);
    return;
  }
  if (rows_[index].kind == RowKind::kHandle) {
    BeginDrag(event->globalPosition().toPoint());
  }
  update();
}

void FloatingBookmarks::mouseMoveEvent(QMouseEvent* event) {
  if (dragging_) {
    UpdateDrag(event->globalPosition().toPoint());
    return;
  }
  if (resizing_) {
    UpdateResize(event->globalPosition().toPoint());
    return;
  }
  const int index = HitTest(event->position());
  if (index != hover_) {
    const int previous = hover_;
    hover_ = index;
    if (previous >= 0 && previous < static_cast<int>(rows_.size()))
      update(QRect(0, qFloor(rows_[previous].rect.top()) - 3, width(), qCeil(rows_[previous].rect.height()) + 6));
    if (hover_ >= 0 && hover_ < static_cast<int>(rows_.size()))
      update(QRect(0, qFloor(rows_[hover_].rect.top()) - 3, width(), qCeil(rows_[hover_].rect.height()) + 6));
  }
  if (settings_ && settings_->bookmark_drag_reorder_enabled &&
      (event->buttons() & Qt::LeftButton) && pressed_ >= 0 &&
      pressed_ < static_cast<int>(rows_.size()) && rows_[pressed_].bookmark &&
      (event->position().toPoint() - bookmark_drag_start_).manhattanLength() >= QApplication::startDragDistance()) {
    const QString id = QString::fromStdString(rows_[pressed_].bookmark->id);
    pressed_ = -1;
    bookmark_dragging_ = true;
    QToolTip::hideText();
    auto* mime = new QMimeData(); mime->setText(id);
    QDrag drag(this); drag.setMimeData(mime); drag.exec(Qt::MoveAction);
    bookmark_dragging_ = false;
    drop_row_ = -1;
    collapse_timer_->start();
    update();
    return;
  }
  const bool grip = OnResizeGrip(event->position());
  setCursor(grip ? Qt::SizeHorCursor : Qt::ArrowCursor);
  if (index != tooltip_row_ || grip != (tooltip_grip_ == 1)) {
    tooltip_row_ = index; tooltip_grip_ = grip ? 1 : 0;
    const QString title = grip ? QString::fromUtf8("调整书签栏宽度") : RowTitle(index);
    if (!title.isEmpty()) QToolTip::showText(event->globalPosition().toPoint(), title, this);
    else QToolTip::hideText();
  }
}

QString FloatingBookmarks::RowTitle(int index) const {
  if (index < 0 || index >= static_cast<int>(rows_.size())) return {};
  const Row& row = rows_[index];
  if (row.bookmark) return QString::fromStdString(row.bookmark->title.empty() ? row.bookmark->url : row.bookmark->title);
  switch (row.kind) {
    case RowKind::kHandle: return QString::fromUtf8("拖动书签栏");
    case RowKind::kHeader: return QString::fromUtf8("书签");
    case RowKind::kAdd: return QString::fromUtf8("收藏当前页面");
    case RowKind::kOverflow: return QString::fromUtf8("更多书签");
    default: return {};
  }
}

void FloatingBookmarks::dragEnterEvent(QDragEnterEvent* event) {
  if (!settings_ || !settings_->bookmark_drag_reorder_enabled || !store_ ||
      !store_->Find(event->mimeData()->text().toStdString())) { event->ignore(); return; }
  collapse_timer_->stop();
  if (settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons && !expanded_) {
    expanded_ = true; Reload();
  }
  event->setDropAction(Qt::MoveAction); event->accept();
}

void FloatingBookmarks::dragMoveEvent(QDragMoveEvent* event) {
  if (!settings_ || !settings_->bookmark_drag_reorder_enabled || !store_ ||
      !store_->Find(event->mimeData()->text().toStdString())) { event->ignore(); return; }
  drop_row_ = HitTest(event->position());
  drop_after_ = true;
  if (drop_row_ >= 0 && rows_[drop_row_].bookmark) {
    const auto pinned = store_->SidebarBookmarks();
    const auto first_root = std::find_if(pinned.begin(), pinned.end(),
        [](const Bookmark* b) { return !b->parent_id; });
    const Row& row = rows_[drop_row_];
    drop_after_ = first_root == pinned.end() || (*first_root)->id != row.bookmark->id ||
                  event->position().y() >= row.rect.center().y();
  }
  event->setDropAction(Qt::MoveAction); event->accept(); update();
}

void FloatingBookmarks::dragLeaveEvent(QDragLeaveEvent* event) {
  drop_row_ = -1; collapse_timer_->start(); update(); event->accept();
}

void FloatingBookmarks::dropEvent(QDropEvent* event) {
  if (!settings_ || !settings_->bookmark_drag_reorder_enabled || !store_) { event->ignore(); return; }
  const std::string source = event->mimeData()->text().toStdString();
  const int index = HitTest(event->position());
  std::string target;
  if (index >= 0 && rows_[index].bookmark) target = rows_[index].bookmark->id;
  std::string error;
  const bool changed = store_->MovePinned(source, target, drop_after_, &error);
  drop_row_ = -1;
  if (changed) { Reload(); if (on_changed_) on_changed_(); }
  if (!error.empty()) LogApp("悬浮书签拖放失败: " + error);
  event->setDropAction(Qt::MoveAction); event->accept();
  if (!underMouse()) collapse_timer_->start();
  update();
}

void FloatingBookmarks::mouseReleaseEvent(QMouseEvent* event) {
  if (dragging_) {
    EndDrag();
    return;
  }
  if (resizing_) {
    EndResize();
    return;
  }
  const int index = HitTest(event->position());
  if (event->button() == Qt::LeftButton && index >= 0 && index == pressed_ &&
      rows_[index].kind != RowKind::kHandle) {
    ActivateRow(index);
  }
  pressed_ = -1;
  update();
}

void FloatingBookmarks::ActivateRow(int index) {
  if (index < 0 || index >= static_cast<int>(rows_.size())) {
    return;
  }
  const Row& row = rows_[index];
  // 菜单开着的时候面板不能收起（收起会改宽度，菜单就跟着跳）。
  // 关掉菜单的回调把 menu_open_ 复位，然后让 collapse_timer_ 去判断要不要收。
  const std::function<void()> closed = [this] {
    menu_open_ = false;
    if (collapse_timer_ != nullptr && !underMouse()) {
      collapse_timer_->start();
    }
  };
  switch (row.kind) {
    case RowKind::kHeader:
      // 「书签」头行 = 打开完整书签菜单（旧版 ShowFloatingBookmarkMenu）。
      menu_open_ = true;
      ShowBookmarkOverflowMenu(
          this, mapToGlobal(QPoint(0, static_cast<int>(row.rect.bottom()))),
          store_, 0, on_navigate_, closed);
      break;
    case RowKind::kAdd:
      if (on_add_) {
        on_add_();
      }
      break;
    case RowKind::kOverflow:
      menu_open_ = true;
      ShowBookmarkOverflowMenu(
          this, mapToGlobal(QPoint(0, static_cast<int>(row.rect.top()))), store_,
          row.skip, on_navigate_, closed);
      break;
    case RowKind::kBookmark:
      if (row.bookmark == nullptr) {
        break;
      }
      if (row.bookmark->is_folder) {
        menu_open_ = true;
        ShowBookmarkFolderMenu(
            this, mapToGlobal(QPoint(0, static_cast<int>(row.rect.top()))),
            store_, row.bookmark->id, on_navigate_, closed);
      } else if (on_navigate_) {
        on_navigate_(row.bookmark->url);
      }
      break;
    case RowKind::kHandle:
      break;
  }
}

void FloatingBookmarks::ShowRowContextMenu(int index, const QPoint& global) {
  if (index < 0 || index >= static_cast<int>(rows_.size())) {
    return;
  }
  const Row& row = rows_[index];
  if (row.kind != RowKind::kBookmark || row.bookmark == nullptr) {
    return;
  }
  menu_open_ = true;
  ShowBookmarkContextMenu(
      this, global, store_, row.bookmark->id, on_current_url_, on_changed_,
      [this] {
        menu_open_ = false;
        if (collapse_timer_ != nullptr && !underMouse()) {
          collapse_timer_->start();
        }
      });
}

void FloatingBookmarks::BeginDrag(const QPoint& global) {
  dragging_ = true;
  drag_origin_ = global;
  drag_window_origin_ = pos();
  if (settings_) drag_start_offset_ = QPointF(settings_->bookmark_float_offset_x,
                                              settings_->bookmark_float_offset_y);
}

void FloatingBookmarks::UpdateDrag(const QPoint& global) {
  if (!settings_) return;
  const QPoint delta = global - drag_origin_;
  const qreal dpi = owner_ ? owner_->devicePixelRatioF() : devicePixelRatioF();
  if (!settings_->bookmark_float_docked)
    settings_->bookmark_float_offset_x = drag_start_offset_.x() + delta.x() * dpi;
  settings_->bookmark_float_offset_y = drag_start_offset_.y() + delta.y() * dpi;
  RepositionInternal(false);
}

void FloatingBookmarks::EndDrag() {
  dragging_ = false;
  if (settings_ == nullptr) {
    return;
  }
  // 落点写成「相对主窗口的偏移」，这样主窗口移动时面板跟着走。
  const QRect owner_box =
      owner_ != nullptr ? owner_->frameGeometry() : QRect(0, 0, 0, 0);
  const qreal dpi = owner_ ? owner_->devicePixelRatioF() : devicePixelRatioF();
  if (!settings_->bookmark_float_docked)
    settings_->bookmark_float_offset_x = (pos().x() - owner_box.left()) * dpi;
  settings_->bookmark_float_offset_y = (pos().y() - owner_box.top()) * dpi;
  if (on_settings_changed_) {
    on_settings_changed_();
  }
}

void FloatingBookmarks::BeginResize(const QPoint& global) {
  resizing_ = true;
  resize_origin_ = global;
  resize_start_width_ = width();
  resize_start_left_ = settings_ && settings_->bookmark_float_docked ? dock_left_ : false;
}

void FloatingBookmarks::UpdateResize(const QPoint& global) {
  if (settings_ == nullptr) {
    return;
  }
  const int delta = global.x() - resize_origin_.x();
  int width = resize_start_width_ + (GripOnLeft() ? -delta : delta);
  // 夹取范围与旧版一致：图标形态 44~120，完整形态 76~360。
  const bool full = ExpandedNow();
  const int low = Scaled(full ? kMinFullWidth : kMinIconWidth);
  const int high = Scaled(full ? kMaxFullWidth : kMaxIconWidth);
  width = std::clamp(width, low, high);
  if (full) {
    settings_->bookmark_float_full_width = qRound(width / settings_->bookmark_bar_scale);
  } else {
    settings_->bookmark_float_icon_width = qRound(width / settings_->bookmark_bar_scale);
  }
  RepositionInternal(false);
  update();
}

void FloatingBookmarks::EndResize() {
  resizing_ = false;
  RepositionInternal(false);
  if (on_settings_changed_) {
    on_settings_changed_();
  }
}

void FloatingBookmarks::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  Reposition();
}

void FloatingBookmarks::hideEvent(QHideEvent* event) {
  QWidget::hideEvent(event);
  if (owner_) owner_->setProperty("GrancypherBookmarkDockSpan", QRect());
}

void FloatingBookmarks::enterEvent(QEnterEvent* event) {
  QWidget::enterEvent(event);
  if (qEnvironmentVariableIsSet("GRANCYPHER_LOG_FLOAT")) {
    LogApp("悬浮窗 enterEvent");
  }
  if (collapse_timer_ != nullptr) {
    collapse_timer_->stop();
  }
  // 图标形态下悬停展开（旧版的核心手感）。
  if (settings_ != nullptr &&
      settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons &&
      !expanded_) {
    expanded_ = true;
    Reload();
  }
  update();
}

void FloatingBookmarks::leaveEvent(QEvent* event) {
  QWidget::leaveEvent(event);
  tooltip_row_ = -1; tooltip_grip_ = -1; QToolTip::hideText();
  if (hover_ != -1) {
    hover_ = -1;
    update();
  }
  if (collapse_timer_ != nullptr) {
    collapse_timer_->start();
  }
}

void FloatingBookmarks::wheelEvent(QWheelEvent* event) {
  const int delta = event->angleDelta().y();
  if (delta == 0) {
    QWidget::wheelEvent(event);
    return;
  }
  // 行数被窗口高度限制住了，滚轮换不了页——直接把事件吞掉，
  // 免得穿透到下面的主窗口去滚动游戏页面。
  event->accept();
}

}  // namespace grancypher
