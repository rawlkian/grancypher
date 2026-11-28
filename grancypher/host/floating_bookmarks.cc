#include <ElaSoftHighlight.h>
// Copyright 2026 Grancypher. All rights reserved.
//
// 悬浮书签栏实现。设计说明见头文件。

#include "grancypher/host/floating_bookmarks.h"

#include <algorithm>
#include <cmath>

#include <QtCore/QTimer>
#include <QtCore/QVariantAnimation>
#include <QtCore/QPropertyAnimation>
#include <ElaLineEdit.h>
#include "grancypher/host/bookmark_bar.h"
#include "grancypher/host/sidebar_bookmarks.h"
#include "grancypher/host/ui_surface.h"
#include <QtCore/QMimeData>
#include <QtGui/QDrag>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDragLeaveEvent>
#include <QtGui/QDropEvent>
#include <QtWidgets/QToolTip>
#include <QtWidgets/QMenu>
#include "grancypher/core/floating_bookmark_policy.h"
#include <QtGui/QEnterEvent>
#include <QtGui/QFontMetrics>
#include <QtGui/QGuiApplication>
#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QPen>
#include <QtGui/QScreen>
#include <QtGui/QWheelEvent>
#include <QtGui/private/qhighdpiscaling_p.h>
#include <windows.h>
#include <QtWidgets/QApplication>

#include <ElaFluentIcon.h>
#include <ElaTheme.h>

#include "grancypher/core/bookmark_store.h"
#include "grancypher/host/bookmark_actions.h"
#include "grancypher/host/bookmark_visuals.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/nav_rail.h"

namespace grancypher {
namespace {

// 旧版 FloatingBookmarkWindow 的基准尺寸（scale = 1）。
constexpr double kRowHeight = 28;
constexpr double kHandleHeight = 12;
constexpr double kIconSize = 20;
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

QRect DockOwnerBounds(QWidget* owner) {
  RECT bounds{};
  // The custom native frame can disagree with Qt's cached frame margins.
  if (GetWindowRect(reinterpret_cast<HWND>(owner->winId()), &bounds))
    return QHighDpi::fromNativePixels(
        QRect(bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top),
        owner->windowHandle());
  return owner->frameGeometry();
}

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
  expansion_animation_ = new QVariantAnimation(this);
  expansion_animation_->setDuration(240);
  expansion_animation_->setEasingCurve(QEasingCurve::OutCubic);
  QObject::connect(expansion_animation_, &QVariantAnimation::finished, this,
                   [this] { update(); });
  QObject::connect(expansion_animation_, &QVariantAnimation::valueChanged, this,
                   [this](const QVariant& value) {
    if (expansion_animation_->state() != QAbstractAnimation::Running) return;
    // The HWND and its bitmap stay stationary. Only reveal the outer portion.
    SetPanelWidth(qRound(value.toDouble()));
    if (owner_) owner_->setProperty("GrancypherBookmarkDockSpan", DockSpan());
    update();
  });

  // 调试开关：沙箱里无法移动真实光标，PostMessage 的 WM_MOUSEMOVE 也不会
  // 产生 Qt 的 enter 事件，所以用这个开关强制展开，专门用来核对展开态布局。
  if (qEnvironmentVariableIsSet("GRANCYPHER_FLOAT_EXPANDED")) {
    expanded_ = true;
  }

  collapse_timer_ = new QTimer(this);
  collapse_timer_->setSingleShot(true);
  collapse_timer_->setInterval(150);
  QObject::connect(collapse_timer_, &QTimer::timeout, this, [this] {
    if (expanded_ && !PanelRect().contains(mapFromGlobal(QCursor::pos())) && !menu_open_ && !dragging_ && !resizing_ && !bookmark_dragging_) {
      SetExpanded(false);
    }
  });
  if (qEnvironmentVariableIsSet("GRANCYPHER_FLOAT_MOTION_PROBE")) {
    for (int i = 0; i < 4; ++i)
      QTimer::singleShot(1500 + i * 1000, this, [this, i] { SetExpanded(i % 2 == 0); });
  }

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
      const auto native_bounds = [](QWidget* widget) {
        RECT r{}; GetWindowRect(reinterpret_cast<HWND>(widget->winId()), &r);
        return QRect(r.left, r.top, r.right - r.left, r.bottom - r.top);
      };
      const auto native_icon_x = [&] {
        return native_bounds(this).left() +
            RowIconRect(QRectF(0, 0, width(), RowHeight())).center().x() * devicePixelRatioF();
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
      check(panel_width_ == Scaled(44), "compact-default-width");
      check(std::abs(native_bounds(this).right() + 1 - native_bounds(owner_).left()) <= 1,
            "left-native-edges-touch-without-overlap");
      const qreal icon_anchor = native_icon_x();
      const QRect stationary_canvas = native_bounds(this);
      const int collapsed_right = x() + width();
      QEnterEvent enter(QPointF(10, 10), QPointF(10, 10), QPointF(mapToGlobal(QPoint(10, 10))));
      enterEvent(&enter);
      bool icon_stable = true;
      for (int t = 0; t <= 100; t += 10) {
        expansion_animation_->setCurrentTime(t);
        icon_stable = icon_stable && std::abs(native_icon_x() - icon_anchor) <= 0.51;
        icon_stable = icon_stable && native_bounds(this) == stationary_canvas;
      }
      check(icon_stable, "native-window-and-icon-column-stay-fixed-during-expansion");
      expansion_animation_->setCurrentTime(120);
      check(panel_width_ > Scaled(44) && panel_width_ < Scaled(160) &&
            x() + width() == collapsed_right, "left-animation-keeps-right-anchor");
      const QRect halfway = geometry();
      Reposition();
      check(geometry() == halfway && expansion_animation_->state() == QAbstractAnimation::Running,
            "reposition-does-not-interrupt-animation");
      expansion_animation_->setCurrentTime(expansion_animation_->duration());
      check(expanded_ && panel_width_ == Scaled(160) && x() + width() == collapsed_right, "left-hover-expands-left");
      setAttribute(Qt::WA_UnderMouse, false);
      menu_open_ = true;
      QMetaObject::invokeMethod(collapse_timer_, "timeout", Qt::DirectConnection);
      check(expanded_, "menu-holds-expanded");
      menu_open_ = false;
      QMetaObject::invokeMethod(collapse_timer_, "timeout", Qt::DirectConnection);
      expansion_animation_->setCurrentTime(expansion_animation_->duration());
      check(!expanded_ && panel_width_ == Scaled(44), "leave-collapses");
      settings_->bookmark_float_display = BookmarkFloatDisplay::kIconsOnly;
      Reload(); enterEvent(&enter);
      check(!ExpandedNow() && width() == Scaled(44) - Scaled(10) &&
            !OnResizeGrip(QPointF(0, 30)) && !OnResizeGrip(QPointF(width() - 1, 30)),
            "icons-only-never-expands-or-resizes");
      settings_->bookmark_float_display = BookmarkFloatDisplay::kIcons;
      settings_->bookmark_float_side = BookmarkFloatSide::kRight;
      Reload(); const int right_anchor = x();
      check(std::abs(native_bounds(this).left() - native_bounds(owner_).right() - 1) <= 1,
            "right-native-edges-touch-without-overlap");
      enterEvent(&enter); expansion_animation_->setCurrentTime(expansion_animation_->duration());
      check(ExpandedNow() && x() == right_anchor && !GripOnLeft(), "right-hover-expands-right");
      expanded_ = false;
      settings_->bookmark_float_side = BookmarkFloatSide::kLeft;
      Reload();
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
      BeginResize(QPoint(0, 0)); UpdateResize(QPoint(-60, 0)); EndResize();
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
      SetAlwaysOnTop(true);
      const auto native_topmost = [](QWidget* widget) {
        return (GetWindowLongPtrW(reinterpret_cast<HWND>(widget->winId()), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
      };
      check(native_topmost(this) == native_topmost(owner_), "floating-shares-owner-z-order-band");
      SetAlwaysOnTop(false);
      check(!windowFlags().testFlag(Qt::WindowStaysOnTopHint), "floating-has-no-independent-topmost-flag");
      const bool original_owner_topmost = native_topmost(owner_);
      SetWindowPos(reinterpret_cast<HWND>(owner_->winId()), HWND_TOPMOST, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      SetAlwaysOnTop(true);
      check(native_topmost(this) == native_topmost(owner_), "floating-inherits-owner-topmost-band");
      SetWindowPos(reinterpret_cast<HWND>(owner_->winId()),
                   original_owner_topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      SetAlwaysOnTop(original_owner_topmost);
      {
        QWidget dialog(owner_, Qt::Dialog);
        dialog.resize(200, 100); dialog.move(mapToGlobal(PanelRect().topLeft().toPoint()));
        dialog.show(); dialog.raise();
        const auto rank = [](QWidget* widget) {
          const HWND target = reinterpret_cast<HWND>(widget->winId());
          int result = 0;
          for (HWND item = GetTopWindow(nullptr); item && result < 10000; item = GetWindow(item, GW_HWNDNEXT), ++result)
            if (item == target) return result;
          return 10000;
        };
        const QRect original = native_bounds(&dialog);
        const WId original_panel = winId();
        Reload(); SetExpanded(true); expansion_animation_->setCurrentTime(expansion_animation_->duration());
        check(winId() == original_panel && rank(&dialog) < rank(this) && native_bounds(&dialog) == original,
              "settings-apply-and-expansion-leave-dialog-above-and-in-place");
        SetExpanded(false); expansion_animation_->setCurrentTime(expansion_animation_->duration());
        dialog.hide();
      }
      check(!RowTitle(0).isEmpty(), "row-tooltips");
      {
        Bookmark nested = folder; nested.id = "nested"; nested.parent_id = folder.id;
        Bookmark leaf = source; leaf.parent_id = folder.id; leaf.icon_text = "肉";
        Bookmark inner = target; inner.parent_id = nested.id;
        BookmarkStore fixture({folder, nested, leaf, inner});
        ShowBookmarkFolderMenu(this, mapToGlobal(QPoint(0, 0)), &fixture, folder.id, {});
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        const auto icons_present = [](QMenu* root, const auto& self) -> bool {
          if (!root) return false;
          for (auto* action : root->actions()) {
            if (action->isEnabled() && !action->isSeparator() && action->icon().isNull()) return false;
            if (action->menu() && !self(action->menu(), self)) return false;
          }
          return true;
        };
        check(icons_present(menu, icons_present), "folder-and-nested-menu-icons");
        if (menu && !menu->actions().isEmpty()) {
          const auto before = menu->actions().first()->icon().cacheKey();
          const auto theme = eTheme->getThemeMode();
          eTheme->setThemeMode(theme == ElaThemeType::Dark ? ElaThemeType::Light : ElaThemeType::Dark);
          check(menu->actions().first()->icon().cacheKey() != before, "open-menu-icons-refresh-on-theme-change");
          eTheme->setThemeMode(theme);
          const QColor original_accent = ui::Role(ElaThemeType::PrimaryNormal);
          const QImage original_icon = menu->actions().first()->icon().pixmap(20, 20).toImage();
          ui::ApplyAccentColor(QStringLiteral("#e25b33"));
          check(menu->actions().first()->icon().pixmap(20, 20).toImage() != original_icon,
                "open-menu-icons-refresh-on-accent-change");
          ui::ApplyAccentColor(original_accent.name());
          menu->hide();
        }
        ShowBookmarkOverflowMenu(this, mapToGlobal(QPoint(0, 0)), &fixture, 0, {});
        menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        int icon_count = 0;
        if (menu) {
          for (auto* action : menu->actions()) if (!action->icon().isNull()) ++icon_count;
          menu->hide();
        }
        check(icon_count > 0, "bookmark-overflow-menu-icons");
      }
      {
        class BarProbe : public BookmarkBar {
         public:
          using BookmarkBar::dragEnterEvent;
          using BookmarkBar::dropEvent;
        } bar;
        BookmarkStore fixture({folder, source, target});
        bar.SetStore(&fixture); bar.resize(400, 30); bar.Reload();
        QDragEnterEvent incoming(QPoint(390, 10), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        bar.dragEnterEvent(&incoming);
        QDropEvent incoming_drop(QPointF(390, 10), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        bar.dropEvent(&incoming_drop);
        const Bookmark* added = fixture.Find("source");
        check(incoming.isAccepted() && incoming_drop.isAccepted() && added && added->show_in_sidebar &&
              added->parent_id == std::optional<std::string>("folder"), "manager-drag-to-horizontal-bar-pins-without-reparenting");
        bar.SetDragReorderEnabled(false);
        QDragEnterEvent blocked(QPoint(390, 10), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        bar.dragEnterEvent(&blocked); check(!blocked.isAccepted(), "horizontal-bar-respects-drag-lock");
      }
      {
        class RailProbe : public SidebarBookmarks {
         public:
          using SidebarBookmarks::dragEnterEvent;
          using SidebarBookmarks::dropEvent;
        } rail;
        BookmarkStore fixture({folder, source, target});
        rail.SetStore(&fixture); rail.resize(34, 220); rail.Reload();
        QDragEnterEvent incoming(QPoint(17, 200), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        rail.dragEnterEvent(&incoming);
        QDropEvent incoming_drop(QPointF(17, 200), Qt::MoveAction, &mime, Qt::LeftButton, Qt::NoModifier);
        rail.dropEvent(&incoming_drop);
        check(incoming.isAccepted() && incoming_drop.isAccepted() && fixture.Find("source")->show_in_sidebar,
              "manager-drag-to-integrated-rail-pins-bookmark");
      }
      {
        class EditProbe : public ElaLineEdit { public: using ElaLineEdit::focusInEvent; } edit;
        edit.resize(100, 35);
        QFocusEvent focus(QEvent::FocusIn, Qt::OtherFocusReason); edit.focusInEvent(&focus);
        edit.resize(400, 35);
        for (auto* animation : edit.findChildren<QPropertyAnimation*>())
          animation->setCurrentTime(animation->duration());
        const QImage rendered = edit.grab().toImage();
        const qreal ratio = edit.devicePixelRatioF();
        const QColor expected = ui::Role(ElaThemeType::PrimaryNormal);
        int colored = 0;
        for (int px = qRound(10 * ratio); px < rendered.width() - qRound(10 * ratio); ++px) {
          const QColor sample = rendered.pixelColor(px, qRound((edit.height() - 1.5) * ratio));
          if (std::abs(sample.red() - expected.red()) < 8 && std::abs(sample.green() - expected.green()) < 8 &&
              std::abs(sample.blue() - expected.blue()) < 8) ++colored;
        }
        check(colored > rendered.width() * .85, "focused-input-underline-covers-resized-field-on-first-focus");
      }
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
  // The owner defines the z-order band. Never create an independent topmost tool.
  if (!owner_ || !owner_->internalWinId() || !internalWinId() || !isVisible()) return;
  const HWND owner = reinterpret_cast<HWND>(owner_->internalWinId());
  const HWND panel = reinterpret_cast<HWND>(internalWinId());
  const bool owner_topmost = (GetWindowLongPtrW(owner, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  const bool panel_topmost = (GetWindowLongPtrW(panel, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
  HWND previous = GetWindow(owner, GW_HWNDPREV);
  if (previous == panel && owner_topmost == panel_topmost) return;
  constexpr UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER;
  if (owner_topmost != panel_topmost)
    SetWindowPos(panel, owner_topmost ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0, flags);
  if (previous == panel) return;
  if (!previous || (!owner_topmost && (GetWindowLongPtrW(previous, GWL_EXSTYLE) & WS_EX_TOPMOST)))
    previous = owner_topmost ? HWND_TOPMOST : HWND_TOP;
  SetWindowPos(panel, previous, 0, 0, 0, 0, flags);
}

bool FloatingBookmarks::GripOnLeft() const {
  return settings_ && dock_left_;
}

bool FloatingBookmarks::OnResizeGrip(const QPointF& point) const {
  if (!settings_ || settings_->bookmark_float_display == BookmarkFloatDisplay::kIconsOnly)
    return false;
  const int row = HitTest(point);
  if (row >= 0 && rows_[row].kind == RowKind::kHandle) return false;
  if (!PanelRect().contains(point)) return false;
  return GripOnLeft() ? point.x() < PanelRect().left() + Scaled(kResizeGrip)
                      : point.x() >= PanelRect().right() - Scaled(kResizeGrip);
}

QRect FloatingBookmarks::DockSpan() const {
  if (!settings_ || !owner_) return {};
  const QRect owner = DockOwnerBounds(owner_);
  const int occupied = panel_width_;
  const qreal dpi = owner_->devicePixelRatioF();
  const qreal tolerance = 8 / dpi;
  // Docking can query this immediately after a native move, before Qt's
  // widget geometry has caught up.
  QRect panel = geometry();
  RECT native{};
  if (GetWindowRect(reinterpret_cast<HWND>(internalWinId()), &native)) {
    panel = QHighDpi::fromNativePixels(
        QRect(native.left, native.top, native.right - native.left, native.bottom - native.top),
        owner_->windowHandle());
  }
  if (std::abs(panel.right() + 1 - owner.left()) > tolerance &&
      std::abs(panel.left() - owner.right() - 1) > tolerance) return {};
  return QRect(panel.left() + qRound(PanelRect().left()), owner.top(),
               std::max(0, occupied), owner.height());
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
  if (settings_->bookmark_float_display == BookmarkFloatDisplay::kIconsOnly) return false;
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
    return settings_->bookmark_float_display == BookmarkFloatDisplay::kIconsOnly
        ? Scaled(kMinIconWidth) - Scaled(kResizeGrip) : Scaled(kMinIconWidth);
  }
  const int value = settings_->bookmark_float_full_width;
  const int low = Scaled(kMinFullWidth);
  const int high = Scaled(kMaxFullWidth);
  return std::clamp(Scaled(value), low, high);
}

void FloatingBookmarks::Reload() {
  QString layout;
  if (settings_)
    layout = QStringLiteral("%1/%2/%3/%4/%5/%6/%7/%8")
        .arg(static_cast<int>(settings_->bookmark_float_display))
        .arg(static_cast<int>(settings_->bookmark_float_side))
        .arg(settings_->bookmark_float_docked).arg(settings_->sidebar_on_left)
        .arg(settings_->bookmark_bar_scale).arg(settings_->bookmark_float_full_width)
        .arg(settings_->bookmark_float_drag_handle_enabled).arg(settings_->bookmark_float_drag_handle_on_top);
  const bool reshow = isVisible() && !applied_layout_.isEmpty() && layout != applied_layout_;
  if (reshow) hide();
  applied_layout_ = layout;
  RepositionInternal(true);
  if (reshow) { show(); repaint(); }
  if (settings_) SetAlwaysOnTop(settings_->window_always_on_top);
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
  // 头行和收藏行的显隐、先后同样来自图标管理的「书签区」。
  const auto hidden_tool = [this](const char* id) {
    return std::find(settings_->hidden_tools.begin(),
                     settings_->hidden_tools.end(), id) !=
           settings_->hidden_tools.end();
  };
  const bool menu_allowed = !hidden_tool(kBookmarkMenuIconId);
  const bool add_allowed = !hidden_tool(kAddBookmarkIconId);
  const auto tool_order = NormalizeItemOrder(
      settings_->tool_order, {kBookmarkMenuIconId, kAddBookmarkIconId});
  const bool menu_first =
      tool_order.empty() || tool_order.front() == kBookmarkMenuIconId;

  bool show_handle =
      settings_->bookmark_float_drag_handle_enabled && max_rows >= 3;
  bool show_menu = menu_allowed;
  bool show_add =
      add_allowed &&
      max_rows - (show_handle ? 1 : 0) >=
          (show_menu ? 1 : 0) + 1 + (total_pinned_ > 0 ? 1 : 0);
  int fixed = (show_menu ? 1 : 0) + (show_add ? 1 : 0) +
              (show_handle ? 1 : 0);
  // 变量不能叫 slots —— 那是 Qt 的宏（Q_SLOTS），会被展开成空。
  int slot_count = std::max(0, max_rows - fixed);
  int visible =
      total_pinned_ <= slot_count ? total_pinned_ : std::max(0, slot_count - 1);
  if (total_pinned_ > 0 && slot_count == 0) {
    show_handle = false;
    show_add = false;
    slot_count = std::max(1, max_rows - (show_menu ? 1 : 0));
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
  if (show_add && !menu_first) {
    push(RowKind::kAdd, nullptr, 0);
  }
  if (show_menu) {
    push(RowKind::kHeader, nullptr, 0);
  }
  if (show_add && menu_first) {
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

void FloatingBookmarks::SetExpanded(bool expanded) {
  expanded_ = expanded;
  RepositionInternal(true, true);
  update();
}

QRectF FloatingBookmarks::PanelRect() const {
  qreal canvas_width = width();
  RECT client{};
  if (internalWinId() && GetClientRect(reinterpret_cast<HWND>(internalWinId()), &client))
    canvas_width = client.right / devicePixelRatioF();
  const qreal visible = panel_width_ > 0 ? std::min<qreal>(panel_width_, canvas_width) : canvas_width;
  return QRectF(dock_left_ ? canvas_width - visible : 0, 0, visible, height());
}

void FloatingBookmarks::SetPanelWidth(int value) {
  panel_width_ = value;
  if (settings_ && settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons)
    setMask(QRegion(PanelRect().toAlignedRect()));
  else clearMask();
  update();
}

void FloatingBookmarks::FollowOwnerNative() {
  if (!settings_ || !owner_ || !isVisible() ||
      (!settings_->bookmark_float_docked && !settings_->bookmark_float_follow_owner)) return;
  RECT owner{}, panel{};
  const HWND owner_hwnd = reinterpret_cast<HWND>(owner_->internalWinId());
  const HWND hwnd = reinterpret_cast<HWND>(internalWinId());
  if (IsIconic(owner_hwnd) || !GetWindowRect(owner_hwnd, &owner) ||
      !GetWindowRect(hwnd, &panel)) return;

  int px = panel.left;
  int py = panel.top;
  if (settings_->bookmark_float_docked) {
    px = dock_left_ ? owner.left - (panel.right - panel.left) : owner.right;
    py = std::clamp<int>(owner.top + qRound(settings_->bookmark_float_offset_y),
                        owner.top, std::max<int>(owner.top, owner.bottom - (panel.bottom - panel.top)));
  } else {
    const QPoint origin(owner.left, owner.top);
    const QPoint delta = origin - follow_owner_native_origin_.value_or(origin);
    follow_owner_native_origin_ = origin;
    px += delta.x();
    py += delta.y();
  }
  if (panel.left != px || panel.top != py)
    SetWindowPos(hwnd, nullptr, px, py, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

QRectF FloatingBookmarks::RowIconRect(const QRectF& row) const {
  const int side = Scaled(kIconSize);
  // Use the same icon column throughout every display and animation state.
  const qreal inset = (Scaled(kMinIconWidth) - Scaled(kResizeGrip)) / 2.0;
  qreal client_width = width();
  RECT client{};
  if (dock_left_ && internalWinId() &&
      GetClientRect(reinterpret_cast<HWND>(internalWinId()), &client))
    client_width = client.right / devicePixelRatioF();
  const qreal center = dock_left_ ? client_width - inset : inset;
  return QRectF(center - side / 2.0, row.center().y() - side / 2.0, side, side);
}

void FloatingBookmarks::AlignNativeDockEdge() {
  if (!owner_ || !settings_ || !settings_->bookmark_float_docked || !internalWinId()) return;
  RECT owner{}, panel{};
  const HWND hwnd = reinterpret_cast<HWND>(internalWinId());
  if (!GetWindowRect(reinterpret_cast<HWND>(owner_->winId()), &owner) || !GetWindowRect(hwnd, &panel)) return;
  const int edge_x = dock_left_ ? owner.left - (panel.right - panel.left) : owner.right;
  // Keep the native pixel edge exact even with fractional display scaling.
  if (panel.left != edge_x)
    SetWindowPos(hwnd, nullptr, edge_x, panel.top, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

void FloatingBookmarks::RepositionInternal(bool rebuild_rows, bool animate) {
  if (rebuild_rows) BuildRows();
  if (!settings_) return;
  int height = 2;
  for (const Row& row : rows_) height += qRound(row.rect.height());
  const QRect owner = owner_ ? (settings_->bookmark_float_docked ? DockOwnerBounds(owner_) : owner_->frameGeometry())
                             : QRect(0, 0, 800, 600);
  QScreen* screen = QGuiApplication::screenAt(owner.center());
  if (!screen) screen = QGuiApplication::primaryScreen();
  const QRect work = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
  const qreal dpi = owner_ ? owner_->devicePixelRatioF() : devicePixelRatioF();
  const bool docked = settings_->bookmark_float_docked;
  const bool compact = settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons;
  const bool preferred = settings_->bookmark_float_side == BookmarkFloatSide::kLeft ||
      (settings_->bookmark_float_side == BookmarkFloatSide::kOpposite && !settings_->sidebar_on_left);
  const bool follow = !docked && settings_->bookmark_float_follow_owner && owner_;
  RECT owner_native{};
  const HWND owner_hwnd = owner_ ? reinterpret_cast<HWND>(owner_->internalWinId()) : nullptr;
  const bool have_native_origin = follow && !IsIconic(owner_hwnd) &&
                                  GetWindowRect(owner_hwnd, &owner_native);
  const bool start_following = have_native_origin && !follow_owner_native_origin_;
  if (have_native_origin)
    follow_owner_native_origin_ = QPoint(owner_native.left, owner_native.top);
  else if (!follow)
    follow_owner_native_origin_.reset();

  // Start following from the floating panel's current position.
  const bool capture_free_offset = start_following && has_positioned_ &&
                                   !last_docked_ && isVisible();
  if (!docked && has_positioned_ && (last_docked_ || capture_free_offset)) {
    StoreCurrentOffset(owner);
    if (capture_free_offset && on_settings_changed_) on_settings_changed_();
  } else if (!docked && !has_positioned_ && settings_->bookmark_float_offset_x == 0) {
    settings_->bookmark_float_offset_x =
        ((preferred ? owner.left() - RestingWidth() + 2 : owner.right() - 1) - owner.left()) * dpi;
  }
  const int expanded_width = std::clamp(Scaled(settings_->bookmark_float_full_width), Scaled(kMinFullWidth), Scaled(kMaxFullWidth));
  const auto placement = PlaceFloatingBookmarks(owner.x(), owner.y(), owner.width(), owner.height(),
      work.x(), work.y(), work.width(), work.height(), compact ? expanded_width : RestingWidth(), height,
      settings_->bookmark_float_display == BookmarkFloatDisplay::kIconsOnly ? RestingWidth() : Scaled(kMinIconWidth),
      settings_->bookmark_float_display == BookmarkFloatDisplay::kIconsOnly
          ? RestingWidth() : std::clamp(Scaled(settings_->bookmark_float_full_width),
          Scaled(kMinFullWidth), Scaled(kMaxFullWidth)),
      qRound(settings_->bookmark_float_offset_x / dpi), qRound(settings_->bookmark_float_offset_y / dpi),
      compact, docked, settings_->auto_flip_docked_panels,
      resizing_ ? resize_start_left_ : preferred, resizing_, 0);
  dock_left_ = placement.left;
  const QRect target(placement.x, placement.y, placement.width, height);
  const int desired_width = std::min(RestingWidth(), placement.width);
  if (!animate && expansion_animation_->state() == QAbstractAnimation::Running &&
      animation_target_ == target) return;
  expansion_animation_->stop();
  if (geometry() != target) setGeometry(target);
  AlignNativeDockEdge();
  if (animate && isVisible() && !LowUsageMode() && panel_width_ != desired_width) {
    expansion_animation_->setStartValue(static_cast<double>(panel_width_));
    expansion_animation_->setEndValue(static_cast<double>(desired_width));
    animation_target_ = target;
    expansion_animation_->start();
  } else {
    SetPanelWidth(desired_width);
  }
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
  if (!PanelRect().contains(point)) return -1;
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
  painter.setCompositionMode(QPainter::CompositionMode_Source);
  painter.fillRect(rect(), Qt::transparent);
  painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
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

  const QRectF panel = PanelRect();
  painter.setClipRect(panel);
  const QRectF frame = panel.adjusted(0.5, 0.5, -0.5, -0.5);
  painter.setBrush(surface);
  painter.setPen(QPen(border, 1));
  painter.drawRoundedRect(frame, kSurfaceRadius, kSurfaceRadius);

  const int icon_side = Scaled(kIconSize);
  const int padding = Scaled(kRowPadding);
  const int grip = settings_->bookmark_float_display == BookmarkFloatDisplay::kIconsOnly
      ? 0 : Scaled(kResizeGrip);
  const bool full = ExpandedNow() ||
      (expansion_animation_->state() == QAbstractAnimation::Running);
  const bool show_icons = true;
  const bool dark = DarkMode();
  const qreal content_right = panel.right() - (GripOnLeft() ? 0 : grip);
  const qreal content_left = panel.left() + (GripOnLeft() ? grip : 0);

  painter.setFont(UiFont(Scaled(kFontSize)));

  for (size_t index = 0; index < rows_.size(); ++index) {
    const Row& row = rows_[index];
    const QRectF box(content_left, row.rect.top(), content_right - content_left, row.rect.height());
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
      painter.drawRect(QRectF(panel.left(), at_top ? 0 : row.rect.top(), panel.width(),
                              at_top ? row.rect.bottom() : height()));

      QColor dot_color = ElaThemeColor(eTheme->getThemeMode(), BasicText);
      dot_color.setAlphaF(0.5);
      painter.setBrush(dot_color);
      const double dot_radius =
          std::max(1.0, static_cast<double>(Scaled(1.5)));
      const double gap = std::max(3.0, static_cast<double>(Scaled(4.0)));
      const double total = dot_radius * 6 + gap * 2;
      double dot_x = panel.center().x() - total / 2 + dot_radius;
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
    const QRectF icon_box = RowIconRect(row.rect);
    const qreal icon_padding = (Scaled(kMinIconWidth) - Scaled(kResizeGrip) - icon_side) / 2.0;
    const int layout_width = expansion_animation_->state() == QAbstractAnimation::Running
        ? std::max(width(), std::clamp(Scaled(settings_->bookmark_float_full_width), Scaled(kMinFullWidth), Scaled(kMaxFullWidth)))
        : panel_width_;
    const double text_width = std::max(0.0, layout_width - grip - icon_padding - padding - icon_side - Scaled(6));
    const QRectF text_box(dock_left_ ? icon_box.left() - Scaled(6) - text_width : icon_box.right() + Scaled(6), box.top(),
                          text_width,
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

    if (row.kind == RowKind::kBookmark) {
      if (show_icons && icons_ != nullptr && row.bookmark != nullptr) {
        icons_->Paint(&painter, icon_box, *row.bookmark, dark);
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
      const QRectF target = icon_box;
      const auto tool = row.kind == RowKind::kHeader ? ElaIconType::BookBookmark
          : row.kind == RowKind::kAdd ? ElaIconType::Star : ElaIconType::Ellipsis;
      if (!ElaFluentIcon::PaintLegacyTool(painter, tool, target, is_tool ? accent : normal))
        painter.drawText(target, Qt::AlignCenter, QString(QChar(glyph)));
      painter.setFont(UiFont(Scaled(kFontSize)));
    }

    if (full && !title.isEmpty()) {
      painter.save();
      if (expansion_animation_->state() == QAbstractAnimation::Running)
        painter.setOpacity(std::clamp((panel_width_ - static_cast<double>(Scaled(kMinIconWidth))) /
            std::max(1, layout_width - Scaled(kMinIconWidth)), 0.0, 1.0));
      painter.setPen(ElaThemeColor(eTheme->getThemeMode(), BasicText));
      painter.drawText(text_box, (dock_left_ ? Qt::AlignRight : Qt::AlignLeft) | Qt::AlignVCenter,
                       ElideTitle(title, painter.font(), text_box.width()));
      painter.restore();
    }
  }

  if (drop_row_ >= 0 && drop_row_ < static_cast<int>(rows_.size()) && rows_[drop_row_].bookmark) {
    painter.setPen(QPen(ElaThemeColor(eTheme->getThemeMode(), PrimaryNormal), 2));
    const qreal y = drop_after_ ? rows_[drop_row_].rect.bottom() : rows_[drop_row_].rect.top();
    painter.drawLine(QPointF(content_left + padding, y), QPointF(content_right - padding, y));
  }
  // Retain the existing grip style, using the outward edge when docked left.
  if (grip > 0) {
    QColor grip_color = ElaThemeColor(eTheme->getThemeMode(), BasicText);
    grip_color.setAlphaF(resizing_ ? 0.9 : 0.5);
    painter.setPen(Qt::NoPen);
    painter.setBrush(grip_color);
    const double bar_h = std::min<double>(height() * 0.4, Scaled(48));
    const QRectF bar((GripOnLeft() ? panel.left() + grip / 2.0 : panel.right() - grip / 2.0) - 1, height() / 2.0 - bar_h / 2.0, 2,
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
    SetExpanded(true);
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
  if (expansion_animation_->state() == QAbstractAnimation::Running)
    expansion_animation_->setCurrentTime(expansion_animation_->duration());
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
  if (expansion_animation_->state() == QAbstractAnimation::Running)
    expansion_animation_->setCurrentTime(expansion_animation_->duration());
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
  if (expansion_animation_->state() == QAbstractAnimation::Running)
    expansion_animation_->setCurrentTime(expansion_animation_->duration());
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
  StoreCurrentOffset(owner_ ? owner_->frameGeometry() : QRect());
  if (on_settings_changed_) {
    on_settings_changed_();
  }
}

void FloatingBookmarks::StoreCurrentOffset(const QRect& owner_bounds) {
  // Legacy offsets are physical pixels. In compact mode use the collapsed strip.
  const qreal dpi = owner_ ? owner_->devicePixelRatioF() : devicePixelRatioF();
  if (!settings_->bookmark_float_docked)
    settings_->bookmark_float_offset_x = (x() - owner_bounds.left() +
        (settings_->bookmark_float_display == BookmarkFloatDisplay::kIcons && dock_left_
             ? width() - Scaled(kMinIconWidth) : 0)) * dpi;
  settings_->bookmark_float_offset_y = (y() - owner_bounds.top()) * dpi;
}

void FloatingBookmarks::BeginResize(const QPoint& global) {
  if (expansion_animation_->state() == QAbstractAnimation::Running)
    expansion_animation_->setCurrentTime(expansion_animation_->duration());
  resizing_ = true;
  resize_origin_ = global;
  resize_start_width_ = panel_width_;
  resize_start_left_ = dock_left_;
  resize_start_offset_x_ = settings_ ? settings_->bookmark_float_offset_x : 0;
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
  if (!settings_->bookmark_float_docked && resize_start_left_ &&
      settings_->bookmark_float_display == BookmarkFloatDisplay::kFull) {
    const qreal dpi = owner_ ? owner_->devicePixelRatioF() : devicePixelRatioF();
    settings_->bookmark_float_offset_x = resize_start_offset_x_ + (resize_start_width_ - width) * dpi;
  }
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
  QTimer::singleShot(0, this, [this] {
    if (isVisible()) { Reposition(); SetAlwaysOnTop(false); repaint(); }
  });
}

void FloatingBookmarks::hideEvent(QHideEvent* event) {
  expansion_animation_->stop();
  collapse_timer_->stop();
  expanded_ = false;
  hover_ = pressed_ = -1;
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
    SetExpanded(true);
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
