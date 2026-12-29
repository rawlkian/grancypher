// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/extension_menu.h"

#include <algorithm>

#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtGui/QFont>
#include <QtGui/QFontMetrics>
#include <QtGui/QKeyEvent>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPaintEvent>
#include <QtGui/QPixmap>
#include <QtGui/QRadialGradient>
#include <QtGui/QShowEvent>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <ElaFluentIcon.h>
#include <ElaIconButton.h>
#include <ElaTheme.h>

#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace {

QFont UiFont(int pixel_size, QFont::Weight weight = QFont::Normal) {
  QFont font(QStringLiteral("Microsoft YaHei UI"));
  font.setPixelSize(pixel_size);
  font.setWeight(weight);
  return font;
}

void StyleIconButton(ElaIconButton* button, const QColor& icon,
                     const QColor& hover_icon, const QColor& hover_bg) {
  if (button == nullptr) return;
  button->setLightIconColor(icon);
  button->setDarkIconColor(icon);
  button->setLightHoverIconColor(hover_icon);
  button->setDarkHoverIconColor(hover_icon);
  button->setLightHoverColor(hover_bg);
  button->setDarkHoverColor(hover_bg);
}

QColor WithAlpha(QColor color, int alpha) {
  color.setAlpha(alpha);
  return color;
}

class ExtensionMenuIcon : public QWidget {
 public:
  ExtensionMenuIcon(const QString& icon_path, const QString& name, QWidget* parent)
      : QWidget(parent) {
    setFixedSize(30, 30);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    const QString trimmed = name.trimmed();
    fallback_ = trimmed.isEmpty() ? QStringLiteral("?")
                                  : trimmed.left(1).toUpper();
    if (!icon_path.isEmpty()) {
      const QIcon icon(icon_path);
      if (!icon.isNull()) pixmap_ = icon.pixmap(QSize(30, 30), devicePixelRatioF());
    }
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const QColor accent = ui::Role(ElaThemeType::PrimaryNormal);
    if (pixmap_.isNull()) {
      painter.setFont(UiFont(15, QFont::DemiBold));
      painter.setPen(accent);
      painter.drawText(rect(), Qt::AlignCenter, fallback_);
      return;
    }
    const QSizeF source = pixmap_.deviceIndependentSize();
    if (source.width() <= 0 || source.height() <= 0) return;
    const qreal scale = std::min(width() / source.width(),
                                 height() / source.height());
    const QSizeF size(source.width() * scale, source.height() * scale);
    const QRectF target((width() - size.width()) / 2.0,
                        (height() - size.height()) / 2.0,
                        size.width(), size.height());
    painter.drawPixmap(target, pixmap_, QRectF(pixmap_.rect()));
  }

 private:
  QString fallback_;
  QPixmap pixmap_;
};

class ElidedLabel : public QLabel {
 public:
  ElidedLabel(const QString& text, QWidget* parent) : QLabel(text, parent) {
    setTextFormat(Qt::PlainText);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  }

  QSize minimumSizeHint() const override {
    return QSize(0, QLabel::minimumSizeHint().height());
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    painter.setFont(font());
    painter.setPen(palette().color(QPalette::WindowText));
    const QFontMetrics metrics(font());
    const QString shown = metrics.elidedText(text(), Qt::ElideRight, width());
    painter.drawText(rect(), Qt::AlignLeft | Qt::AlignVCenter, shown);
  }
};

class ExtensionMenuDivider : public QWidget {
 public:
  explicit ExtensionMenuDivider(QWidget* parent) : QWidget(parent) {
    setFixedHeight(1);
    setAttribute(Qt::WA_TransparentForMouseEvents);
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    Q_UNUSED(event);
    QPainter painter(this);
    QColor line = ui::Role(ElaThemeType::BasicBorder);
    line.setAlpha(ui::Dark() ? 95 : 65);
    painter.fillRect(rect(), line);
  }
};

class ExtensionMorePanel : public QWidget {
 public:
  explicit ExtensionMorePanel(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("ExtensionMenuMorePanel"));
    setFixedWidth(176);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(6, 10, 6, 6);
    layout->setSpacing(2);
    open_folder_ = MakeAction(QStringLiteral("ExtensionMenuMoreOpenFolder"),
                              QString::fromUtf8("打开扩展文件夹"));
    manage_ = MakeAction(QStringLiteral("ExtensionMenuMoreManage"),
                         QString::fromUtf8("管理扩展程序…"));
    layout->addWidget(open_folder_);
    layout->addWidget(manage_);
  }

  QPushButton* open_folder() const { return open_folder_; }
  QPushButton* manage() const { return manage_; }

 protected:
  void paintEvent(QPaintEvent* event) override {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF bounds = QRectF(rect()).adjusted(0.5, 4.5, -0.5, -0.5);
    QPainterPath path;
    path.addRoundedRect(bounds, 9, 9);
    painter.fillPath(path, ui::Role(ElaThemeType::PopupBase).lighter(102));
    painter.setPen(QPen(ui::Role(ElaThemeType::PopupBorder), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(path);
  }

 private:
  QPushButton* MakeAction(const QString& object_name, const QString& text) {
    auto* button = new QPushButton(text, this);
    button->setObjectName(object_name);
    button->setFont(UiFont(12));
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setFixedHeight(32);
    return button;
  }

  QPushButton* open_folder_ = nullptr;
  QPushButton* manage_ = nullptr;
};

QString RowSubtitle(const ExtensionMenuEntry& entry) {
  QStringList parts;
  if (!entry.version.isEmpty()) parts << QStringLiteral("v") + entry.version;
  parts << (entry.enabled ? QStringLiteral("已启用") : QStringLiteral("已停用"));
  return parts.join(QStringLiteral(" · "));
}

}  // namespace

class ExtensionMenuRow : public QWidget {
 public:
  ExtensionMenuRow(const ExtensionMenuEntry& entry,
                   ExtensionMenuCallbacks callbacks,
                   std::function<void(ExtensionMenuRow*)> on_more,
                   QWidget* parent)
      : QWidget(parent), entry_(entry), callbacks_(std::move(callbacks)),
        on_more_(std::move(on_more)) {
    setFixedHeight(48);
    auto* outer = new QHBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(2);

    launch_ = new QPushButton(this);
    launch_->setObjectName(QStringLiteral("ExtensionMenuLaunch"));
    launch_->setCursor(Qt::PointingHandCursor);
    launch_->setFocusPolicy(Qt::StrongFocus);
    launch_->setAccessibleName(entry_.name);
    launch_->setToolTip(entry_.name);
    launch_->setMinimumWidth(0);
    launch_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    launch_->setFixedHeight(44);

    auto* launch_layout = new QHBoxLayout(launch_);
    launch_layout->setContentsMargins(7, 5, 7, 5);
    launch_layout->setSpacing(10);
    icon_ = new ExtensionMenuIcon(entry_.icon_path, entry_.name, launch_);
    launch_layout->addWidget(icon_);

    auto* text_column = new QVBoxLayout();
    text_column->setContentsMargins(0, 0, 0, 0);
    text_column->setSpacing(1);
    name_label_ = new ElidedLabel(entry_.name.isEmpty()
                                      ? QStringLiteral("未命名扩展") : entry_.name,
                                  launch_);
    name_label_->setObjectName(QStringLiteral("ExtensionMenuName"));
    name_label_->setFont(UiFont(13, QFont::DemiBold));
    name_label_->setFixedHeight(18);
    sub_label_ = new ElidedLabel(RowSubtitle(entry_), launch_);
    sub_label_->setObjectName(QStringLiteral("ExtensionMenuSub"));
    sub_label_->setFont(UiFont(11));
    sub_label_->setFixedHeight(15);
    text_column->addWidget(name_label_);
    text_column->addWidget(sub_label_);
    launch_layout->addLayout(text_column, 1);

    outer->addWidget(launch_, 1);

    pin_ = new ElaIconButton(ElaIconType::Thumbtack, 12, this);
    pin_->setObjectName(QStringLiteral("ExtensionMenuPin"));
    pin_->setFixedSize(26, 26);
    pin_->setBorderRadius(7);
    pin_->setProperty("GrancypherSolidHighlight", true);
    pin_->setCursor(Qt::PointingHandCursor);
    pin_->setCheckable(true);
    pin_->setChecked(entry_.pinned);
    outer->addWidget(pin_);

    more_ = new ElaIconButton(ElaIconType::EllipsisVertical, 12, this);
    more_->setObjectName(QStringLiteral("ExtensionMenuMore"));
    more_->setFixedSize(26, 26);
    more_->setBorderRadius(7);
    more_->setProperty("GrancypherSolidHighlight", true);
    more_->setCursor(Qt::PointingHandCursor);
    more_->setToolTip(QString::fromUtf8("更多操作"));
    outer->addWidget(more_);

    UpdatePinVisual();
    QObject::connect(launch_, &QPushButton::clicked, this, [this] {
      auto callbacks = callbacks_;
      if (QWidget* popup = window()) popup->close();
      if (callbacks.launch) callbacks.launch(entry_);
    });
    QObject::connect(pin_, &QAbstractButton::clicked, this, [this](bool checked) {
      entry_.pinned = checked;
      UpdatePinVisual();
      auto callbacks = callbacks_;
      if (callbacks.pin_changed) callbacks.pin_changed(entry_, checked);
    });
    QObject::connect(more_, &QAbstractButton::clicked, this, [this] {
      if (on_more_) on_more_(this);
    });
  }

  const ExtensionMenuEntry& entry() const { return entry_; }
  QWidget* more_button() const { return more_; }
  void SetMoreSelected(bool selected) {
    more_selected_ = selected;
    ApplyTheme();
  }

  void ApplyTheme() {
    const QColor text = ui::Role(ElaThemeType::BasicText);
    const QColor muted = ui::Role(ElaThemeType::BasicTextNoFocus);
    const QColor accent = ui::Role(ElaThemeType::PrimaryNormal);
    const QColor hover_bg = WithAlpha(accent, ui::Dark() ? 40 : 22);

    StyleIconButton(pin_, entry_.pinned ? accent : muted,
                    entry_.pinned ? accent : text, hover_bg);
    pin_->setIsSelected(entry_.pinned);
    StyleIconButton(more_, more_selected_ ? accent : muted,
                    more_selected_ ? accent : text,
                    more_selected_ ? WithAlpha(accent, ui::Dark() ? 54 : 30)
                                   : hover_bg);
    more_->setIsSelected(more_selected_);
    update();
    icon_->update();
  }

 private:
  void UpdatePinVisual() {
    pin_->setFluentGlyph(entry_.pinned ? ElaFluentIcon::Glyph::kUnpin
                                       : ElaFluentIcon::Glyph::kPin);
    pin_->setToolTip(QString::fromUtf8(entry_.pinned ? "取消固定" : "固定到侧边工具区"));
    ApplyTheme();
  }

  ExtensionMenuEntry entry_;
  ExtensionMenuCallbacks callbacks_;
  std::function<void(ExtensionMenuRow*)> on_more_;
  QPushButton* launch_ = nullptr;
  QLabel* name_label_ = nullptr;
  QLabel* sub_label_ = nullptr;
  ExtensionMenuIcon* icon_ = nullptr;
  ElaIconButton* pin_ = nullptr;
  ElaIconButton* more_ = nullptr;
  bool more_selected_ = false;
};

ExtensionCollectionMenu::ExtensionCollectionMenu(
    std::vector<ExtensionMenuEntry> entries,
    ExtensionMenuCallbacks callbacks, QWidget* parent)
    : QWidget(parent), callbacks_(std::move(callbacks)) {
  setWindowFlags(Qt::Popup | Qt::FramelessWindowHint |
                 Qt::NoDropShadowWindowHint);
  setAttribute(Qt::WA_TranslucentBackground);
  setAttribute(Qt::WA_DeleteOnClose);
  setFocusPolicy(Qt::StrongFocus);
  setObjectName(QStringLiteral("ExtensionCollectionMenu"));
  setFixedWidth(kWidth);

  root_layout_ = new QVBoxLayout(this);
  root_layout_->setContentsMargins(12, 10, 12, 10);
  root_layout_->setSpacing(0);

  auto* section = new QWidget(this);
  section->setFixedHeight(26);
  auto* section_layout = new QHBoxLayout(section);
  section_layout->setContentsMargins(2, 0, 0, 0);
  section_layout->setSpacing(6);
  auto* section_title = new QLabel(QString::fromUtf8("已安装扩展"), section);
  section_title->setObjectName(QStringLiteral("ExtensionMenuSection"));
  section_title->setFont(UiFont(12, QFont::DemiBold));
  section_layout->addWidget(section_title);
  auto* count = new QLabel(QString::number(entries.size()), section);
  count->setObjectName(QStringLiteral("ExtensionMenuCount"));
  count->setFont(UiFont(10, QFont::DemiBold));
  count->setAlignment(Qt::AlignCenter);
  count->setFixedHeight(16);
  section_layout->addWidget(count);
  section_layout->addStretch(1);
  auto* close = new ElaIconButton(ElaIconType::Xmark, 11, section);
  close->setObjectName(QStringLiteral("ExtensionMenuClose"));
  close->setFixedSize(24, 24);
  close->setBorderRadius(7);
  close->setProperty("GrancypherSolidHighlight", true);
  close->setCursor(Qt::PointingHandCursor);
  close->setToolTip(QString::fromUtf8("关闭"));
  QObject::connect(close, &QAbstractButton::clicked, this, &QWidget::close);
  section_layout->addWidget(close, 0, Qt::AlignVCenter);
  root_layout_->addWidget(section);
  root_layout_->addSpacing(4);

  if (entries.empty()) {
    auto* empty = new QWidget(this);
    auto* empty_layout = new QVBoxLayout(empty);
    empty_layout->setContentsMargins(10, 8, 10, 16);
    empty_layout->setSpacing(3);
    auto* empty_title = new QLabel(QString::fromUtf8("尚未安装扩展程序"), empty);
    empty_title->setObjectName(QStringLiteral("ExtensionMenuEmptyTitle"));
    empty_title->setFont(UiFont(13, QFont::DemiBold));
    empty_title->setAlignment(Qt::AlignCenter);
    auto* empty_sub = new QLabel(QString::fromUtf8("可在扩展管理中加载已解压的扩展程序"), empty);
    empty_sub->setObjectName(QStringLiteral("ExtensionMenuEmptySub"));
    empty_sub->setFont(UiFont(11));
    empty_sub->setAlignment(Qt::AlignCenter);
    empty_layout->addWidget(empty_title);
    empty_layout->addWidget(empty_sub);
    root_layout_->addWidget(empty);
  } else {
    rows_.reserve(entries.size());
    for (const ExtensionMenuEntry& entry : entries) {
      auto* row = new ExtensionMenuRow(
          entry, callbacks_,
          [this](ExtensionMenuRow* target) { ToggleMore(target); }, this);
      rows_.push_back(row);
      root_layout_->addWidget(row);
    }
  }

  root_layout_->addSpacing(8);
  root_layout_->addWidget(new ExtensionMenuDivider(this));
  root_layout_->addSpacing(8);
  auto* manage = new QPushButton(QString::fromUtf8("管理扩展程序"), this);
  manage->setObjectName(QStringLiteral("ExtensionMenuManage"));
  manage->setFont(UiFont(13, QFont::DemiBold));
  manage->setCursor(Qt::PointingHandCursor);
  manage->setFocusPolicy(Qt::StrongFocus);
  manage->setFixedHeight(34);
  QObject::connect(manage, &QPushButton::clicked, this, [this] {
    auto callbacks = callbacks_;
    this->close();
    if (callbacks.manage) callbacks.manage();
  });
  root_layout_->addWidget(manage);

  auto* more_panel = new ExtensionMorePanel(this);
  more_panel_ = more_panel;
  more_open_folder_ = more_panel->open_folder();
  more_manage_ = more_panel->manage();
  more_panel_->hide();
  auto activate_more = [this](bool manage_extension) {
    if (more_row_ == nullptr) return;
    auto callbacks = callbacks_;
    const ExtensionMenuEntry entry = more_row_->entry();
    HideMore(false);
    this->close();
    if (manage_extension) {
      if (callbacks.manage_extension) callbacks.manage_extension(entry);
    } else if (callbacks.open_folder) {
      callbacks.open_folder(entry);
    }
  };
  QObject::connect(more_open_folder_, &QPushButton::clicked, this,
                   [activate_more] { activate_more(false); });
  QObject::connect(more_manage_, &QPushButton::clicked, this,
                   [activate_more] { activate_more(true); });

  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                   [this](ElaThemeType::ThemeMode) { ApplyTheme(); });
  ui::AttachAccentChangedHook(this, [this] { ApplyTheme(); });
  ApplyTheme();
  adjustSize();
  base_height_ = height();
}

void ExtensionCollectionMenu::ApplyTheme() {
  const bool dark = ui::Dark();
  const QColor text = ui::Role(ElaThemeType::BasicText);
  const QColor details = ui::Role(ElaThemeType::BasicDetailsText);
  const QColor accent = ui::Role(ElaThemeType::PrimaryNormal);
  const QColor hover = WithAlpha(accent, dark ? 40 : 22);
  const QColor pressed = WithAlpha(accent, dark ? 56 : 32);
  const QColor selected = WithAlpha(accent, dark ? 54 : 30);
  const QColor selected_border = WithAlpha(accent, dark ? 92 : 60);
  const QColor pill_bg = WithAlpha(ui::Role(ElaThemeType::BasicBase), dark ? 145 : 195);
  const QColor pill_border = WithAlpha(ui::Role(ElaThemeType::BasicBorder), dark ? 110 : 80);
  const QColor primary_text = ui::Role(ElaThemeType::BasicTextInvert);
  QColor primary_hover = accent.lighter(106);
  QColor primary_pressed = accent.darker(106);

  setStyleSheet(
      QStringLiteral(
          "QPushButton#ExtensionMenuLaunch { background: transparent; "
          "border: 1px solid transparent; border-radius: 9px; padding: 0; }"
          "QPushButton#ExtensionMenuLaunch:hover { background: %1; "
          "border-color: %2; }"
          "QPushButton#ExtensionMenuLaunch:pressed { background: %3; }"
          "QPushButton#ExtensionMenuLaunch:focus { outline: none; }"
          "QLabel#ExtensionMenuName { color: %4; }"
          "QLabel#ExtensionMenuSub { color: %5; }"
          "QLabel#ExtensionMenuSection { color: %5; }"
          "QLabel#ExtensionMenuCount { color: %5; background: %6; "
          "border: 1px solid %7; border-radius: 8px; padding: 0 7px; }"
          "QLabel#ExtensionMenuEmptyTitle { color: %4; }"
          "QLabel#ExtensionMenuEmptySub { color: %5; }"
          "QPushButton#ExtensionMenuManage { background: %8; color: %9; "
          "border: 1px solid transparent; border-radius: 8px; padding: 0 12px; }"
          "QPushButton#ExtensionMenuManage:hover { background: %10; }"
          "QPushButton#ExtensionMenuManage:pressed { background: %11; }"
          "QPushButton#ExtensionMenuManage:focus { outline: none; }"
          "QPushButton#ExtensionMenuMoreOpenFolder, "
          "QPushButton#ExtensionMenuMoreManage { background: transparent; "
          "border: 0; border-radius: 6px; color: %4; text-align: left; "
          "padding: 0 9px; }"
          "QPushButton#ExtensionMenuMoreOpenFolder:hover, "
          "QPushButton#ExtensionMenuMoreManage:hover { background: %1; }"
          "QPushButton#ExtensionMenuMoreOpenFolder:pressed, "
          "QPushButton#ExtensionMenuMoreManage:pressed { background: %3; }"
          "QPushButton#ExtensionMenuMoreOpenFolder:focus, "
          "QPushButton#ExtensionMenuMoreManage:focus { outline: none; }")
          .arg(hover.name(QColor::HexArgb),
               selected_border.name(QColor::HexArgb),
               pressed.name(QColor::HexArgb), text.name(),
               details.name(), pill_bg.name(QColor::HexArgb),
               pill_border.name(QColor::HexArgb), accent.name(),
               primary_text.name(), primary_hover.name(),
               primary_pressed.name()));

  if (auto* close = findChild<ElaIconButton*>(
          QStringLiteral("ExtensionMenuClose"))) {
    StyleIconButton(close, ui::Role(ElaThemeType::BasicTextNoFocus), text, hover);
  }
  for (ExtensionMenuRow* row : rows_) {
    if (row != nullptr) row->ApplyTheme();
  }
  if (more_panel_ != nullptr) more_panel_->update();
  update();
}

void ExtensionCollectionMenu::ToggleMore(ExtensionMenuRow* row) {
  if (row == nullptr) return;
  if (more_row_ == row) {
    HideMore(true);
    return;
  }
  HideMore(false);
  more_row_ = row;
  row->SetMoreSelected(true);
  const int row_index = root_layout_->indexOf(row);
  if (row_index >= 0) {
    root_layout_->insertWidget(row_index + 1, more_panel_, 0,
                               Qt::AlignRight | Qt::AlignTop);
  }
  more_panel_->show();
  more_panel_->raise();
  root_layout_->activate();
  resize(kWidth, root_layout_->sizeHint().height());
  if (callbacks_.relayout) callbacks_.relayout(this, width(), height());
}

void ExtensionCollectionMenu::HideMore(bool notify_layout) {
  if (more_row_ == nullptr) return;
  more_row_->SetMoreSelected(false);
  more_row_ = nullptr;
  root_layout_->removeWidget(more_panel_);
  more_panel_->hide();
  if (!notify_layout) return;
  root_layout_->activate();
  resize(kWidth, base_height_);
  if (callbacks_.relayout) callbacks_.relayout(this, width(), height());
}

void ExtensionCollectionMenu::paintEvent(QPaintEvent* event) {
  Q_UNUSED(event);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  QPainterPath path;
  path.addRoundedRect(bounds, 12, 12);
  const QColor base = ui::Role(ElaThemeType::PopupBase);
  QLinearGradient background(rect().topLeft(), rect().bottomLeft());
  background.setColorAt(0.0, base.lighter(103));
  background.setColorAt(1.0, base);
  painter.fillPath(path, background);
  painter.save();
  painter.setClipPath(path);
  QColor tint = ui::Role(ElaThemeType::PrimaryNormal);
  tint.setAlpha(ui::Dark() ? 26 : 14);
  QRadialGradient glow(QPointF(width() * 0.78, 0), width() * 0.85);
  glow.setColorAt(0.0, tint);
  glow.setColorAt(1.0, WithAlpha(tint, 0));
  painter.fillRect(rect(), glow);
  painter.restore();
  painter.setPen(QPen(ui::Role(ElaThemeType::PopupBorder), 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(path);
}

void ExtensionCollectionMenu::keyPressEvent(QKeyEvent* event) {
  if (event->key() == Qt::Key_Escape) {
    if (more_row_ != nullptr) {
      HideMore(true);
    } else {
      close();
    }
    event->accept();
    return;
  }
  QWidget::keyPressEvent(event);
}

void ExtensionCollectionMenu::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  setFocus(Qt::PopupFocusReason);
}

}  // namespace grancypher
