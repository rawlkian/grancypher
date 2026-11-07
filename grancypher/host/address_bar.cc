// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/address_bar.h"

#include <algorithm>
#include <utility>

#include <QtCore/QEasingCurve>
#include <QtCore/QEvent>
#include <QtCore/QParallelAnimationGroup>
#include <QtCore/QPoint>
#include <QtCore/QPropertyAnimation>
#include <QtCore/QSize>
#include <QtGui/QFont>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPaintEvent>
#include <QtGui/QAction>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QSizePolicy>
#include <QtWidgets/QToolButton>

#include <ElaFluentIcon.h>
#include <ElaIconButton.h>
#include <ElaLineEdit.h>
#include <ElaTheme.h>

#include "grancypher/host/host_log.h"
#include "grancypher/host/low_usage.h"
#include "grancypher/host/page_script.h"
#include "grancypher/host/popup_menu.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"

namespace grancypher {
namespace {

// 显隐动画时长。220ms 是「看得见但不拖沓」的档位：再短像闪一下，
// 再长会挡住点击。
constexpr int kVisibilityAnimationMs = 220;

}  // namespace

AddressBar::AddressBar(QWidget* parent, AppSettings* settings)
    : QWidget(parent), settings_(settings) {
  // A5：悬浮工具栏是独立顶层窗口，主窗口整体变淡时它也得跟着淡，否则
  // 60% 的游戏画面上浮着一条不透明的地址栏。它自己要用 windowOpacity 做
  // 显隐动画，所以这里只记基准值，动画结束值改成基准值（见
  // RunVisibilityAnimation）。
  // 低占用模式里整窗不做 alpha 混合：这条基准值必须按同一个口径起算，否则
  // 建得比首次 ApplyWindowOpacity 晚的这扇 Tool 窗口会自己变成分层窗口。
  base_opacity_ = grancypher::NormalizeWindowOpacity(
      grancypher::LowUsageMode()
          ? 1.0
          : (settings_ != nullptr ? settings_->window_opacity : 1.0));
  grancypher::AttachWindowOpacityHook(this, [this](double value) {
    base_opacity_ = value;
    if (visibility_animation_ == nullptr) {
      setWindowOpacity(base_opacity_);
    }
  });
  BuildUi();
}

void AddressBar::BuildUi() {
  setFixedHeight(options_.height);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

  auto* row = new QHBoxLayout(this);

  row->setContentsMargins(14, 4, 5, 4);
  row->setSpacing(6);
  row->setSizeConstraint(QLayout::SetNoConstraint);
  setMinimumWidth(0);
  setAttribute(Qt::WA_TranslucentBackground);
  setObjectName("FloatingAddressBar");
  setWindowTitle(QString::fromUtf8("地址栏"));
  address_ = new QLineEdit(this);
  address_->setObjectName("FloatingAddressInput");
  address_->setPlaceholderText(QString::fromUtf8("输入网址或搜索"));
  address_->setMinimumWidth(0);
  address_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
  address_->setClearButtonEnabled(false);
  address_->installEventFilter(this);
  QObject::connect(address_, &QLineEdit::returnPressed, this, [this] { SubmitAddress(); });
  row->addWidget(address_, 1);
  go_ = new ElaIconButton(ElaIconType::ArrowRight, 14, 28, 28, this);
  go_->setFluentGlyph(ElaFluentIcon::Glyph::kForward);
  go_->setObjectName("AddressGoButton");
  go_->setProperty("GrancypherSolidHighlight", true);
  go_->setBorderRadius(14);
  go_->setToolTip(QString::fromUtf8("跳转"));
  go_->setAccessibleName(QString::fromUtf8("跳转"));
  go_->setCursor(Qt::PointingHandCursor);
  QObject::connect(go_, &QAbstractButton::clicked, this, [this] { SubmitAddress(); });
  row->addWidget(go_);
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { UpdateColors(); });
  // 跳转按钮和文本选中色都缓存了强调色，换色时重算。
  ui::AttachAccentChangedHook(this, [this] { UpdateColors(); });
  UpdateColors();
  SetBarHeight(options_.height);
}

void AddressBar::UpdateColors() {
  const QColor accent = ui::Role(ElaThemeType::PrimaryNormal);
  go_->setIsSelected(true);
  go_->setLightHoverColor(accent);
  go_->setDarkHoverColor(accent);
  go_->setLightIconColor(Qt::white);
  go_->setDarkIconColor(Qt::white);
  go_->setLightHoverIconColor(Qt::white);
  go_->setDarkHoverIconColor(Qt::white);
  address_->setStyleSheet(QStringLiteral(
      "QLineEdit { background: transparent; border: none; padding: 0px; color: %1; "
      "selection-background-color: %2; selection-color: white; }")
      .arg(ui::Role(ElaThemeType::BasicText).name(),
           ui::Role(ElaThemeType::PrimaryNormal).name()));
  update();
}

void AddressBar::SubmitAddress() {
  if (address_ == nullptr) {
    return;
  }
  const QString text = address_->text().trimmed();
  if (text.isEmpty()) {
    return;
  }
  if (on_navigate_) on_navigate_(text.toStdString());
  else NavigateTo(text.toStdString());
  // 交还焦点。输入框一直占着键盘的话，游戏里的快捷键和 WASD 全失效，
  // 用户会以为「地址栏一用游戏就卡死了」。
  address_->clearFocus();
}

void AddressBar::ApplyState(const BrowserState& state) {
  if (address_ == nullptr) {
    return;
  }
  // 用户正在输入时不要覆盖——否则一边打字一边被导航事件改文字。
  if (address_->hasFocus()) {
    return;
  }
  const QString url = QString::fromStdString(state.url);
  if (address_->text() == url) {
    return;
  }
  address_->setText(url);
}

bool AddressBar::eventFilter(QObject* watched, QEvent* event) {
  if (watched == address_ && event->type() == QEvent::FocusIn) {
    // Chrome 的行为：点进地址栏就全选，可以直接重打。
    address_->selectAll();
    update();
  }
  if (watched == address_ && event->type() == QEvent::FocusOut) update();
  // 悬浮形态：主窗口或锚点视口一动就重新贴到游戏区顶部。
  if (anchor_ != nullptr && watched == anchor_) {
    if (event->type() == QEvent::Resize || event->type() == QEvent::Move) {
      Reposition();
    }
  }
  if (anchor_ != nullptr && watched == anchor_->window()) {
    switch (event->type()) {
      case QEvent::Move:
      case QEvent::Resize:
        Reposition();
        break;
      case QEvent::Show:
        Reposition();
        // 主窗口从隐藏 / 最小化恢复：工具栏直接出现，不重播动画。
        //
        // 这里**不能**用 isVisible() 挡：主窗口还没 show 时调过 show()，
        // Qt 认为工具栏已经是「可见」状态，但它的 owner 窗口当时是隐藏的，
        // 原生窗口并不会被映射，isVisible() 却仍是 true——启动时工具栏
        // 就会一直不出现，直到用户手动点一次。
        if (visible_target_ && visibility_animation_ == nullptr) {
          setWindowOpacity(base_opacity_);
          show();
          raise();
        }
        break;
      default:
        break;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void AddressBar::SetOptionsChangedHandler(
    std::function<void(const AddressBarOptions&)> handler) {
  on_options_changed_ = std::move(handler);
}

void AddressBar::ApplyOptions(const AddressBarOptions& options) {
  options_.navigation_visible = false;
  options_.address_visible = true;
  options_.address_width = std::max(0, options.address_width);
  SetBarHeight(options.height);
}

void AddressBar::ApplyAddressWidth(int width) {
  options_.address_width = std::max(0, width);
  Reposition();
}

void AddressBar::SetBarHeight(int height) {
  options_.height = std::clamp(height, 28, 56);
  setFixedHeight(options_.height);
  const int button = std::max(20, options_.height - 10);
  if (go_ != nullptr) {
    go_->setFixedSize(button, button);
    go_->setBorderRadius(button / 2);
    QFont font = go_->font();
    font.setPixelSize(std::clamp(button / 2, 12, 18));
    go_->setFont(font);
  }
  if (address_ != nullptr) address_->setFixedHeight(options_.height - 8);
  if (anchor_ != nullptr) {
    Reposition();
  }
  update();
}

void AddressBar::AttachTo(QWidget* anchor) {
  if (anchor_ == anchor) {
    Reposition();
    return;
  }
  if (anchor_ != nullptr) {
    anchor_->removeEventFilter(this);
    anchor_->window()->removeEventFilter(this);
  }
  anchor_ = anchor;

  if (anchor == nullptr) {
    StopVisibilityAnimation();
    setWindowFlags(Qt::Widget);
    hide();
    return;
  }

  // 带 parent 的 Qt::Tool：既是独立顶层窗口（能盖住 CEF 原生子窗口），
  // 又会跟着主窗口一起隐藏 / 最小化，不用自己处理生命周期。
  QWidget* host_window = anchor->window();
  setParent(host_window, Qt::Tool | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
  setAttribute(Qt::WA_ShowWithoutActivating, true);
  host_window->installEventFilter(this);
  // A12：分屏开关会直接改视口宽度而不改窗口宽度，只监听主窗口的 Resize
  // 会让地址栏停在旧位置。锚点自己的 Resize 也要跟。
  anchor->installEventFilter(this);
  Reposition();
  hide();
  setWindowOpacity(base_opacity_);
}

void AddressBar::SetBarVisible(bool visible, bool animate) {
  visible_target_ = visible;

  // 低占用模式：显隐这 220ms 里每帧都在挪窗口，还顺带把整个 Tool 窗口做成
  // 分层窗口（淡入淡出走 windowOpacity）。直接走 animate=false 那条路。
  if (grancypher::LowUsageMode()) {
    animate = false;
  }

  // 还没贴到视口（启动阶段）：没有可动画的位置，退回普通显隐。
  if (anchor_ == nullptr) {
    setVisible(visible);
    return;
  }

  if (visible) {
    if (!animate) {
      StopVisibilityAnimation();
      Reposition();
      setWindowOpacity(base_opacity_);
      show();
      raise();
      return;
    }
    if (isHidden()) {
      // 起点在视口上沿之上：整条窗口先藏在网页顶边之外，再推下来。
      const QRect target = TargetGeometry();
      setGeometry(target.x(), target.y() - target.height(), target.width(),
                  target.height());
      setWindowOpacity(0.0);
      show();
      raise();
    }
    RunVisibilityAnimation(true);
    return;
  }

  if (!animate) {
    StopVisibilityAnimation();
    hide();
    setWindowOpacity(base_opacity_);
    Reposition();
    return;
  }
  if (isHidden()) {
    return;
  }
  RunVisibilityAnimation(false);
}

QRect AddressBar::TargetGeometry() const {
  if (anchor_ == nullptr) {
    return geometry();
  }
  const int inset = std::min(8, anchor_->width() / 8);
  const int available = std::max(0, anchor_->width() - inset * 2);
  const int preferred = options_.address_width > 0 ? options_.address_width : 560;
  const int bar_width = std::min(available, preferred);
  const QPoint origin = anchor_->mapToGlobal(
      QPoint((anchor_->width() - bar_width) / 2, 8));
  return QRect(origin, QSize(bar_width, options_.height));
}

void AddressBar::Reposition() {
  if (anchor_ == nullptr) {
    return;
  }
  // 拖动 / 缩放主窗口时动画可能还在跑：直接定格，别让动画把窗口带回旧锚点。
  if (visibility_animation_ != nullptr) {
    const bool visible = visible_target_;
    StopVisibilityAnimation();
    setWindowOpacity(base_opacity_);
    if (!visible) {
      hide();
    }
  }
  setGeometry(TargetGeometry());
}

void AddressBar::RunVisibilityAnimation(bool visible) {
  StopVisibilityAnimation();
  const QRect target = TargetGeometry();
  const QPoint end_position =
      visible ? target.topLeft()
              : QPoint(target.x(), target.y() - target.height());
  const QEasingCurve::Type easing =
      visible ? QEasingCurve::OutCubic : QEasingCurve::InCubic;

  auto* group = new QParallelAnimationGroup(this);
  auto* slide = new QPropertyAnimation(this, "pos", group);
  slide->setDuration(kVisibilityAnimationMs);
  slide->setEasingCurve(easing);
  slide->setEndValue(end_position);

  auto* fade = new QPropertyAnimation(this, "windowOpacity", group);
  fade->setDuration(kVisibilityAnimationMs);
  fade->setEasingCurve(easing);
  fade->setEndValue(visible ? base_opacity_ : 0.0);

  group->addAnimation(slide);
  group->addAnimation(fade);
  visibility_animation_ = group;

  QObject::connect(group, &QParallelAnimationGroup::finished, this,
                   [this, group, visible] {
                     if (visibility_animation_ != group) {
                       return;
                     }
                     visibility_animation_ = nullptr;
                     group->deleteLater();
                     if (!visible) {
                       hide();
                       // 复位：下次显示从目标位置计算起点，播放器不会
                       // 因为窗口停在上一帧而把「推入」演成横向漂移。
                       setWindowOpacity(base_opacity_);
                       setGeometry(TargetGeometry());
                     }
                   });
  group->start();
}

void AddressBar::StopVisibilityAnimation() {
  if (visibility_animation_ == nullptr) {
    return;
  }
  QParallelAnimationGroup* group = visibility_animation_;
  visibility_animation_ = nullptr;
  group->stop();
  group->deleteLater();
}

void AddressBar::OpenOptionsMenu() {
  // QMenu 必须堆分配：popup() 是异步的，栈上对象一出作用域菜单就没了。
  auto* menu = new QMenu(this);
  ui::PolishPopupMenu(menu);
  QObject::connect(menu, &QMenu::aboutToHide, menu,
                   [menu] { menu->deleteLater(); });

  // 菜单项全部当场生效，改完把整组选项回抛给调用方落盘。
  const auto publish = [this] {
    if (on_options_changed_) {
      on_options_changed_(options_);
    }
  };

  struct Choice {
    const char* label;
    int value;
  };

  QAction* height_title = menu->addAction(QString::fromUtf8("工具栏高度"));
  height_title->setEnabled(false);
  const Choice heights[] = {{"紧凑", kAddressBarCompact},
                            {"标准", kAddressBarStandard},
                            {"宽松", kAddressBarRoomy}};
  for (const Choice& choice : heights) {
    QAction* action = menu->addAction(QString::fromUtf8(choice.label));
    action->setCheckable(true);
    action->setChecked(options_.height == choice.value);
    const int value = choice.value;
    QObject::connect(action, &QAction::triggered, menu, [this, value, publish] {
      SetBarHeight(value);
      publish();
    });
  }

  menu->addSeparator();
  QAction* width_title = menu->addAction(QString::fromUtf8("地址栏宽度"));
  width_title->setEnabled(false);
  const Choice widths[] = {{"自适应", kAddressBarWidthAuto},
                           {"窄 320", kAddressBarWidthNarrow},
                           {"中 480", kAddressBarWidthMedium},
                           {"宽 640", kAddressBarWidthWide}};
  for (const Choice& choice : widths) {
    QAction* action = menu->addAction(QString::fromUtf8(choice.label));
    action->setCheckable(true);
    action->setChecked(options_.address_width == choice.value);
    const int value = choice.value;
    QObject::connect(action, &QAction::triggered, menu, [this, value, publish] {
      options_.address_width = value;
      ApplyAddressWidth(value);
      publish();
    });
  }

  menu->popup(mapToGlobal(QPoint(width() - 10, height())));
}

void AddressBar::paintEvent(QPaintEvent* event) {
  Q_UNUSED(event);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  const QRectF surface = QRectF(rect()).adjusted(1, 1, -1, -1);
  QLinearGradient fill(surface.topLeft(), surface.bottomLeft());
  const QColor base = ui::Role(ElaThemeType::BasicBase);
  fill.setColorAt(0, ui::Dark() ? base.lighter(115) : base.lighter(104));
  fill.setColorAt(1, base);
  QColor border = ui::Role(address_->hasFocus() ? ElaThemeType::PrimaryNormal
                                              : ElaThemeType::BasicBorder);
  border.setAlpha(address_->hasFocus() ? 180 : 130);
  painter.setPen(QPen(border, 1));
  painter.setBrush(fill);
  painter.drawRoundedRect(surface, surface.height() / 2, surface.height() / 2);
}

}  // namespace grancypher
