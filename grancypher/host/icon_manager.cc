// Copyright 2026 Grancypher. All rights reserved.
//
// 图标管理窗口实现。设计说明见头文件。

#include "grancypher/host/icon_manager.h"

#include <algorithm>
#include <cmath>

#include <QtCore/QRect>
#include <QtCore/QSize>
#include <QtGui/QColor>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QPixmap>
#include <QtGui/QScreen>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLayoutItem>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

#include <ElaCheckBox.h>
#include <ElaFluentIcon.h>
#include <ElaMessageBar.h>
#include <ElaPushButton.h>
#include <ElaIconButton.h>
#include <ElaText.h>
#include <ElaTheme.h>

#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/nav_rail.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"

namespace grancypher {
namespace {

constexpr int kLabelPixelSize = 13;
constexpr int kHintPixelSize = 12;
constexpr int kRowHeight = 40;
constexpr int kGlyphSide = 18;

QString Hex(const QColor& color) { return color.name(QColor::HexArgb); }

QString GroupCardStyle(QWidget* owner) {
  QColor fill = ui::Role(ElaThemeType::BasicBase);
  if (ui::MaterialActive(owner)) {
    fill.setAlpha(ui::LayerAlpha(ui::SurfaceLayer::kCard));
  }
  QColor border = ui::Role(ElaThemeType::BasicBorder);
  border.setAlpha(ui::Dark() ? 170 : 120);
  return QStringLiteral(
             "QFrame#IconGroupCard{background:%1;border:1px solid %2;"
             "border-radius:10px;}")
      .arg(Hex(fill), Hex(border));
}

// 一行一个图标：预览字形 + 中文名 + 上下箭头。预览用 Fluent 字形，
// 和竖栏上的按钮是同一套码位；没有 Fluent 字体时 FontFor 会回退。
QPixmap GlyphPixmap(ElaIconType::IconName icon, const QColor& color,
                    qreal ratio) {
  const int side = kGlyphSide;
  QPixmap pixmap(static_cast<int>(std::lround(side * ratio)),
                 static_cast<int>(std::lround(side * ratio)));
  pixmap.setDevicePixelRatio(ratio);
  pixmap.fill(Qt::transparent);
  QPainter painter(&pixmap);
  painter.setFont(ElaFluentIcon::FontFor(icon, side - 2));
  painter.setPen(color);
  if (!ElaFluentIcon::PaintLegacyTool(painter, icon, QRectF(1, 1, side - 2, side - 2), color))
    painter.drawText(QRect(0, 0, side, side), Qt::AlignCenter,
                     ElaFluentIcon::SymbolFor(icon));
  painter.end();
  return pixmap;
}

void ClearLayout(QVBoxLayout* layout) {
  while (QLayoutItem* item = layout->takeAt(0)) {
    if (QWidget* widget = item->widget()) {
      // 信号处理里不能同步删掉发出信号的控件（勾选框），交给事件循环。
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }
}

}  // namespace

IconManagerWindow::IconManagerWindow(AppSettings* settings,
                                     IconManagerCallbacks callbacks,
                                     QWidget* parent)
    : ElaDialog(parent), live_settings_(settings), callbacks_(std::move(callbacks)) {
  if (settings) draft_ = *settings;
  settings_ = &draft_;
  setWindowTitle(QString::fromUtf8("Grancypher · 图标管理"));
  setAppBarHeight(30);
  // Separate scrollable columns keep every row usable at small window sizes.
  setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
  setProperty("GrancypherCustomFrame", true);
  setProperty("GrancypherShellWindow", true);
  EnsureShellBackdrop(this);
  TrackWindowOpacity(this);
  ApplyWindowOpacity(this, settings_ != nullptr ? settings_->window_opacity : 1.0);
  setIsFixedSize(false);
  setMinimumSize(660, 420);
  resize(780, 610);

  if (parent != nullptr) {
    const QRect parent_rect = parent->frameGeometry();
    const QRect available =
        parent->screen() != nullptr ? parent->screen()->availableGeometry()
                                    : QRect(0, 0, 1920, 1080);
    setMinimumSize(minimumSize().boundedTo(available.size()));
    resize(this->size().boundedTo(available.size() - QSize(24, 24)));
    const QSize size = this->size();
    int x = parent_rect.x() + (parent_rect.width() - size.width()) / 2;
    int y = parent_rect.y() + (parent_rect.height() - size.height()) / 2;
    x = std::clamp(x, available.left(),
                   std::max(available.left(), available.right() - size.width() + 1));
    y = std::clamp(y, available.top(),
                   std::max(available.top(), available.bottom() - size.height() + 1));
    move(x, y);
  }

  BuildUi();
  RebuildRows();
  const auto restyle = [this] {
    for (auto* card : findChildren<QFrame*>(QStringLiteral("IconGroupCard")))
      card->setStyleSheet(GroupCardStyle(this));
    RebuildRows();
  };
  ui::AttachAccentChangedHook(this, restyle);
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this, restyle);
  AttachShellSurfaceChangedHook(this, [this] {
    for (auto* card : findChildren<QFrame*>(QStringLiteral("IconGroupCard")))
      card->setStyleSheet(GroupCardStyle(this));
  });
}

void IconManagerWindow::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  ui::PaintWindowBackdrop(painter, rect());
  QDialog::paintEvent(event);
}

void IconManagerWindow::BuildUi() {
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(18, 14, 18, 16);
  root->setSpacing(12);

  auto* title = new ElaText(QString::fromUtf8("图标管理"), 20, this);
  title->setIsBold(true);
  root->addWidget(title);

  auto* hint = new ElaText(
      QString::fromUtf8("勾选显示图标，使用右侧箭头调整同一区域内的顺序。"),
      kHintPixelSize, this);
  hint->setTextStyle(ElaTextType::Caption);
  hint->setIsWrapAnywhere(true);
  root->addWidget(hint);

  auto* groups = new QHBoxLayout;
  groups->setSpacing(14);
  root->addLayout(groups, 1);
  auto* left_groups = new QVBoxLayout;
  left_groups->setSpacing(14);
  groups->addLayout(left_groups, 1);
  const auto add_group = [this](QBoxLayout* column_layout, const QString& title,
                                SidebarSection section, int stretch) {
    auto* card = new QFrame(this);
    card->setObjectName("IconGroupCard");
    card->setStyleSheet(GroupCardStyle(this));
    auto* box = new QVBoxLayout(card);
    box->setContentsMargins(12, 12, 12, 10);
    box->setSpacing(10);
    auto* header = new QHBoxLayout;
    auto* label = new ElaText(title, kLabelPixelSize, card);
    label->setIsBold(true);
    header->addWidget(label);
    header->addStretch();
    auto* amount = new ElaText(
        QString::number(KnownIds(section).size()), 12, card);
    amount->setTextStyle(ElaTextType::Caption);
    header->addWidget(amount);
    box->addLayout(header);
    auto* scroll = new QScrollArea(card);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui::MakeScrollTransparent(scroll);
    auto* page = new QWidget(scroll);
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    column->setAlignment(Qt::AlignTop);
    scroll->setWidget(page);
    box->addWidget(scroll, 1);
    column_layout->addWidget(card, stretch);
    return column;
  };

  navigation_rows_ = add_group(left_groups, QString::fromUtf8("导航区"),
                               SidebarSection::kNavigation, 2);
  bookmark_rows_ = add_group(left_groups, QString::fromUtf8("书签区"),
                             SidebarSection::kBookmarks, 1);
  tool_rows_ = add_group(groups, QString::fromUtf8("工具区"),
                         SidebarSection::kTools, 1);
  auto* footer = new QHBoxLayout;
  auto* status = new ElaText(QString::fromUtf8("点击保存后生效；取消或关闭将放弃本次修改。"), kHintPixelSize, this);
  status->setTextStyle(ElaTextType::Caption);
  status->setIsWrapAnywhere(true);
  footer->addWidget(status, 1);
  auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), this);
  auto* save = new ElaPushButton(QString::fromUtf8("保存"), this);
  for (auto* button : {cancel, save}) {
    button->setMinimumWidth(84);
    footer->addWidget(button);
  }
  save->setProperty("skyboundPrimary", true);
  save->setDefault(true);
  root->addLayout(footer);
  QObject::connect(cancel, &QAbstractButton::clicked, this, &QDialog::reject);
  QObject::connect(save, &QAbstractButton::clicked, this, [this] { Save(); });
}

void IconManagerWindow::Reload() {
  if (isVisible()) return;
  if (live_settings_) draft_ = *live_settings_;
  RebuildRows();
}

void IconManagerWindow::RebuildRows() {
  if (!navigation_rows_ || !bookmark_rows_ || !tool_rows_) {
    return;
  }
  ClearLayout(navigation_rows_);
  ClearLayout(bookmark_rows_);
  ClearLayout(tool_rows_);
  rows_.clear();

  RebuildSection(SidebarSection::kNavigation, navigation_rows_);
  RebuildSection(SidebarSection::kBookmarks, bookmark_rows_);
  RebuildSection(SidebarSection::kTools, tool_rows_);
  UpdateRowState();
}

void IconManagerWindow::RebuildSection(SidebarSection section,
                                       QVBoxLayout* layout) {
  for (const std::string& id : NormalizedOrder(section)) {
    const SidebarItemInfo* info = nullptr;
    for (const SidebarItemInfo& entry : SidebarItemCatalog()) {
      if (id == entry.id) {
        info = &entry;
        break;
      }
    }
    if (info == nullptr) {
      continue;
    }

    Row row;
    row.id = id;
    auto* holder = new QWidget();
    holder->setFixedHeight(kRowHeight);
    auto* line = new QHBoxLayout(holder);
    line->setContentsMargins(3, 4, 3, 4);
    line->setSpacing(8);

    const bool hidden = IsHidden(id);
    QColor glyph_color = hidden ? ui::Role(ElaThemeType::BasicText)
                                : ui::Role(ElaThemeType::PrimaryNormal);
    if (hidden) {
      glyph_color.setAlpha(120);
    }
    auto* glyph = new QLabel(holder);
    glyph->setFixedSize(kGlyphSide, kGlyphSide);
    glyph->setPixmap(GlyphPixmap(info->icon, glyph_color, devicePixelRatioF()));
    row.check = new ElaCheckBox(QString::fromUtf8(info->label), holder);
    // Keep the checkbox, preview and title in aligned columns.
    row.check->setText(QString());
    row.check->setAccessibleName(QString::fromUtf8(info->label));
    row.check->setFixedWidth(22);
    row.check->setChecked(!hidden);
    row.check->setCursor(Qt::PointingHandCursor);
    line->addWidget(row.check);
    line->addWidget(glyph);
    auto* name = new ElaText(QString::fromUtf8(info->label), kLabelPixelSize, holder);
    name->setMinimumWidth(0);
    name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    name->setToolTip(QString::fromUtf8(info->label));
    line->addWidget(name, 1);
    QObject::connect(row.check, &QAbstractButton::toggled, this,
                     [this, id](bool checked) { ToggleHidden(id, !checked); });

    row.up = new ElaIconButton(ElaIconType::AngleUp, 12, 28, 28, holder);
    row.down = new ElaIconButton(ElaIconType::AngleDown, 12, 28, 28, holder);
    for (ElaIconButton* button : {row.up, row.down}) {
      button->setBorderRadius(5);
      button->setCursor(Qt::PointingHandCursor);
    }
    row.up->setToolTip(QString::fromUtf8("上移"));
    row.down->setToolTip(QString::fromUtf8("下移"));
    row.up->setAccessibleName(QString::fromUtf8("上移 %1").arg(QString::fromUtf8(info->label)));
    row.down->setAccessibleName(QString::fromUtf8("下移 %1").arg(QString::fromUtf8(info->label)));
    QObject::connect(row.up, &QAbstractButton::clicked, this,
                     [this, id] { Move(id, -1); });
    QObject::connect(row.down, &QAbstractButton::clicked, this,
                     [this, id] { Move(id, 1); });
    line->addWidget(row.up);
    line->addWidget(row.down);

    layout->addWidget(holder);
    rows_.push_back(row);
  }
}

void IconManagerWindow::UpdateRowState() {
  if (tool_rows_ == nullptr) {
    return;
  }
  for (Row& row : rows_) {
    const SidebarSection section = SectionOf(row.id);
    const std::vector<std::string> order = NormalizedOrder(section);
    auto it = std::find(order.begin(), order.end(), row.id);
    if (it == order.end()) {
      row.up->setEnabled(false);
      row.down->setEnabled(false);
      continue;
    }
    const int index = static_cast<int>(it - order.begin());
    row.up->setEnabled(index > 0);
    row.down->setEnabled(index + 1 < static_cast<int>(order.size()));
  }
}

void IconManagerWindow::ToggleHidden(const std::string& id, bool hidden) {
  if (settings_ == nullptr) {
    return;
  }
  std::vector<std::string>& list = settings_->hidden_tools;
  auto it = std::find(list.begin(), list.end(), id);
  if (hidden && it == list.end()) {
    list.push_back(id);
  } else if (!hidden && it != list.end()) {
    list.erase(it);
  } else {
    return;
  }
  RebuildRows();
}

void IconManagerWindow::Move(const std::string& id, int delta) {
  if (settings_ == nullptr) {
    return;
  }
  const SidebarSection section = SectionOf(id);
  std::vector<std::string> order = NormalizedOrder(section);
  auto it = std::find(order.begin(), order.end(), id);
  if (it == order.end()) {
    return;
  }
  const int index = static_cast<int>(it - order.begin());
  const int target = index + delta;
  if (target < 0 || target >= static_cast<int>(order.size())) {
    return;
  }
  std::swap(order[index], order[target]);

  std::vector<std::string>& stored =
      section == SidebarSection::kNavigation ? settings_->navigation_order
                                             : settings_->tool_order;
  // 目录不认识的旧 id（已卸载扩展 / 旧版功能）留在配置末尾：竖栏会忽略
  // 它们，但用户以后装回旧版时排序还在。
  std::vector<std::string> merged = order;
  for (const std::string& old : stored) {
    // 同一份配置里重复的旧 id 只留一份，不然一次下移就能把 boss-key
    // 追加成一串。
    if (std::find(merged.begin(), merged.end(), old) == merged.end()) {
      merged.push_back(old);
    }
  }
  stored = std::move(merged);
  RebuildRows();
}

void IconManagerWindow::Save() {
  if (!live_settings_) return;
  const auto old_tools = live_settings_->tool_order;
  const auto old_navigation = live_settings_->navigation_order;
  const auto old_hidden = live_settings_->hidden_tools;
  live_settings_->tool_order = draft_.tool_order;
  live_settings_->navigation_order = draft_.navigation_order;
  live_settings_->hidden_tools = draft_.hidden_tools;
  if (callbacks_.save_settings) {
    QString error;
    if (!callbacks_.save_settings(&error)) {
      live_settings_->tool_order = old_tools;
      live_settings_->navigation_order = old_navigation;
      live_settings_->hidden_tools = old_hidden;
      ElaMessageBar::warning(ElaMessageBarType::TopRight,
                             QString::fromUtf8("图标管理"),
                             QString::fromUtf8("保存失败：") + error, 5000, this);
      return;
    }
  }
  if (callbacks_.apply) {
    callbacks_.apply();
  }
  accept();
}

std::vector<std::string> IconManagerWindow::NormalizedOrder(
    SidebarSection section) const {
  if (settings_ == nullptr) {
    return {};
  }
  const std::vector<std::string> known = KnownIds(section);
  if (section == SidebarSection::kNavigation) {
    return NormalizeNavigationOrder(settings_->navigation_order, known);
  }
  return NormalizeItemOrder(settings_->tool_order, known);
}

std::vector<std::string> IconManagerWindow::KnownIds(
    SidebarSection section) const {
  std::vector<std::string> ids;
  for (const SidebarItemInfo& entry : SidebarItemCatalog()) {
    if (entry.section == section) {
      ids.push_back(entry.id);
    }
  }
  return ids;
}

bool IconManagerWindow::IsHidden(const std::string& id) const {
  if (settings_ == nullptr) {
    return false;
  }
  return std::find(settings_->hidden_tools.begin(),
                   settings_->hidden_tools.end(),
                   id) != settings_->hidden_tools.end();
}

SidebarSection IconManagerWindow::SectionOf(const std::string& id) const {
  for (const SidebarItemInfo& entry : SidebarItemCatalog()) {
    if (id == entry.id) {
      return entry.section;
    }
  }
  return SidebarSection::kTools;
}

}  // namespace grancypher
