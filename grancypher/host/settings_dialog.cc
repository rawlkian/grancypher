#include <ElaSoftHighlight.h>
// Copyright 2026 Grancypher. All rights reserved.
//
// 设置界面的实现。设计取舍见 settings_dialog.h 顶部注释。

#include "grancypher/host/settings_dialog.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QSignalBlocker>
#include <QtCore/QStandardPaths>
#include <QtCore/QStringList>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QFont>
#include <QtGui/QScreen>
#include <QtGui/QShowEvent>
#include <QtGui/QResizeEvent>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtWidgets/QAbstractButton>
#include <QtCore/QPropertyAnimation>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QComboBox>
#include <QtGui/QConicalGradient>
#include <QtWidgets/QCheckBox>
#include <QtGui/QImageReader>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFrame>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QInputDialog>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLayoutItem>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QSlider>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QStyledItemDelegate>
#include <QtWidgets/QStyleOptionViewItem>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

// Qt 的头文件已经定义了 NOMINMAX，windows.h 放在后面不会把 std::min/max
// 变成宏。这里只用 SetWindowPos 切 z-order。
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shlguid.h>

#include <ElaCheckBox.h>
#include <ElaComboBox.h>
#include <ElaFluentIcon.h>
#include <ElaLineEdit.h>
#include <ElaPushButton.h>
#include <ElaScrollArea.h>
#include <ElaScrollPageArea.h>
#include <ElaSlider.h>
#include <ElaSpinBox.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <ElaToggleSwitch.h>

#include "include/cef_version.h"

#include "grancypher/core/cache_info.h"
#include "grancypher/core/update_check.h"
#include "grancypher/host/browser_data.h"
#include "grancypher/host/cef_host.h"
#include "grancypher/host/environment_report_host.h"
#include "grancypher/host/network_diagnostics.h"
#include <memory>
#include "grancypher/host/key_capture.h"
#include "grancypher/host/managed_cache.h"
#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/nav_rail.h"
#include "grancypher/host/shell_dialog.h"
#include "grancypher/host/accent_color_dialog.h"
#include "grancypher/host/accent_swatch.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"
#include "grancypher/host/ui_localization.h"

#include "grancypher/host/host_log.h"
#include "grancypher/host/gpu_adapters.h"

namespace grancypher {
namespace {

// Use logical pixels consistently. Qt already applies the screen's DPI scale.
// Shortcut bookmark targets occupy a second line instead of widening the dialog.
constexpr int kDialogWidth = 840;
constexpr int kDialogHeight = 660;
// 日文「ユーザースクリプト」比中文长，124 会被省略号截断。
constexpr int kNavWidth = 172;
constexpr int kDialogMinWidth = 640;
constexpr int kDialogMinHeight = 420;
constexpr int kLabelPixelSize = 13;
constexpr int kHintPixelSize = 12;
constexpr int kSectionPixelSize = 15;
constexpr int kProfileRowHeight = 56;

// The visual order runs from bottom (left) to top (right).
// Keep three permanent slots: dragging only rotates their contents. Native list
// drag-and-drop can hide/remove source rows, which is inappropriate for these
// three fixed sections.
class SidebarOrderList : public QListWidget {
 public:
  explicit SidebarOrderList(QWidget* parent) : QListWidget(parent) {
    setObjectName(QStringLiteral("sidebarSectionOrder"));
    setLayoutDirection(Qt::LeftToRight);
    setFlow(QListView::LeftToRight);
    setWrapping(false);
    setDragDropMode(QAbstractItemView::NoDragDrop);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFrameShape(QFrame::NoFrame);
    setFixedHeight(62);
    setCursor(Qt::OpenHandCursor);
    ApplyTheme();
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [this] { ApplyTheme(); });
    ui::AttachAccentChangedHook(this, [this] { ApplyTheme(); });
  }

  void ApplyTheme() {
    // The application palette can retain the previous mode. Resolve every
    // item state from Ela, including inactive selection while using a combo.
    setStyleSheet(QStringLiteral(
        "QListWidget { background: transparent; outline: none; color: %1; }"
        "QListWidget::item { margin: 3px; border: 1px solid %2;"
        " border-radius: 8px; background: %3; color: %1; }"
        "QListWidget::item:hover { background: %4; }"
        "QListWidget::item:selected { border: 2px solid %5; color: %1; }")
        .arg(ui::Role(ElaThemeType::BasicText).name(),
             ui::Role(ElaThemeType::BasicBaseLine).name(),
             ui::Role(ElaThemeType::BasicBase).name(),
             ui::Role(ElaThemeType::BasicHover).name(),
             ui::Role(ElaThemeType::PrimaryNormal).name()));
    viewport()->update();
  }

  std::function<void()> order_changed;

 protected:
  void mousePressEvent(QMouseEvent* event) override {
    QListWidget::mousePressEvent(event);
    if (event->button() == Qt::LeftButton) {
      pressed_ = itemAt(event->position().toPoint()) != nullptr;
      press_position_ = event->position().toPoint();
    }
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (!pressed_ || !(event->buttons() & Qt::LeftButton)) {
      QListWidget::mouseMoveEvent(event);
      return;
    }
    if (!dragging_ && (event->position().toPoint() - press_position_).manhattanLength()
                         < QApplication::startDragDistance()) return;
    dragging_ = true;
    setCursor(Qt::ClosedHandCursor);
    if (viewport()->rect().contains(event->position().toPoint())) {
      MoveCurrent(std::clamp(static_cast<int>(event->position().x()) /
          std::max(1, gridSize().width()), 0, count() - 1));
    }
    event->accept();
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      pressed_ = false;
      dragging_ = false;
      setCursor(Qt::OpenHandCursor);
    }
    QListWidget::mouseReleaseEvent(event);
  }

  void resizeEvent(QResizeEvent* event) override {
    QListWidget::resizeEvent(event);
    setGridSize(QSize(std::max(1, viewport()->width() / 3), 60));
    for (int i = 0; i < count(); ++i)
      item(i)->setSizeHint(gridSize());
  }

  void keyPressEvent(QKeyEvent* event) override {
    if (event->modifiers() == Qt::AltModifier &&
        (event->key() == Qt::Key_Left || event->key() == Qt::Key_Right)) {
      MoveCurrent(std::clamp(currentRow() +
          (event->key() == Qt::Key_Left ? -1 : 1), 0, count() - 1));
      event->accept();
      return;
    }
    QListWidget::keyPressEvent(event);
  }

 private:
  void MoveCurrent(int destination) {
    if (currentRow() < 0 || currentRow() == destination) return;
    const int source = currentRow();
    const QString text = item(source)->text();
    const QVariant section = item(source)->data(Qt::UserRole);
    const int step = destination > source ? 1 : -1;
    for (int i = source; i != destination; i += step) {
      item(i)->setText(item(i + step)->text());
      item(i)->setData(Qt::UserRole, item(i + step)->data(Qt::UserRole));
    }
    item(destination)->setText(text);
    item(destination)->setData(Qt::UserRole, section);
    setCurrentRow(destination);
    if (order_changed) order_changed();
  }

  QPoint press_position_;
  bool pressed_ = false;
  bool dragging_ = false;
};

// 缓存容量按 1024 进位显示，和资源管理器一致。
QString FormatByteSize(std::uint64_t bytes) {
  constexpr double kKiB = 1024.0;
  const double value = static_cast<double>(bytes);
  if (bytes >= 1024ull * 1024 * 1024) {
    return QString::number(value / (kKiB * kKiB * kKiB), 'f', 2) +
           QStringLiteral(" GB");
  }
  if (bytes >= 1024ull * 1024) {
    return QString::number(value / (kKiB * kKiB), 'f', 1) +
           QStringLiteral(" MB");
  }
  if (bytes >= 1024ull) {
    return QString::number(value / kKiB, 'f', 1) + QStringLiteral(" KB");
  }
  return QString::number(bytes) + QStringLiteral(" B");
}

// 长路径在窄卡片里要能在分隔符处换行，否则会把「Default」拆成「Defaul / t」。
// 零宽空格只影响排版，复制出来也看不见。
QString WrapFriendlyPath(const QString& path) {
  QString out = path;
  out.replace(QLatin1Char('\\'), QStringLiteral("\\\u200B"));
  out.replace(QLatin1Char('/'), QStringLiteral("/\u200B"));
  return out;
}

class SettingsScrollArea : public ElaScrollArea {
 public:
  explicit SettingsScrollArea(QWidget* parent)
      : ElaScrollArea(parent), wheel_scroll_(verticalScrollBar(), "value") {
    wheel_scroll_.setDuration(140);
    wheel_scroll_.setEasingCurve(QEasingCurve::OutCubic);
    auto* bar = verticalScrollBar();
    connect(bar, &QScrollBar::sliderPressed, &wheel_scroll_, &QPropertyAnimation::stop);
    connect(bar, &QScrollBar::actionTriggered, &wheel_scroll_, &QPropertyAnimation::stop);
    connect(bar, &QScrollBar::rangeChanged, &wheel_scroll_, &QPropertyAnimation::stop);
    bar->installEventFilter(this);
  }

 protected:
  void wheelEvent(QWheelEvent* event) override {
    if (!ScrollVertically(event)) ElaScrollArea::wheelEvent(event);
  }

  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == verticalScrollBar() && event->type() == QEvent::Wheel &&
        ScrollVertically(static_cast<QWheelEvent*>(event))) {
      return true;
    }
    return ElaScrollArea::eventFilter(watched, event);
  }

 private:
  bool ScrollVertically(QWheelEvent* event) {
    auto* bar = verticalScrollBar();
    const int pixels = event->pixelDelta().y();
    const int angle = event->angleDelta().y();
    if ((pixels == 0 && angle == 0) ||
        event->modifiers().testFlag(Qt::ShiftModifier) ||
        event->modifiers().testFlag(Qt::ControlModifier)) {
      wheel_scroll_.stop();
      return false;
    }
    if (pixels != 0) {
      wheel_scroll_.stop();
      bar->setValue(bar->value() - pixels);
    } else {
      const int distance = qRound(angle / 120.0 * QApplication::wheelScrollLines() *
                                 bar->singleStep());
      int origin = bar->value();
      if (wheel_scroll_.state() == QAbstractAnimation::Running) {
        const int pending = wheel_scroll_.endValue().toInt();
        if ((pending - origin) * static_cast<double>(distance) < 0) origin = pending;
      }
      const int target = std::clamp(origin - distance, bar->minimum(), bar->maximum());
      wheel_scroll_.stop();
      if (target != bar->value()) {
        wheel_scroll_.setStartValue(bar->value());
        wheel_scroll_.setEndValue(target);
        wheel_scroll_.start();
      }
    }
    event->accept();
    return true;
  }

  QPropertyAnimation wheel_scroll_;
};

// Settings cards use a gradient and outline. Avoid a graphics effect on the
// whole subtree: scrolling would repaint its controls into a blurred pixmap.
class SettingsCard : public QWidget {
 public:
  explicit SettingsCard(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground, false);
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [this](ElaThemeType::ThemeMode) { update(); });
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    ui::PaintCard(painter, QRectF(rect()).adjusted(1, 1, -1, -2), 10, this);
  }
};

// 分节标题前的小竖条。整屏都是灰字时，它是最省地方的层级线索。
class SectionMarker : public QWidget {
 public:
  explicit SectionMarker(QWidget* parent) : QWidget(parent) {
    setFixedSize(3, 14);
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [this](ElaThemeType::ThemeMode) { update(); });
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor color = ui::Role(ElaThemeType::PrimaryNormal);
    color.setAlpha(ui::Dark() ? 230 : 200);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(QRectF(rect()), 1.5, 1.5);
  }
};

// 左侧导航的绘制。QSS 只能铺一块纯色，做不出「选中 + 左侧强调条 +
// 悬停」这种三层状态，所以交给代理画。
class NavItemDelegate : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;

  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    const bool selected = option.state & QStyle::State_Selected;
    const bool hovered = option.state & QStyle::State_MouseOver;
    const bool focused = (option.state & QStyle::State_HasFocus) && option.widget &&
        option.widget->window()->testAttribute(Qt::WA_KeyboardFocusChange);
    QRectF box = QRectF(option.rect).adjusted(5, 2, -5, -2);

    if (selected || hovered) {
      QColor accent = ui::Role(ElaThemeType::PrimaryNormal);
      accent.setAlpha(selected ? (ui::Dark() ? 78 : 58) : (ui::Dark() ? 40 : 30));
      ElaPaintSoftHighlight(*painter, box, accent);
    }

    if (selected) {
      const QColor accent = ui::Role(ElaThemeType::PrimaryNormal);
      painter->setPen(Qt::NoPen);
      painter->setBrush(accent);
      painter->drawRoundedRect(
          QRectF(box.left() + 2, box.center().y() - 7, 3, 14), 1.5, 1.5);
    }

    if (focused) {
      painter->setPen(QPen(ui::Role(ElaThemeType::PrimaryNormal), 2));
      painter->setBrush(Qt::NoBrush);
      painter->drawRoundedRect(box.adjusted(1, 1, -1, -1), 7, 7);
    }

    QFont font = option.font;
    font.setPixelSize(kLabelPixelSize);
    font.setWeight(selected ? QFont::DemiBold : QFont::Normal);
    painter->setFont(font);
    painter->setPen(selected ? ui::Role(ElaThemeType::BasicText)
                             : ui::Role(ElaThemeType::BasicDetailsText));
    painter->drawText(box.adjusted(17, 0, -8, 0),
                      Qt::AlignVCenter | Qt::AlignLeft,
                      index.data(Qt::DisplayRole).toString());
    painter->restore();
  }
};

// 卡片内的行分隔线。1px，颜色跟主题走。
class SettingsHairLine : public QWidget {
 public:
  explicit SettingsHairLine(QWidget* parent) : QWidget(parent) {
    setFixedHeight(1);
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [this](ElaThemeType::ThemeMode) { update(); });
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    QColor line =
        ElaThemeColor(eTheme->getThemeMode(), BasicBaseLine);
    // 原色太重，压到三成左右才是「分隔」而不是「边框」。
    line.setAlpha(ui::Dark() ? 90 : 70);
    painter.fillRect(rect(), line);
  }
};

// 强调色色板。ElaPushButton 的 Skybound 绘制会盖掉样式表里的 background，
// 直接给按钮设 background 只能得到一个白圆——所以这种小色块自己画。
// 一页 = 一个可滚动容器。所有设置行按顺序塞进它的 QVBoxLayout。
struct PageParts {
  QWidget* page = nullptr;
  QVBoxLayout* column = nullptr;
};

PageParts MakePage(QWidget* parent) {
  PageParts parts;
  parts.page = new QWidget(parent);
  parts.page->setAttribute(Qt::WA_TranslucentBackground, true);
  parts.column = new QVBoxLayout(parts.page);
  // 上边距只留 12：标题栏下面那块空白正是用户说的「意味不明的留白」。
  parts.column->setContentsMargins(22, 12, 22, 20);
  parts.column->setSpacing(0);
  return parts;
}

// 配置页 / 扩展页 / 脚本页的列表。Ela 没有现成的「带边框列表卡片」，
// 这里用样式表补齐：透明底 + 细边框 + 圆角，行高统一 34。
//
// 悬停 / 选中的底色从当前强调色派生：以前写死 rgba(136,174,224)，换成
// 绿色强调色时列表还是蓝的，一眼就能看出没跟着主题走。
QString Tint(const QColor& color, int alpha) {
  QColor mixed = color;
  mixed.setAlpha(alpha);
  return mixed.name(QColor::HexArgb);
}

QString SafeShortcutProfileName(const QString& name) {
  QString safe = name.trimmed();
  static const QString invalid = QStringLiteral("<>:\"/\\|?*");
  for (QChar& ch : safe) {
    if (ch.unicode() < 0x20 || invalid.contains(ch)) {
      ch = QLatin1Char('_');
    }
  }
  while (safe.endsWith(QLatin1Char('.')) || safe.endsWith(QLatin1Char(' '))) {
    safe.chop(1);
  }
  return safe.isEmpty() ? QStringLiteral("配置") : safe;
}

bool CreateDesktopProfileShortcut(const QString& profile_name,
                                  const std::string& identity,
                                  QString* link_path, QString* error) {
  if (link_path != nullptr) link_path->clear();
  if (error != nullptr) error->clear();
  const auto fail = [error](const QString& message) {
    if (error != nullptr) *error = message;
    return false;
  };
  const auto hex = [](HRESULT code) {
    return QStringLiteral("0x%1")
        .arg(static_cast<quint32>(code), 8, 16, QLatin1Char('0'));
  };
  const QString desktop =
      QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
  if (desktop.isEmpty()) {
    return fail(QString::fromUtf8("找不到当前用户的桌面目录。"));
  }
  if (!QDir().mkpath(desktop)) {
    return fail(QString::fromUtf8("无法访问桌面目录：\n%1")
                    .arg(QDir::toNativeSeparators(desktop)));
  }
  const QString path = QDir(desktop).filePath(
      QStringLiteral("Grancypher - %1.lnk")
          .arg(SafeShortcutProfileName(profile_name)));
  const std::wstring path_w = path.toStdWString();
  const std::wstring exe =
      QDir::toNativeSeparators(QCoreApplication::applicationFilePath())
          .toStdWString();
  const std::wstring workdir =
      QDir::toNativeSeparators(QCoreApplication::applicationDirPath())
          .toStdWString();
  const std::wstring args =
      QStringLiteral("--profile \"%1\" --new-window")
          .arg(QString::fromStdString(identity))
          .toStdWString();
  const std::wstring description =
      QStringLiteral("Grancypher - %1").arg(profile_name).toStdWString();

  const HRESULT init = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  if (FAILED(init) && init != RPC_E_CHANGED_MODE) {
    return fail(QString::fromUtf8("无法初始化桌面快捷方式组件（%1）。")
                    .arg(hex(init)));
  }
  const bool should_uninitialize = SUCCEEDED(init);
  IShellLinkW* shell_link = nullptr;
  HRESULT hr = ::CoCreateInstance(
      CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
      reinterpret_cast<void**>(&shell_link));
  if (FAILED(hr) || shell_link == nullptr) {
    if (should_uninitialize) ::CoUninitialize();
    return fail(QString::fromUtf8("无法创建桌面快捷方式组件（%1）。")
                    .arg(hex(hr)));
  }
  shell_link->SetPath(exe.c_str());
  shell_link->SetArguments(args.c_str());
  shell_link->SetWorkingDirectory(workdir.c_str());
  shell_link->SetDescription(description.c_str());
  shell_link->SetIconLocation(exe.c_str(), 0);
  IPersistFile* persist = nullptr;
  hr = shell_link->QueryInterface(IID_IPersistFile,
                                  reinterpret_cast<void**>(&persist));
  if (SUCCEEDED(hr) && persist != nullptr) {
    hr = persist->Save(path_w.c_str(), TRUE);
    persist->Release();
  }
  shell_link->Release();
  if (should_uninitialize) ::CoUninitialize();
  if (FAILED(hr)) {
    return fail(QString::fromUtf8("写入桌面快捷方式失败（%1）。\n%2")
                    .arg(hex(hr), QDir::toNativeSeparators(path)));
  }
  if (link_path != nullptr) *link_path = path;
  return true;
}

// Profiles keep row focus separate from the explicit batch-delete checkboxes.
class ProfileRowDelegate : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return QSize(0, kProfileRowHeight); }
  void paint(QPainter* painter, const QStyleOptionViewItem& option,
             const QModelIndex&) const override {
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);
    QColor fill = ui::Role(ElaThemeType::PrimaryNormal);
    const bool selected = option.state & QStyle::State_Selected;
    fill.setAlpha(selected ? (ui::Dark() ? 48 : 30) : 0);
    if (!selected && (option.state & QStyle::State_MouseOver)) fill.setAlpha(16);
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    ElaPaintSoftHighlight(*painter, QRectF(option.rect).adjusted(3, 2, -3, -2), fill);
    painter->restore();
  }
};

class ProfileElidedText : public QLabel {
 public:
  ProfileElidedText(const QString& text, bool title, QWidget* parent)
      : QLabel(parent), full_(text), title_(title) {
    setProperty("_grancypher_i18n_skip", true);
    setToolTip(text);
    setAccessibleName(text);
    setSizePolicy(title ? QSizePolicy::Preferred : QSizePolicy::Ignored,
                  QSizePolicy::Preferred);
    setMinimumWidth(0);
    setAttribute(Qt::WA_TransparentForMouseEvents);
    QFont face = font();
    face.setPixelSize(title ? 14 : 11);
    face.setBold(title);
    setFont(face);
    QColor ink = ui::Role(ElaThemeType::BasicText);
    if (!title) ink.setAlpha(160);
    setStyleSheet(QStringLiteral("QLabel{color:%1;background:transparent;}").arg(ink.name(QColor::HexArgb)));
    if (title) setText(full_);
  }
  QSize sizeHint() const override {
    if (!title_) return QLabel::sizeHint();
    return QSize(fontMetrics().horizontalAdvance(full_) + 4,
                 QLabel::sizeHint().height());
  }
  QSize minimumSizeHint() const override {
    if (!title_) return QLabel::minimumSizeHint();
    return QSize(fontMetrics().horizontalAdvance(QStringLiteral("…")) + 4,
                 QLabel::sizeHint().height());
  }
 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLabel::resizeEvent(event);
    const QString elided =
        fontMetrics().elidedText(full_, Qt::ElideMiddle, width());
    if (text() != elided) setText(elided);
  }
 private:
  QString full_;
  bool title_ = false;
};

ElaCheckBox* ProfileDeleteCheck(QListWidget* list, QListWidgetItem* item) {
  QWidget* row = list->itemWidget(item);
  return row ? row->findChild<ElaCheckBox*>(QStringLiteral("profile-delete-check")) : nullptr;
}

// 左侧导航：只留贴页面的那条细分隔线，其余交给 NavItemDelegate 画。
QString NavStyle() {
  QColor line = ui::Role(ElaThemeType::BasicBorder);
  line.setAlpha(ui::Dark() ? 70 : 46);
  return QString(
             "QListWidget{background:transparent;border:none;"
             "border-right:1px solid %1;"
             "padding:14px 6px 14px 8px;}"
             "QListWidget::item{height:34px;margin:1px 0;}"
             "QListWidget::item:selected{background:transparent;}")
      .arg(line.name(QColor::HexArgb));
}

// 快捷键动作选项。code 是写进 settings.json 的字符串，label 只是界面文案。
// 顺序与旧版 SettingsWindow.xaml.cs 的 RefreshShortcutBindingRows 一致。
struct ShortcutActionOption {
  std::string code;
  const char* label;
};

const std::vector<ShortcutActionOption>& ShortcutActionOptions() {
  static const std::vector<ShortcutActionOption> options = {
      {shortcut_actions::kBack, "后退"},
      {shortcut_actions::kForward, "前进"},
      {shortcut_actions::kReload, "刷新"},
      {shortcut_actions::kHome, "主页"},
      {shortcut_actions::kQuickAccess, "速达键"},
      {shortcut_actions::kIncreaseOpacity, "增加透明度（10%）"},
      {shortcut_actions::kDecreaseOpacity, "降低透明度（10%）"},
      {shortcut_actions::kToggleTransparency, "切换透明 / 不透明"},
      {shortcut_actions::kBossKey, "老板键（全局）"},
      {shortcut_actions::kBookmark, "打开书签"},
  };
  return options;
}

}  // namespace

SettingsDialog::SettingsDialog(AppSettings* settings,
                               BookmarkStore* store,
                               ProfileManager* profiles,
                               std::string profile_name,
                               ApplyCallback apply_callback,
                               QWidget* parent,
                               bool profiles_only)
    : ElaDialog(parent),
      settings_(settings),
      store_(store),
      profiles_(profiles),
      profile_name_(std::move(profile_name)),
      apply_callback_(std::move(apply_callback)) {
  // 取消基线必须在任何页面构建之前拍：快捷键页一旦建出来就会把旧标量
  // 折叠成列表，晚拍会把这份「构造副作用」也当成用户改动。
  profiles_only_ = profiles_only;
  original_settings_ = *settings_;
  if (store_ != nullptr) {
    original_bookmarks_ = store_->bookmarks();
  }
  setWindowTitle(QString::fromUtf8(profiles_only_ ? "用户配置管理" : "设置"));
  // 标题栏不要图钉：置顶跟着主窗口走，这里没有独立开关。
  setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                       ElaAppBarType::MaximizeButtonHint |
                       ElaAppBarType::CloseButtonHint);
  // 构造时主窗口已经是置顶（或不是），先按 Qt 标志建出同样的窗口；
  // 之后主窗口切置顶走 SetAlwaysOnTop() 改 z-order，不重建句柄。
  setWindowFlag(Qt::WindowStaysOnTopHint, settings_->window_always_on_top);
  setIsFixedSize(false);
  setAppBarHeight(30);
  setMinimumSize(kDialogMinWidth, kDialogMinHeight);
  resize(profiles_only_ ? 760 : kDialogWidth,
         profiles_only_ ? 480 : kDialogHeight);
  // 和主窗口同一套窗口表面：自绘标题栏、同一倍率圆角、同一模式的原生材质。
  setProperty("GrancypherCustomFrame", true);
  setProperty("GrancypherShellWindow", true);
  grancypher::EnsureShellBackdrop(this);
  // A5：设置窗口自己也跟主窗口同一个透明度，并登记进同步表——窗口开着时
  // 用快捷键改透明度，这扇窗也一起变。
  grancypher::TrackWindowOpacity(this);
  grancypher::ApplyWindowOpacity(this, settings_->window_opacity);
  // 强调色换了以后列表的 QSS 缓存要重算。
  ui::AttachAccentChangedHook(this, [this] { ApplyListStyles(); });
  AttachShellSurfaceChangedHook(this, [this] {
    if (auto* card = findChild<QFrame*>(QStringLiteral("ProfileListCard"))) {
      QColor fill = ui::Role(ElaThemeType::BasicBase);
      if (ui::MaterialActive(this)) fill.setAlpha(ui::LayerAlpha(ui::SurfaceLayer::kCard));
      card->setStyleSheet(QStringLiteral("QFrame#ProfileListCard{background:%1;border:1px solid %2;border-radius:10px;}")
          .arg(fill.name(QColor::HexArgb), Tint(ui::Role(ElaThemeType::BasicBorder), 130)));
    }
  });
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { ApplyListStyles(); });

  // ElaDialog 已经按 AppBar 高度给窗口让出了顶部空间（setContentsMargins
  // 在 ElaAppBar 里做过）。这里再写 30 会叠成 60，标题栏下面白白多一条
  // 空带——上一版就是这么来的。布局只负责左右和底部。
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // 导航 + 页面在上一行，取消/应用/确定固定在底部。页面比窗口高时只有
  // 中间的滚动区伸缩，按钮栏不会被挤出可视区域。
  auto* body = new QHBoxLayout();
  body->setContentsMargins(0, 0, 0, 0);
  body->setSpacing(0);
  root->addLayout(body, 1);

  // ---- 左侧导航 ----
  nav_ = new QListWidget(this);
  // 导航项是固定文案，允许本地化；书签/配置/脚本列表没有这个标记。
  nav_->setProperty("_grancypher_i18n_static", true);
  nav_->setFixedWidth(kNavWidth);
  nav_->setFrameShape(QFrame::NoFrame);
  nav_->setFocusPolicy(Qt::StrongFocus);
  nav_->setTabKeyNavigation(false);
  nav_->setMouseTracking(true);
  nav_->setAttribute(Qt::WA_Hover, true);
  nav_->setCursor(Qt::PointingHandCursor);
  nav_->setItemDelegate(new NavItemDelegate(nav_));
  nav_->setStyleSheet(NavStyle());
  body->addWidget(nav_);

  pages_ = new QStackedWidget(this);
  pages_->setAttribute(Qt::WA_TranslucentBackground, true);
  pages_->setStyleSheet("QStackedWidget{background:transparent;}");
  body->addWidget(pages_, 1);

  // ---- 各页 ----
  // 顺序与导航列表一一对应，加页时两处一起改。
  struct PageSpec {
    QString title;
    void (SettingsDialog::*build)(QVBoxLayout*);
  };
  const PageSpec specs[] = {
      {QString::fromUtf8("常规"), &SettingsDialog::BuildGeneralPage},
      {QString::fromUtf8("游戏"), &SettingsDialog::BuildGamePage},
      {QString::fromUtf8("太郎"), &SettingsDialog::BuildTarouPage},
      {QString::fromUtf8("外观"), &SettingsDialog::BuildAppearancePage},
      {QString::fromUtf8("网络"), &SettingsDialog::BuildNetworkPage},
      {QString::fromUtf8("性能"), &SettingsDialog::BuildPerformancePage},
      {QString::fromUtf8("快捷键"), &SettingsDialog::BuildShortcutPage},
      {QString::fromUtf8("配置"), &SettingsDialog::BuildProfilePage},
      {QString::fromUtf8("书签"), &SettingsDialog::BuildBookmarkPage},
      {QString::fromUtf8("数据"), &SettingsDialog::BuildDataPage},
      {QString::fromUtf8("诊断"), &SettingsDialog::BuildDiagnosticsPage},
  };

  for (const PageSpec& spec : specs) {
    if (profiles_only_ != (spec.build == &SettingsDialog::BuildProfilePage)) continue;
    PageParts parts = MakePage(pages_);
    // 只搭壳：真正的 Build 留到第一次切到这一页（EnsurePageBuilt）。
    page_builders_.push_back(spec.build);
    page_columns_.push_back(parts.column);
    page_built_.push_back(false);

    // 外层再套一层滚动区：设置项比对话框高的时候要能滚。
    auto* scroll = new SettingsScrollArea(pages_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(parts.page);
    ui::MakeScrollTransparent(scroll);
    pages_->addWidget(scroll);
    nav_->addItem(spec.title);
  }

  // 切页时才构建。currentRowChanged 在 setCurrentRow 值没变时不发信号，
  // 所以 ShowPage 里还会显式调一次 EnsurePageBuilt。
  QObject::connect(nav_, &QListWidget::currentRowChanged, this,
                   [this](int row) {
                     EnsurePageBuilt(row);
                     pages_->setCurrentIndex(row);
                   });
  // 显式选第一页。addItem 过程中 QListWidget 可能把 currentRow 带到最后一项，
  // 只靠 setCurrentRow(0) 不一定会触发信号（值没变就不发），页面会停在末页。
  // 第一页的内容也要显式建：信号可能根本不会来。
  EnsurePageBuilt(0);
  nav_->setCurrentRow(0);
  pages_->setCurrentIndex(0);

  // 取消 / 应用 / 确定固定在底部：页面再长也只滚中间，按钮永远可见。
  if (profiles_only_) {
    nav_->hide();
    auto* close = new ElaPushButton(QString::fromUtf8("关闭"), this);
    auto* footer = new QHBoxLayout;
    footer->setContentsMargins(16, 8, 16, 12);
    footer->addStretch();
    footer->addWidget(close);
    root->addLayout(footer);
    QObject::connect(close, &QAbstractButton::clicked, this, &QDialog::accept);
  } else {
    BuildFooter();
  }

  // 排查用：哪些控件挂着和应用调色板不一致的本地调色板。Qt 画 ClearType 文字时
  // 的混色底色取自控件自己的调色板，它和应用调色板一错开，字就只剩一圈边（下拉
  // 框空心字那次量到的就是这件事）。按「类名 + 三个角色」归组，一次看全。
  // GRANCYPHER_DUMP_PALETTE=1 才打。
  if (qEnvironmentVariableIsSet("GRANCYPHER_DUMP_PALETTE")) {
    // 页面是懒建的，只切外观页就只有一页的控件在场上；全建出来才能一次看全。
    for (int i = 0; i < static_cast<int>(page_builders_.size()); ++i) {
      EnsurePageBuilt(i);
    }
    auto dump = [this](const QString& when) {
      const QPalette app = qApp->palette();
      std::map<std::string, int> groups;
      int local = 0;
      for (QWidget* top : QApplication::topLevelWidgets()) {
        QList<QWidget*> widgets;
        widgets << top;
        widgets.append(top->findChildren<QWidget*>());
        for (QWidget* widget : widgets) {
          if (!widget->testAttribute(Qt::WA_SetPalette)) {
            continue;  // 没有本地调色板，跟着应用调色板走，天然不会过期
          }
          ++local;
          const QPalette p = widget->palette();
          if (p.color(QPalette::Window) == app.color(QPalette::Window) &&
              p.color(QPalette::Base) == app.color(QPalette::Base) &&
              p.color(QPalette::Text) == app.color(QPalette::Text)) {
            continue;
          }
          const std::string key =
              std::string(widget->metaObject()->className()) +
              " W=" + p.color(QPalette::Window).name(QColor::HexArgb).toStdString() +
              " B=" + p.color(QPalette::Base).name(QColor::HexArgb).toStdString() +
              " T=" + p.color(QPalette::Text).name(QColor::HexArgb).toStdString();
          ++groups[key];
        }
      }
      LogApp("[palette] " + when.toStdString() + " local=" +
             std::to_string(local) + " stale=" +
             std::to_string(groups.size()) + " app W=" +
             app.color(QPalette::Window).name(QColor::HexArgb).toStdString() +
             " B=" + app.color(QPalette::Base).name(QColor::HexArgb).toStdString() +
             " T=" + app.color(QPalette::Text).name(QColor::HexArgb).toStdString());
      for (const auto& [key, count] : groups) {
        LogApp("[palette] " + when.toStdString() + " stale " + key +
               " x" + std::to_string(count));
      }
    };
    QTimer::singleShot(900, this, [dump] { dump("open"); });
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [dump](ElaThemeType::ThemeMode mode) {
                       const QString when =
                           mode == ElaThemeType::Dark ? "to-dark" : "to-light";
                       QTimer::singleShot(1200, qApp,
                                          [dump, when] { dump(when); });
                     });
  }

  // 排查用：把所有页面都建出来，把控件上的文案打进日志，供翻译覆盖度核对。
  if (qEnvironmentVariableIsSet("GRANCYPHER_DUMP_UI_TEXTS")) {
    for (int i = 0; i < static_cast<int>(page_builders_.size()); ++i) {
      EnsurePageBuilt(i);
    }
    QTimer::singleShot(900, this, [this] {
      QStringList out;
      for (QLabel* label : findChildren<QLabel*>()) {
        if (!label->text().isEmpty()) {
          out << "label\t" + label->text();
        }
      }
      for (QAbstractButton* button : findChildren<QAbstractButton*>()) {
        if (!button->text().isEmpty()) {
          out << "button\t" + button->text();
        }
      }
      for (QComboBox* combo : findChildren<QComboBox*>()) {
        for (int i = 0; i < combo->count(); ++i) {
          out << "combo\t" + combo->itemText(i);
        }
      }
      for (int i = 0; i < nav_->count(); ++i) {
        out << "nav\t" + nav_->item(i)->text();
      }
      out.removeDuplicates();
      LogApp("[ui-text] 共 " + std::to_string(out.size()) + " 条");
      for (const QString& text : out) {
        LogApp("[ui-text] " + text.toStdString());
      }
    });
  }
}

SettingsDialog::~SettingsDialog() = default;

void SettingsDialog::BuildFooter() {
  footer_ = new QWidget(this);
  footer_->setObjectName(QStringLiteral("settingsFooter"));
  auto* row = new QHBoxLayout(footer_);
  row->setContentsMargins(18, 10, 18, 12);
  row->setSpacing(8);

  // 状态文字占满左侧，保存失败 / 需要重启这类结果留在窗口里，不用弹窗。
  footer_status_ = new ElaText(QString(), kHintPixelSize, footer_);
  footer_status_->setTextStyle(ElaTextType::Caption);
  footer_status_->setIsWrapAnywhere(true);
  row->addWidget(footer_status_, 1);

  auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), footer_);
  auto* apply = new ElaPushButton(QString::fromUtf8("应用"), footer_);
  auto* ok = new ElaPushButton(QString::fromUtf8("确定"), footer_);
  for (ElaPushButton* button : {cancel, apply, ok}) {
    button->setMinimumWidth(84);
    button->setProperty("_grancypher_i18n_autosize", true);
  }
  ok->setProperty("skyboundPrimary", true);
  ok->setDefault(true);
  row->addWidget(cancel);
  row->addWidget(apply);
  row->addWidget(ok);

  // 固定高度：页面滚动区再长也只吃中间，按钮栏不会被压扁。
  footer_->setFixedHeight(footer_->sizeHint().height());
  if (auto* root = qobject_cast<QVBoxLayout*>(layout())) {
    root->addWidget(footer_);
  }

  QObject::connect(cancel, &QAbstractButton::clicked, this, &QDialog::reject);
  QObject::connect(apply, &QAbstractButton::clicked, this,
                   [this] { CommitPending(/*close_after=*/false); });
  QObject::connect(ok, &QAbstractButton::clicked, this,
                   [this] { CommitPending(/*close_after=*/true); });
}

bool SettingsDialog::CommitPending(bool close_after) {
  if (!changed_ && !bookmarks_changed_) {
    if (close_after) {
      accept();
    } else if (footer_status_ != nullptr) {
      footer_status_->setText(QString::fromUtf8("没有需要应用的改动。"));
    }
    return true;
  }

  // 快捷键统一按列表落盘：旧标量字段折叠后清空，避免删光列表后下次
  // 启动又从标量里「复活」。
  if (changed_) {
    MigrateLegacyShortcutBindings(settings_);
  }

  std::string error;
  if (apply_callback_ &&
      !apply_callback_(changed_, bookmarks_changed_, &error)) {
    if (footer_status_ != nullptr) {
      footer_status_->setText(QString::fromUtf8("保存失败：") +
                              QString::fromStdString(error));
    }
    return false;
  }

  if (changed_) {
    applied_restart_required_ = applied_restart_required_ || restart_required_;
    restart_required_ = false;
  }
  // 下一次「取消」要回到这次应用之后的状态，而不是最初打开窗口时。
  original_settings_ = *settings_;
  if (store_ != nullptr) {
    original_bookmarks_ = store_->bookmarks();
  }
  changed_ = false;
  bookmarks_changed_ = false;
  if (footer_status_ != nullptr) {
    footer_status_->setText(
        applied_restart_required_
            ? QString::fromUtf8("设置已应用；部分更改将在重启程序后生效。")
            : QString::fromUtf8("设置已应用。"));
  }
  if (close_after) {
    accept();
  }
  return true;
}

void SettingsDialog::RestoreOriginalState() {
  const bool settings_changed = changed_;
  const bool bookmarks_changed = bookmarks_changed_;
  if (settings_changed) {
    *settings_ = original_settings_;
  }
  if (bookmarks_changed) {
    if (store_ != nullptr) {
      store_->Reset(original_bookmarks_);
    }
    settings_->bookmarks = original_bookmarks_;
  }
  changed_ = false;
  bookmarks_changed_ = false;
  restart_required_ = false;

  // 取消时恢复即时预览的强调色及其他当场生效的设置。
  if (!settings_changed) {
    return;
  }
  ui::ApplyAccentColor(QString::fromStdString(settings_->accent_color));
  grancypher::SetUiLanguage(settings_->language);
  grancypher::SetGameAudioMuted(settings_->mute_game_windows);
  grancypher::SetScrollbarsHidden(settings_->hide_page_scrollbars);
  grancypher::SetRuntimeLogEnabled(settings_->runtime_log_enabled);
}

void SettingsDialog::reject() {
  RestoreOriginalState();
  QDialog::reject();
}

void SettingsDialog::SetAlwaysOnTop(bool enabled) {
  if (isVisible() &&
      ((::GetWindowLongPtrW(reinterpret_cast<HWND>(winId()), GWL_EXSTYLE) & WS_EX_TOPMOST) != 0) != enabled) {
    ::SetWindowPos(reinterpret_cast<HWND>(winId()),
                   enabled ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
  // 竖栏图钉改的是 settings_->window_always_on_top；这里同步取消基线，
  // 免得之后点「取消」把这次外部切换当成未应用的改动回滚掉。
  original_settings_.window_always_on_top = enabled;
}

void SettingsDialog::showEvent(QShowEvent* event) {
  ElaDialog::showEvent(event);
  // 使用父窗口所在屏幕的逻辑尺寸，扣除任务栏和少量边距。
  QScreen* target_screen = parentWidget() ? parentWidget()->screen() : screen();
  if (target_screen == nullptr) {
    return;
  }
  const QRect available = target_screen->availableGeometry();
  const int inset = std::min(16, std::min(available.width(), available.height()) / 10);
  const QRect bounds = available.adjusted(inset, inset, -inset, -inset);
  // 地板是 kDialogMinWidth，但建过页面之后不能低于页面自己量出来的下限。
  setMinimumSize(QSize(std::max(kDialogMinWidth, content_min_width_),
                       kDialogMinHeight)
                     .boundedTo(bounds.size()));
  resize(size().boundedTo(bounds.size()));
  move(std::clamp(x(), bounds.left(),
                  std::max(bounds.left(), bounds.right() - width() + 1)),
       std::clamp(y(), bounds.top(),
                  std::max(bounds.top(), bounds.bottom() - height() + 1)));

  // 调试：把设置窗口里的可见控件打成「窗口内绝对坐标 + 文案」，供无鼠标
  // 环境的自动化脚本定位。（主窗口那份 GRANCYPHER_DUMP_WIDGETS 看的是
  // 主窗口，管不到这个独立的顶层对话框。）
  if (qEnvironmentVariableIsSet("GRANCYPHER_DUMP_SETTINGS")) {
    QTimer::singleShot(800, this, [this] {
      LogApp("---- 设置窗口控件 ----");
      for (QWidget* child : findChildren<QWidget*>()) {
        if (child == nullptr || !child->isVisible()) {
          continue;
        }
        QString label;
        if (auto* button = qobject_cast<QAbstractButton*>(child)) {
          label = button->text();
        } else if (auto* text = qobject_cast<QLabel*>(child)) {
          label = text->text();
        }
        const QRect box = child->geometry();
        const QPoint origin = child->mapTo(this, QPoint(0, 0));
        LogApp(std::string("SETTINGS ") + child->metaObject()->className() +
               " [" + child->objectName().toUtf8().constData() + "] " +
               std::to_string(origin.x()) + "," +
               std::to_string(origin.y()) + " " +
               std::to_string(box.width()) + "x" +
               std::to_string(box.height()) + " text=" +
               label.toUtf8().constData());
      }
      LogApp("---- 设置窗口控件结束 ----");
    });
  }
}

void SettingsDialog::paintEvent(QPaintEvent* event) {
  // 不要调 ElaDialog::paintEvent：它用 DialogBase 纯色铺满，会把渐变盖掉。
  // AppBar 是透明子控件，表面会自然透到标题栏下面——标题栏和左侧导航
  // 之间不再有分隔线，整扇窗口是一块连续的表面。
  QPainter painter(this);
  ui::PaintWindowBackdrop(painter, rect());
  if (footer_ != nullptr && footer_->isVisible()) {
    QColor hairline = ui::Role(ElaThemeType::BasicBorder);
    hairline.setAlpha(ui::Dark() ? 90 : 46);
    painter.setPen(hairline);
    const int top = footer_->geometry().top();
    painter.drawLine(0, top, width(), top);
  }
  QDialog::paintEvent(event);
}

// ===========================================================================
// 通用小工具
// ===========================================================================

void SettingsDialog::AddSection(QVBoxLayout* column,
                                const QString& title,
                                const QString& badge) {
  // 新一节开始：丢掉上一节卡片，标题留在卡片外面。
  section_card_ = nullptr;
  section_layout_ = nullptr;

  if (column->count() > 0) {
    column->addSpacing(14);
  }

  auto* heading = new QWidget(column->parentWidget());
  auto* heading_row = new QHBoxLayout(heading);
  heading_row->setContentsMargins(0, 0, 0, 0);
  heading_row->setSpacing(7);
  heading_row->addWidget(new SectionMarker(heading), 0, Qt::AlignVCenter);
  auto* label = new ElaText(title, kSectionPixelSize, heading);
  label->setIsBold(true);
  heading_row->addWidget(label, 0, Qt::AlignVCenter);
  if (!badge.isEmpty()) {
    auto* mark = new ElaText(badge, kHintPixelSize, heading);
    mark->setTextStyle(ElaTextType::Caption);
    heading_row->addSpacing(1);
    heading_row->addWidget(mark, 0, Qt::AlignVCenter);
  }
  heading_row->addStretch(1);
  heading->setFixedHeight(22);
  column->addWidget(heading);
  // 卡片等第一条内容出现时再建：只有说明、没有设置项的「说明」节不该
  // 留一张空卡片。
}

void SettingsDialog::EnsureSectionCard(QVBoxLayout* column) {
  if (section_layout_ != nullptr) {
    return;
  }
  if (column->count() > 0) {
    column->addSpacing(8);
  }
  section_card_ = new SettingsCard(column->parentWidget());
  section_layout_ = new QVBoxLayout(section_card_);
  section_layout_->setContentsMargins(0, 1, 0, 1);
  section_layout_->setSpacing(0);
  column->addWidget(section_card_);
}

void SettingsDialog::AddSectionWidget(QVBoxLayout* column, QWidget* widget,
                                      int top, int bottom) {
  if (widget == nullptr) {
    return;
  }
  EnsureSectionCard(column);
  if (section_layout_->count() > 0) {
    section_layout_->addWidget(new SettingsHairLine(section_card_));
  }
  auto* holder = new QWidget(section_card_);
  auto* layout = new QVBoxLayout(holder);
  layout->setContentsMargins(14, top, 14, bottom);
  layout->setSpacing(0);
  layout->addWidget(widget);
  section_layout_->addWidget(holder);
}

void SettingsDialog::AddRow(QVBoxLayout* column,
                            const QString& title,
                            const QString& hint,
                            QWidget* control) {
  EnsureSectionCard(column);
  if (section_layout_->count() > 0) {
    section_layout_->addWidget(new SettingsHairLine(section_card_));
  }
  auto* area = new QWidget(section_card_);
  area->setMinimumHeight(44);
  auto* row = new QHBoxLayout(area);
  row->setContentsMargins(14, 7, 14, 7);
  row->setSpacing(10);

  auto* text_box = new QWidget(area);
  auto* text_column = new QVBoxLayout(text_box);
  text_column->setContentsMargins(0, 0, 0, 0);
  text_column->setSpacing(1);
  auto* label = new ElaText(title, kLabelPixelSize, text_box);
  label->setWordWrap(true);
  text_column->addWidget(label);
  if (!hint.isEmpty()) {
    auto* sub = new ElaText(hint, kHintPixelSize, text_box);
    sub->setTextStyle(ElaTextType::Caption);
    sub->setIsWrapAnywhere(true);
    text_column->addWidget(sub);
  }

  row->addWidget(text_box, 1);
  if (control != nullptr) {
    control->setParent(area);
    row->addWidget(control, 0, Qt::AlignVCenter);
  }
  section_layout_->addWidget(area);
}

ElaToggleSwitch* SettingsDialog::AddToggle(QVBoxLayout* column,
                                           const QString& title,
                                           const QString& hint,
                                           bool* target,
                                           bool restart,
                                           std::function<void()> on_change,
                                           bool inverted) {
  // 和 AddText 一样带父构造：无父控件在加进布局之前是隐藏的顶层窗口，
  // 少一个隐患。
  auto* toggle = new ElaToggleSwitch(this);
  toggle->setAccessibleName(grancypher::Tr(title.toUtf8().constData()));
  toggle->setIsToggled(inverted ? !*target : *target);
  QObject::connect(
      toggle, &ElaToggleSwitch::toggled, this,
      [this, target, restart, on_change, inverted](bool checked) {
        *target = inverted ? !checked : checked;
        changed_ = true;
        if (restart) {
          restart_required_ = true;
        }
        // 联动（侧栏分段顺序这类）必须在 target 已经写完值之后调。
        if (on_change) {
          on_change();
        }
      });
  AddRow(column, title, hint, toggle);
  return toggle;
}

ElaComboBox* SettingsDialog::AddCombo(QVBoxLayout* column,
                                      const QString& title,
                                      const QString& hint,
                                      const QStringList& names,
                                      int* target,
                                      bool restart) {
  // 必须一开始就挂到对话框上。ElaComboBox 内部会造一个 Qt::Popup
  // 容器，无父构造时它是**顶层窗口**——对话框还没 exec() 就会先闪出
  // 几个小弹窗。给父控件之后容器从属在对话框下，不再独立出现。
  auto* combo = new ElaComboBox(this);
  // 读屏软件要能说出这个控件是哪一项；和 AddToggle 一样用本地化后的标题。
  combo->setAccessibleName(grancypher::Tr(title.toUtf8().constData()));
  combo->addItems(names);
  combo->setMinimumWidth(180);
  combo->setCurrentIndex(
      std::clamp(*target, 0, static_cast<int>(names.size()) - 1));
  QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   this, [this, target, restart](int index) {
                     *target = index;
                     changed_ = true;
                     if (restart) {
                       restart_required_ = true;
                     }
                   });
  AddRow(column, title, hint, combo);
  return combo;
}

void SettingsDialog::AddSpin(QVBoxLayout* column,
                             const QString& title,
                             const QString& hint,
                             int minimum,
                             int maximum,
                             int step,
                             int* target,
                             bool restart) {
  auto* spin = new ElaSpinBox(this);
  spin->setRange(minimum, maximum);
  spin->setSingleStep(step);
  spin->setValue(std::clamp(*target, minimum, maximum));
  spin->setMinimumWidth(110);
  QObject::connect(spin, QOverload<int>::of(&QSpinBox::valueChanged), this,
                   [this, target, restart](int value) {
                     *target = value;
                     changed_ = true;
                     if (restart) {
                       restart_required_ = true;
                     }
                   });
  AddRow(column, title, hint, spin);
}

QWidget* SettingsDialog::AddPercent(QVBoxLayout* column,
                                    const QString& title,
                                    const QString& hint,
                                    double* target,
                                    std::function<void()> on_change,
                                    int minimum_percent) {
  auto* box = new QWidget();
  // 整行（滑杆 + 读数）是一个控件容器，名字给它才能被读屏点名，也才能在外面
  // 量到「低占用模式把这一行置灰了」。
  box->setAccessibleName(grancypher::Tr(title.toUtf8().constData()));
  auto* layout = new QHBoxLayout(box);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(8);

  auto* slider = new ElaSlider(Qt::Horizontal, box);
  const int initial = std::clamp(
      static_cast<int>(std::lround(*target * 100.0)), minimum_percent, 100);
  // 存量配置可能低于下限（旧版允许 0，新版夹到 35）。顺手把内存值也夹住，
  // 否则界面显示 35% 但保存的还是 20%。
  if (minimum_percent > 0 && *target < minimum_percent / 100.0) {
    *target = minimum_percent / 100.0;
  }
  slider->setRange(minimum_percent, 100);
  slider->setValue(initial);
  slider->setMinimumWidth(150);

  auto* readout =
      new ElaText(QString::number(initial) + "%", 12, box);
  readout->setMinimumWidth(42);

  QObject::connect(slider, &QSlider::valueChanged, this,
                   [this, target, readout, on_change](int value) {
                     *target = value / 100.0;
                     readout->setText(QString::number(value) + "%");
                     changed_ = true;
                     if (on_change) {
                       on_change();
                     }
                   });

  layout->addWidget(slider, 1);
  layout->addWidget(readout, 0);
  AddRow(column, title, hint, box);
  return box;
}

void SettingsDialog::AddRange(QVBoxLayout* column,
                              const QString& title,
                              const QString& hint,
                              double minimum,
                              double maximum,
                              double step,
                              double* target,
                              std::function<void()> on_change) {
  auto* box = new QWidget();
  auto* layout = new QHBoxLayout(box);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(8);

  // 滑杆只能给整数，所以把「最小值~最大值」按 step 离散成格数。
  const int steps =
      std::max(1, static_cast<int>(std::lround((maximum - minimum) / step)));
  auto* slider = new ElaSlider(Qt::Horizontal, box);
  slider->setRange(0, steps);
  slider->setValue(std::clamp(
      static_cast<int>(std::lround((*target - minimum) / step)), 0, steps));
  slider->setMinimumWidth(150);

  const auto format = [](double value) {
    return QString::number(value, 'f', 1) + QString::fromUtf8("×");
  };
  auto* readout = new ElaText(format(*target), 12, box);
  readout->setMinimumWidth(52);

  QObject::connect(slider, &QSlider::valueChanged, this,
                   [this, target, readout, minimum, step, format,
                    on_change](int value) {
                     *target = minimum + value * step;
                     readout->setText(format(*target));
                     changed_ = true;
                     if (on_change) {
                       on_change();
                     }
                   });

  layout->addWidget(slider, 1);
  layout->addWidget(readout, 0);
  AddRow(column, title, hint, box);
}

void SettingsDialog::AddText(QVBoxLayout* column,
                             const QString& title,
                             const QString& hint,
                             std::string* target,
                             bool restart) {
  // 必须带父控件构造。ElaLineEdit 的构造函数末尾会自己调一次
  // `QWidget::setVisible(true)`；无父时它就是顶层窗口，会先在屏幕中间闪
  // 一个 200x35 的白框，等 AddRow 把它塞进布局才消失。打开设置前那几下
  // 「闪烁的小弹窗」就是它——一页里三处 AddText 就闪三次。
  auto* edit = new ElaLineEdit(this);
  edit->setText(QString::fromStdString(*target));
  // 窄窗口下允许输入框收缩；长网址通过输入框自身横向滚动查看。
  edit->setMinimumWidth(240);
  edit->setIsClearButtonEnable(true);
  if (!hint.isEmpty()) {
    edit->setPlaceholderText(hint);
  }
  QObject::connect(edit, &QLineEdit::editingFinished, this,
                   [this, edit, target, restart] {
                     const std::string text = edit->text().toStdString();
                     if (text == *target) {
                       return;
                     }
                     *target = text;
                     changed_ = true;
                     if (restart) {
                       restart_required_ = true;
                     }
                   });
  AddRow(column, title, QString(), edit);
}

// ===========================================================================
// 常规
// ===========================================================================

void SettingsDialog::BuildGeneralPage(QVBoxLayout* column) {
  AddSection(column, QString::fromUtf8("语言"));
  ElaComboBox* language_combo = AddCombo(
      column, QString::fromUtf8("界面语言"), QString(),
      {QString::fromUtf8("简体中文"), QString::fromUtf8("繁體中文"),
       QString::fromUtf8("English"), QString::fromUtf8("日本語")},
      reinterpret_cast<int*>(&settings_->language), /*restart=*/true);
  language_combo->setToolTip(Tr("程序界面立即切换，网页内的菜单重启后生效。"));
  QObject::connect(
      language_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
      [](int index) {
        grancypher::SetUiLanguage(
            static_cast<grancypher::AppLanguage>(std::max(0, index)));
      });

  AddSection(column, Tr("启动与更新"));
  auto* home_box = new QWidget(this);
  auto* home_layout = new QVBoxLayout(home_box);
  home_layout->setContentsMargins(0, 0, 0, 0);
  home_layout->setSpacing(5);
  auto* home_edit = new ElaLineEdit(home_box);
  home_edit->setObjectName(QStringLiteral("homeUrlEdit"));
  home_edit->setAccessibleName(Tr("主页地址"));
  home_edit->setMinimumWidth(200);
  home_edit->setIsClearButtonEnable(true);
  home_edit->setText(QString::fromStdString(settings_->home_url));
  home_edit->setCursorPosition(0);
  home_edit->setToolTip(home_edit->text());
  home_layout->addWidget(home_edit);
  auto* presets = new QHBoxLayout;
  presets->setContentsMargins(0, 0, 0, 0);
  presets->addWidget(new ElaText(Tr("主页地址"), kLabelPixelSize, home_box));
  presets->addStretch();
  home_layout->insertLayout(0, presets);
  const auto commit_home = [this, home_edit] {
    const auto value = home_edit->text().toStdString();
    if (value != settings_->home_url) { settings_->home_url = value; changed_ = true; }
    home_edit->setToolTip(home_edit->text());
    home_edit->setCursorPosition(0);
  };
  QObject::connect(home_edit, &QLineEdit::editingFinished, this, commit_home);
  const auto add_preset = [this, home_box, presets, home_edit, commit_home](
      const char* title, const char* name, const char* url) {
    auto* button = new ElaPushButton(Tr(title), home_box);
    button->setObjectName(QString::fromLatin1(name));
    QObject::connect(button, &QAbstractButton::clicked, this, [home_edit, commit_home, url] {
      home_edit->setText(QString::fromUtf8(url));
      commit_home();
    });
    presets->addWidget(button);
  };
  add_preset("官服", "officialHomePreset", grancypher::kDefaultHomeUrl);
  add_preset("Steam服", "steamHomePreset", "https://steam.granbluefantasy.com/#mypage");
  AddSectionWidget(column, home_box, 10, 12);
  AddToggle(column, QString::fromUtf8("启动时检查更新"), QString(),
            &settings_->check_for_updates_on_startup);
  auto* update_acceleration = AddToggle(
      column, Tr("更新国内加速"), QString(),
      &settings_->accelerate_update_downloads);
  update_acceleration->setToolTip(
      Tr("使用第三方 GH-Proxy 下载公开更新包，失败时自动改用 GitHub。"));

  AddSection(column, QString::fromUtf8("交互"));
  AddToggle(column, QString::fromUtf8("禁用元素拖动"), QString(),
            &settings_->element_dragging_enabled, /*restart=*/false, {},
            /*inverted=*/true);
  AddToggle(column, QString::fromUtf8("禁用网页右键菜单"), QString(),
            &settings_->context_menus_disabled);

  AddSection(column, QString::fromUtf8("兼容"), Tr("需重启"));
  AddToggle(column, QString::fromUtf8("伪装进程名为 chrome.exe"), QString(),
            &settings_->disguise_process_name, /*restart=*/true);

  AddSection(column, Tr("欢迎引导"));
  auto* welcome = new ElaPushButton(Tr("重新打开欢迎引导"), this);
  welcome->setObjectName("reopenWelcomeButton");
  QObject::connect(welcome, &QAbstractButton::clicked, this, [this] {
    if (welcome_handler_) {
      auto handler = welcome_handler_;
      reject();
      handler();
    }
  });
  AddRow(column, Tr("首次设置"), QString(), welcome);
}

// ===========================================================================
// 游戏
// ===========================================================================

void SettingsDialog::BuildGamePage(QVBoxLayout* column) {
  AddSection(column, Tr("自动裁切游戏画面"));
  auto* auto_fit = AddToggle(column, Tr("启用自动裁切"), QString(),
                             &settings_->auto_fit_game);
  AddCombo(column, Tr("裁切方式"), QString(),
           {Tr("自动（随窗口宽度）"), Tr("紧凑（仅游戏画面）"), Tr("标准（显示右侧游戏栏）")},
           reinterpret_cast<int*>(&settings_->game_fit_mode));
  for (auto* scene : {
           AddToggle(column, Tr("布局初始化或变化"), QString(),
                     &settings_->auto_fit_popup_layout),
           AddToggle(column, Tr("切换游戏 Size 档位"), QString(),
                     &settings_->auto_fit_size_preset),
           AddToggle(column, Tr("拖动调整窗口宽度后"), QString(),
                     &settings_->auto_fit_after_window_resize),
           AddToggle(column, Tr("关闭分屏的一侧后"), QString(),
                     &settings_->auto_fit_after_split_close),
       }) {
    scene->setEnabled(settings_->auto_fit_game);
    QObject::connect(auto_fit, &ElaToggleSwitch::toggled,
                     scene, &QWidget::setEnabled);
  }

  AddSection(column, Tr("双视图"));
  AddToggle(column, Tr("新视图从左侧打开"), QString(),
            &settings_->split_view_new_pane_on_left);

  AddSection(column, QString::fromUtf8("音频"));
  // 静音是 browser 级状态，改完当场应用。设置窗口开着时游戏仍在后台跑，
  // 声音会继续出；旧版也是即时 SetMuted。
  AddToggle(column, QString::fromUtf8("游戏窗口静音"), QString(),
            &settings_->mute_game_windows, /*restart=*/false, [this] {
              const bool actual = grancypher::SetGameAudioMuted(
                  settings_->mute_game_windows);
              settings_->mute_game_windows = actual;
            });
}

// ===========================================================================
// 太郎
// ===========================================================================

void SettingsDialog::BuildTarouPage(QVBoxLayout* column) {
  AddSection(column, Tr("窗口"));
  auto* tarou_open = AddCombo(column, Tr("默认打开方式"), QString(),
      {Tr("侧边栏"), Tr("弹出窗口")}, reinterpret_cast<int*>(&settings_->tarou_open_mode));
  tarou_open->setToolTip(Tr("更改默认打开方式后，下次打开太郎时生效。"));
  auto* tarou_side = AddCombo(column, Tr("太郎侧边栏位置"), QString(),
      {Tr("主窗口左侧"), Tr("主窗口右侧")},
      reinterpret_cast<int*>(&settings_->tarou_sidebar_side));
  tarou_side->setEnabled(settings_->tarou_open_mode == TarouOpenMode::kSidebar);
  QObject::connect(tarou_open, QOverload<int>::of(&QComboBox::currentIndexChanged), tarou_side,
                   [tarou_side](int mode) { tarou_side->setEnabled(mode == static_cast<int>(TarouOpenMode::kSidebar)); });
  auto* tarou_group = AddToggle(column, Tr("太郎弹窗与主窗口联动"), QString(),
      &settings_->tarou_group_with_main_window);
  tarou_group->setToolTip(Tr("关闭后，太郎在同一个任务栏图标下显示自己的窗口预览，可独立最小化、激活和置顶。重新打开弹窗后生效。"));
  auto* tarou_dock = AddCombo(column, Tr("太郎弹窗吸附"), QString(),
      {Tr("不吸附"), Tr("主窗口左侧"), Tr("主窗口右侧")},
      reinterpret_cast<int*>(&settings_->tarou_dock_mode));
  tarou_dock->setToolTip(Tr("吸附后，拖动太郎标题栏可带动主窗口。与书签悬浮窗同侧时，太郎贴在书签栏外侧。"));
  const auto update_popup_controls = [this, tarou_group, tarou_dock] {
    const bool popup = settings_->tarou_open_mode == TarouOpenMode::kPopup;
    tarou_group->setEnabled(popup);
    tarou_dock->setEnabled(popup);
  };
  update_popup_controls();
  QObject::connect(tarou_open, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   tarou_dock, update_popup_controls);

  AddSection(column, Tr("面板外观"));
  auto* background = new QWidget(this);
  auto* background_layout = new QHBoxLayout(background);
  background_layout->setContentsMargins(0, 0, 0, 0);
  auto* choose_background = new ElaPushButton(Tr("选择图片…"), background);
  auto* clear_background = new ElaPushButton(Tr("清除"), background);
  background_layout->addWidget(choose_background);
  background_layout->addWidget(clear_background);
  const auto refresh_background = [this, choose_background, clear_background] {
    const QString path = QString::fromStdString(settings_->tarou_background_path);
    choose_background->setText(path.isEmpty() ? Tr("选择图片…") :
        choose_background->fontMetrics().elidedText(QFileInfo(path).fileName(),
                                                   Qt::ElideMiddle, 140));
    choose_background->setAccessibleName(Tr("选择图片…"));
    choose_background->setToolTip(path);
    clear_background->setEnabled(!path.isEmpty());
  };
  refresh_background();
  QObject::connect(choose_background, &ElaPushButton::clicked, this,
                   [this, refresh_background] {
    const QString path = QFileDialog::getOpenFileName(
        this, Tr("选择太郎背景图"), QString::fromStdString(settings_->tarou_background_path),
        Tr("图片 (*.png *.jpg *.jpeg *.webp *.bmp)"));
    if (path.isEmpty()) return;
    if (!QImageReader(path).canRead()) {
      QMessageBox::warning(this, Tr("选择太郎背景图"), Tr("无法读取所选图片。"));
      return;
    }
    settings_->tarou_background_path = path.toStdString();
    changed_ = true;
    refresh_background();
  });
  QObject::connect(clear_background, &ElaPushButton::clicked, this,
                   [this, refresh_background] {
    settings_->tarou_background_path.clear();
    changed_ = true;
    refresh_background();
  });
  AddRow(column, Tr("太郎面板背景图"), QString(), background);
  background->setToolTip(Tr("适用于侧边栏和弹窗。保存后重新打开太郎面板生效。"));
  auto* background_mode = new ElaComboBox(this);
  background_mode->addItems({Tr("直接替换"), Tr("叠加在黑色背景上")});
  background_mode->setAccessibleName(Tr("太郎背景模式"));
  background_mode->setCurrentIndex(settings_->tarou_background_overlay ? 1 : 0);
  AddRow(column, Tr("太郎背景模式"), QString(), background_mode);
  auto* background_opacity = AddPercent(column, Tr("太郎背景图不透明度"),
      QString(), &settings_->tarou_background_opacity);
  background_opacity->setToolTip(Tr("0% 仅显示黑色背景，100% 完全显示图片。"));
  background_opacity->setEnabled(settings_->tarou_background_overlay);
  QObject::connect(background_mode, QOverload<int>::of(&QComboBox::currentIndexChanged),
                   this, [this, background_opacity](int mode) {
    settings_->tarou_background_overlay = mode == 1;
    background_opacity->setEnabled(settings_->tarou_background_overlay);
    changed_ = true;
  });
  AddSpin(column, Tr("太郎背景图亮度"), QString(),
          0, 100, 5, &settings_->tarou_background_brightness);
  AddPercent(column, Tr("太郎内容面板不透明度"), QString(),
      &settings_->tarou_card_opacity)->setToolTip(
          Tr("调节太郎主页内容面板的底色。保存后重新打开太郎面板生效。"));
}

// ===========================================================================
// 外观
// ===========================================================================

void SettingsDialog::BuildAppearancePage(QVBoxLayout* column) {
  AddSection(column, QString::fromUtf8("主题"));
  AddCombo(column, QString::fromUtf8("明暗模式"), QString(),
           {QString::fromUtf8("浅色"), QString::fromUtf8("深色"),
            QString::fromUtf8("跟随系统")},
           reinterpret_cast<int*>(&settings_->color_mode));

  // Presets and a rainbow swatch share the same size and selection ring.
  {
    auto* box = new QWidget();
    auto* layout = new QHBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(4);
    const char* presets[] = {"#88AEE0", "#7FB77E", "#D98E73",
                             "#B48EAD", "#E0B86A", "#6FA8DC"};
    std::vector<AccentSwatch*> swatches;
    for (const char* preset : presets) {
      auto* swatch = new AccentSwatch(QColor(QString::fromLatin1(preset)), box);
      swatch->setToolTip(QString::fromLatin1(preset));
      swatch->setSelected(QColor(QString::fromStdString(settings_->accent_color)) == QColor(QString::fromLatin1(preset)));
      swatches.push_back(swatch);
      layout->addWidget(swatch);
    }
    auto* custom = new AccentSwatch(QColor(), box, true);
    custom->setObjectName(QStringLiteral("customAccentSwatch"));
    custom->setAccessibleName(QString::fromUtf8("自定义强调色"));
    custom->setToolTip(QString::fromUtf8("自定义强调色"));
    layout->addWidget(custom);
    const auto select_color = [this, custom, swatches, presets](const QColor& color) {
      bool is_preset = false;
      for (size_t i = 0; i < swatches.size(); ++i) {
        const bool selected = color == QColor(QString::fromLatin1(presets[i]));
        swatches[i]->setSelected(selected);
        is_preset = is_preset || selected;
      }
      custom->setSelected(!is_preset);
      custom->setToolTip(QString::fromUtf8("自定义强调色：%1").arg(color.name()));
    };
    select_color(QColor(QString::fromStdString(settings_->accent_color)));
    for (size_t i = 0; i < swatches.size(); ++i) {
      AccentSwatch* swatch = swatches[i];
      const std::string value = presets[i];
      QObject::connect(swatch, &QAbstractButton::clicked, this,
                       [this, value, select_color] {
                         settings_->accent_color = value;
                         ui::ApplyAccentColor(QString::fromStdString(value));
                         changed_ = true;
                         select_color(QColor(QString::fromStdString(value)));
                       });
    }
    QObject::connect(custom, &QAbstractButton::clicked, this, [this, select_color] {
      const QColor color = ShowAccentColorDialog(
          QColor(QString::fromStdString(settings_->accent_color)), this,
          [](const QColor& preview) {
            ui::ApplyAccentColor(preview.name(QColor::HexRgb));
          });
      if (!color.isValid()) return;
      settings_->accent_color = color.name(QColor::HexRgb).toStdString();
      ui::ApplyAccentColor(color.name(QColor::HexRgb));
      changed_ = true;
      select_color(color);
    });
    AddRow(column, QString::fromUtf8("强调色"), QString(), box);
  }

  // 材质模式是应用级参数：主窗口、设置、书签管理器、关于窗口统一使用。
  surface_mode_combo_ = AddCombo(
      column, QString::fromUtf8("材质"), QString(),
      {QString::fromUtf8("Skybound"), QString::fromUtf8("Mica"),
       QString::fromUtf8("亚克力"), QString::fromUtf8("Mica Alt")},
      reinterpret_cast<int*>(&settings_->surface_mode));
  surface_mode_combo_->setToolTip(
      QString::fromUtf8("系统材质不可用时自动回退为 Skybound。"));
  material_strength_row_ = AddPercent(
      column, QString::fromUtf8("材质强度"), QString(),
      &settings_->material_strength);
  material_strength_row_->setToolTip(
      QString::fromUtf8("0% 为 Skybound，100% 为完整系统材质。"));

  AddSection(column, QString::fromUtf8("窗口"));
  window_opacity_row_ = AddPercent(
      column, QString::fromUtf8("窗口不透明度"), QString(),
      &settings_->window_opacity, {}, 35);
  window_opacity_row_->setToolTip(
      QString::fromUtf8("低于 100% 时 Mica 与亚克力退回不透明表面。"));

  AddSection(column, QString::fromUtf8("画面"));
  auto* high_dpi = AddToggle(column, Tr("高分辨率优化"), QString(),
            &settings_->high_dpi_optimization_enabled, true);
  high_dpi->setToolTip(
      Tr("按屏幕缩放比例安排弹窗的初始尺寸；关闭后弹窗偏向紧凑布局。"));
  AddToggle(column, QString::fromUtf8("隐藏页面滚动条"), QString(),
            &settings_->hide_page_scrollbars, /*restart=*/false,
            [this] { grancypher::SetScrollbarsHidden(settings_->hide_page_scrollbars); });

  // 竖栏的摆放原来单开一页，只有四个控件；它就是界面布局，归进外观。
  AddSection(column, QString::fromUtf8("侧栏"));
  AddToggle(column, QString::fromUtf8("放在左侧"), QString(),
            &settings_->sidebar_on_left);
  AddSpin(column, QString::fromUtf8("宽度"), QString(),
          28, 100, 2, &settings_->sidebar_width);
  auto* order_box = new QWidget();
  auto* order_column = new QVBoxLayout(order_box);
  order_column->setContentsMargins(0, 0, 0, 0);
  order_column->setSpacing(6);
  auto* direction = new QHBoxLayout();
  direction->addWidget(new ElaText(QString::fromUtf8("底部"), kHintPixelSize));
  direction->addStretch();
  direction->addWidget(new ElaText(QString::fromUtf8("顶部"), kHintPixelSize));
  order_column->addLayout(direction);
  auto* order_list = new SidebarOrderList(order_box);
  order_list->setAccessibleName(Tr("侧栏布局"));
  order_list->setToolTip(Tr("拖动区块调整顺序：左侧为底部，右侧为顶部。也可按 Alt + 左右方向键移动。"));
  // Preserve valid stored entries and append missing sections, as the rail does.
  std::vector<SidebarSection> order;
  const auto append = [&order](SidebarSection section) {
    if (section != SidebarSection::kBookmarks && section != SidebarSection::kTools &&
        section != SidebarSection::kNavigation) return;
    if (std::find(order.begin(), order.end(), section) == order.end())
      order.push_back(section);
  };
  for (auto section : settings_->sidebar_section_order) append(section);
  if (settings_->bookmarks_above_tools) append(SidebarSection::kBookmarks);
  append(SidebarSection::kTools);
  append(SidebarSection::kBookmarks);
  append(SidebarSection::kNavigation);
  for (auto it = order.rbegin(); it != order.rend(); ++it) {
    const char* label = *it == SidebarSection::kBookmarks ? "书签区" :
                        *it == SidebarSection::kTools ? "工具区" : "导航区";
    auto* item = new QListWidgetItem(QString::fromUtf8("⠿  ") + Tr(label), order_list);
    item->setTextAlignment(Qt::AlignCenter);
    item->setData(Qt::UserRole, static_cast<int>(*it));
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
  }
  order_list->order_changed = [this, order_list] {
    settings_->sidebar_section_order.clear();
    for (int i = order_list->count() - 1; i >= 0; --i)
      settings_->sidebar_section_order.push_back(static_cast<SidebarSection>(
          order_list->item(i)->data(Qt::UserRole).toInt()));
    const auto& sections = settings_->sidebar_section_order;
    settings_->bookmarks_above_tools =
        std::find(sections.begin(), sections.end(), SidebarSection::kBookmarks) <
        std::find(sections.begin(), sections.end(), SidebarSection::kTools);
    changed_ = true;
  };
  order_column->addWidget(order_list);
  AddRow(column, QString::fromUtf8("侧栏布局"), QString(), order_box);
  AddToggle(column, QString::fromUtf8("锁定布局"), QString(),
            &settings_->sidebar_layout_locked);

  // 这一页可能比性能页后建（按需构建），低占用模式的置灰要在这里补一次。
  SyncLowUsageControls();
}

// ===========================================================================
// 网络
// ===========================================================================

void SettingsDialog::BuildNetworkPage(QVBoxLayout* column) {
  AddSection(column, QString::fromUtf8("代理"), Tr("需重启"));

  // 代理四模式（H1）。顺序与 ProxyMode 枚举一致。
  AddCombo(column, QString::fromUtf8("代理模式"), QString(),
           {QString::fromUtf8("系统代理"), QString::fromUtf8("直接连接"),
            QString::fromUtf8("手动指定"), QString::fromUtf8("PAC 脚本")},
           reinterpret_cast<int*>(&settings_->proxy_mode), /*restart=*/true);
  AddText(column, QString::fromUtf8("手动代理"),
          QString::fromUtf8("如 http://127.0.0.1:7890"),
          &settings_->manual_proxy, /*restart=*/true);
  AddText(column, QString::fromUtf8("PAC 地址"), QString(),
          &settings_->pac_url, /*restart=*/true);

  AddSection(column, QString::fromUtf8("身份"), Tr("需重启"));
  AddCombo(column, QString::fromUtf8("User-Agent 模式"), QString(),
           {QString::fromUtf8("默认（桌面 Chrome）"),
            QString::fromUtf8("Android Chrome"),
            QString::fromUtf8("iOS Safari")},
           reinterpret_cast<int*>(&settings_->user_agent_mode),
           /*restart=*/true);
}

// ===========================================================================
// 性能
// ===========================================================================

// 渲染后端和缓存策略都是「跑得快不快」的事，以前混在网络页里：代理是
// 连接问题，这两组是内核问题。数据页只管磁盘上已经占了多少。
void SettingsDialog::BuildPerformancePage(QVBoxLayout* column) {
  // 「界面」放在最前面：它接管的是外观要花多少机器，图形/缓存那些单项开关
  // 在它下面各管各的。低占用模式不动那两项——关硬件加速只会把合成从 GPU 挪
  // 到 CPU 上，更费。
  AddSection(column, QString::fromUtf8("界面"));
  auto* low_usage = AddToggle(
      column, QString::fromUtf8("低占用模式"), QString(),
      &settings_->low_usage_mode, /*restart=*/false,
      [this] { SyncLowUsageControls(); });
  low_usage->setToolTip(QString::fromUtf8(
      "材质固定 Skybound、窗口完全不透明、卡片不画投影、地址栏不做显隐动画。"
      "存着的材质/透明度偏好不会被改写。"));

  AddSection(column, QString::fromUtf8("图形"), Tr("需重启"));
  auto* acceleration = AddToggle(
      column, QString::fromUtf8("GPU 硬件加速"), QString(),
      &settings_->hardware_acceleration_enabled, /*restart=*/true);
  acceleration->setObjectName(QStringLiteral("hardwareAccelerationToggle"));
  acceleration->setToolTip(
      QString::fromUtf8("控制 CEF 的游戏及网页渲染，关闭后使用软件渲染。Qt 外壳主要由 CPU 绘制。"));
  // 后端和渲染显卡是覆盖内核选择的排障选项，默认隐藏。A 卡卡顿就是被这些
  // 覆盖钉在坏路径上；路径改回内核默认后，只在开发者模式里保留入口。
  if (settings_->developer_mode) {
    auto* graphics_backend = AddCombo(column, QString::fromUtf8("图形后端"),
             QString(),
             {QString::fromUtf8("默认"), QString::fromUtf8("Direct3D 11"),
              QString::fromUtf8("OpenGL")},
             reinterpret_cast<int*>(&settings_->graphics_backend),
             /*restart=*/true);
    graphics_backend->setObjectName(QStringLiteral("graphicsBackendCombo"));
    graphics_backend->setAccessibleName(grancypher::Tr("图形后端"));
    graphics_backend->setEnabled(settings_->hardware_acceleration_enabled);
    QObject::connect(acceleration, &ElaToggleSwitch::toggled,
                     graphics_backend, &QWidget::setEnabled);
    auto* preferred_gpu = new ElaComboBox(this);
    preferred_gpu->setObjectName(QStringLiteral("graphicsAdapterCombo"));
    preferred_gpu->setAccessibleName(Tr("渲染显卡"));
    preferred_gpu->addItem(Tr("自动选择"), QString());
    preferred_gpu->addItem(Tr("优先使用高性能显卡"), QStringLiteral("high-performance"));
    for (const auto& adapter : EnumerateGpuAdapters())
      preferred_gpu->addItem(QString::fromStdWString(adapter.name),
                             QString::fromStdString(adapter.id));
    const QString selected = settings_->graphics_adapter_id.empty()
        ? (settings_->prefer_high_performance_gpu ? QStringLiteral("high-performance") : QString())
        : QString::fromStdString(settings_->graphics_adapter_id);
    int selected_index = preferred_gpu->findData(selected);
    if (selected_index < 0) {
      preferred_gpu->addItem(Tr("已保存的显卡不可用（启动时自动选择）"), selected);
      selected_index = preferred_gpu->count() - 1;
    }
    preferred_gpu->setCurrentIndex(selected_index);
    preferred_gpu->setMinimumWidth(220);
    preferred_gpu->setEnabled(settings_->hardware_acceleration_enabled);
    graphics_backend->setEnabled(settings_->hardware_acceleration_enabled &&
                                  settings_->graphics_adapter_id.empty());
    QObject::connect(preferred_gpu, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, [this, preferred_gpu, graphics_backend](int) {
      const auto id = preferred_gpu->currentData().toString();
      settings_->prefer_high_performance_gpu = id == "high-performance";
      settings_->graphics_adapter_id = settings_->prefer_high_performance_gpu
          ? std::string() : id.toStdString();
      graphics_backend->setEnabled(settings_->hardware_acceleration_enabled &&
                                    settings_->graphics_adapter_id.empty());
      changed_ = restart_required_ = true;
    });
    QObject::connect(acceleration, &ElaToggleSwitch::toggled,
                     preferred_gpu, &QWidget::setEnabled);
    QObject::connect(acceleration, &ElaToggleSwitch::toggled, this,
        [this, graphics_backend](bool enabled) {
      graphics_backend->setEnabled(enabled && settings_->graphics_adapter_id.empty());
    });
    AddRow(column, Tr("渲染显卡"), QString(), preferred_gpu);
  }

  AddSection(column, QString::fromUtf8("缓存"));
  AddToggle(column, QString::fromUtf8("本地资源缓存"), QString(),
            &settings_->local_cache_enabled);
  AddToggle(column, QString::fromUtf8("内存热缓存"), QString(),
            &settings_->memory_cache_enabled);
  {
    // AddCombo 只会把下标直接写进 int，而这里要写 32/64/128，所以自己接线。
    auto* limit_combo = new ElaComboBox(this);
    limit_combo->addItems({QString::fromUtf8("32 MiB"),
                           QString::fromUtf8("64 MiB"),
                           QString::fromUtf8("128 MiB")});
    limit_combo->setMinimumWidth(180);
    int limit_index = 1;
    if (settings_->memory_cache_limit_mib == 32) {
      limit_index = 0;
    } else if (settings_->memory_cache_limit_mib == 128) {
      limit_index = 2;
    }
    limit_combo->setCurrentIndex(limit_index);
    QObject::connect(
        limit_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
        [this](int index) {
          settings_->memory_cache_limit_mib =
              index == 0 ? 32 : (index == 2 ? 128 : 64);
          changed_ = true;
        });
    AddRow(column, QString::fromUtf8("内存缓存上限"), QString(),
           limit_combo);
  }

  AddSection(column, QString::fromUtf8("预取"));
  AddToggle(column, QString::fromUtf8("页面预取"), QString(),
            &settings_->page_prefetch_enabled);
  AddToggle(column, QString::fromUtf8("依赖预取"), QString(),
            &settings_->dependency_prefetch_enabled);
  AddToggle(column, QString::fromUtf8("暂停后台下载"), QString(),
            &settings_->background_cache_downloads_paused);
}

// 低占用模式把它接管的外观三项置灰：留着可编辑的滑块等于做一个不会生效的
// 控件，而值其实还在设置里，关掉模式就照原样生效。置灰当场跟着开关走（和
// 「GPU 硬件加速 → 图形后端」那条一样），外观本身仍要等「应用」。
void SettingsDialog::SyncLowUsageControls() {
  const bool takeover = settings_ != nullptr && settings_->low_usage_mode;
  if (surface_mode_combo_ != nullptr) {
    surface_mode_combo_->setEnabled(!takeover);
  }
  if (material_strength_row_ != nullptr) {
    material_strength_row_->setEnabled(!takeover);
  }
  if (window_opacity_row_ != nullptr) {
    window_opacity_row_->setEnabled(!takeover);
  }
}

// ===========================================================================
// 快捷键
// ===========================================================================

void SettingsDialog::ReloadShortcutRows() {
  if (shortcut_rows_ == nullptr || shortcut_rows_layout_ == nullptr) {
    return;
  }
  loading_shortcut_rows_ = true;

  // 先摘掉旧行。用 deleteLater 而不是 delete：删除按钮的 clicked 回调
  // 正在栈上，立刻 delete 会把发送者本身析构掉。
  while (QLayoutItem* item = shortcut_rows_layout_->takeAt(0)) {
    if (QWidget* widget = item->widget()) {
      widget->hide();
      widget->deleteLater();
    }
    delete item;
  }

  for (size_t i = 0; i < settings_->shortcut_bindings.size(); ++i) {
    const int index = static_cast<int>(i);
    ShortcutBindingEntry& binding = settings_->shortcut_bindings[i];

    auto* row = new QWidget(shortcut_rows_);
    auto* group = new QVBoxLayout(row);
    group->setContentsMargins(0, 10, 0, 10);
    group->setSpacing(10);
    auto* layout = new QHBoxLayout;
    layout->setSpacing(10);
    group->addLayout(layout);

    auto* binder = new KeyCapture(row);
    binder->SetGesture(binding.gesture);
    binder->setMinimumWidth(150);
    binder->setMaximumWidth(220);
    binder->SetChangedCallback([this, index, binder](const std::string& gesture) {
      if (index < 0 ||
          index >= static_cast<int>(settings_->shortcut_bindings.size())) {
        return;
      }
      const std::string normalized = NormalizeShortcutGesture(gesture);
      ShortcutBindingEntry candidate = settings_->shortcut_bindings[index];
      candidate.gesture = normalized;
      std::string policy_error;
      if (!ValidateShortcutBindings({candidate}, &policy_error)) {
        binder->SetGesture(settings_->shortcut_bindings[index].gesture);
        QMessageBox::warning(this, QString::fromUtf8("快捷键"),
                             QString::fromStdString(policy_error));
        return;
      }
      if (!normalized.empty()) {
        for (size_t other = 0; other < settings_->shortcut_bindings.size(); ++other) {
          if (other == static_cast<size_t>(index)) continue;
          if (NormalizeShortcutGesture(settings_->shortcut_bindings[other].gesture) ==
              normalized) {
            binder->SetGesture(settings_->shortcut_bindings[index].gesture);
            QMessageBox::warning(this, QString::fromUtf8("快捷键"),
                QString::fromUtf8("该快捷键已被其他绑定使用，请先删除或修改已有绑定。"));
            return;
          }
        }
      }
      settings_->shortcut_bindings[index].gesture = normalized;
      changed_ = true;
    });

    // 动作下拉。选项顺序与 shortcut_actions 的名称表一致，靠下标对应。
    auto* action_combo = new ElaComboBox(row);
    for (const ShortcutActionOption& option : ShortcutActionOptions()) {
      action_combo->addItem(QString::fromUtf8(option.label));
    }
    action_combo->setMinimumWidth(160);
    action_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    action_combo->setMinimumContentsLength(12);
    int selected = 0;
    const std::vector<ShortcutActionOption>& options = ShortcutActionOptions();
    for (size_t a = 0; a < options.size(); ++a) {
      if (binding.action == options[a].code) {
        selected = static_cast<int>(a);
        break;
      }
    }
    action_combo->setCurrentIndex(selected);
    layout->addWidget(action_combo, 1);
    layout->addWidget(binder);

    // 书签下拉。只在动作为 Bookmark 时显示；第 0 项是占位。
    auto* bookmark_combo = new ElaComboBox(row);
    bookmark_combo->addItem(QString::fromUtf8("选择书签"), QString());
    int bookmark_index = 0;
    if (store_ != nullptr) {
      for (const Bookmark& bookmark : store_->bookmarks()) {
        if (bookmark.is_folder || bookmark.url.empty()) {
          continue;
        }
        bookmark_combo->addItem(
            QString::fromStdString(bookmark.title.empty() ? bookmark.url
                                                          : bookmark.title),
            QString::fromStdString(bookmark.id));
        if (bookmark.id == binding.bookmark_id) {
          bookmark_index = bookmark_combo->count() - 1;
        }
      }
    }
    bookmark_combo->setCurrentIndex(bookmark_index);
    // Bookmark selection is contextual detail, not another top-level column.
    auto* bookmark_row = new QWidget(row);
    auto* bookmark_layout = new QHBoxLayout(bookmark_row);
    bookmark_layout->setContentsMargins(0, 0, 0, 0);
    bookmark_layout->setSpacing(10);
    auto* bookmark_label = new ElaText(Tr("选择书签"), kHintPixelSize, bookmark_row);
    bookmark_label->setTextStyle(ElaTextType::Caption);
    bookmark_layout->addWidget(bookmark_label);
    bookmark_combo->setMinimumWidth(160);
    bookmark_combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    bookmark_combo->setMinimumContentsLength(12);
    bookmark_layout->addWidget(bookmark_combo, 1);
    bookmark_row->setVisible(binding.action == shortcut_actions::kBookmark);
    group->addWidget(bookmark_row);

    QObject::connect(
        action_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
        [this, index, bookmark_row, action_combo](int choice) {
          if (loading_shortcut_rows_) {
            return;
          }
          if (index < 0 ||
              index >=
                  static_cast<int>(settings_->shortcut_bindings.size())) {
            return;
          }
          const std::vector<ShortcutActionOption> current_options =
              ShortcutActionOptions();
          if (choice < 0 || choice >= static_cast<int>(current_options.size())) {
            return;
          }
          const std::string action = current_options[choice].code;
          ShortcutBindingEntry candidate = settings_->shortcut_bindings[index];
          candidate.action = action;
          std::string policy_error;
          if (!ValidateShortcutBindings({candidate}, &policy_error)) {
            action_combo->blockSignals(true);
            for (size_t i = 0; i < current_options.size(); ++i) {
              if (current_options[i].code == settings_->shortcut_bindings[index].action)
                action_combo->setCurrentIndex(static_cast<int>(i));
            }
            action_combo->blockSignals(false);
            QMessageBox::warning(this, QString::fromUtf8("快捷键"),
                                 QString::fromStdString(policy_error));
            return;
          }
          settings_->shortcut_bindings[index].action = action;
          bookmark_row->setVisible(action == shortcut_actions::kBookmark);
          changed_ = true;
        });

    QObject::connect(
        bookmark_combo, QOverload<int>::of(&QComboBox::currentIndexChanged),
        this, [this, index, bookmark_combo](int choice) {
          if (loading_shortcut_rows_) {
            return;
          }
          if (index < 0 ||
              index >=
                  static_cast<int>(settings_->shortcut_bindings.size())) {
            return;
          }
          settings_->shortcut_bindings[index].bookmark_id =
              bookmark_combo->itemData(choice).toString().toStdString();
          changed_ = true;
        });

    auto* remove = new ElaPushButton(QString::fromUtf8("删除"), row);
    remove->setMinimumWidth(64);
    remove->setProperty("_grancypher_i18n_autosize", true);
    QObject::connect(remove, &QAbstractButton::clicked, this, [this, index] {
      if (index < 0 ||
          index >= static_cast<int>(settings_->shortcut_bindings.size())) {
        return;
      }
      settings_->shortcut_bindings.erase(
          settings_->shortcut_bindings.begin() + index);
      changed_ = true;
      ReloadShortcutRows();
    });
    layout->addWidget(remove);

    shortcut_rows_layout_->addWidget(row);
    if(i+1<settings_->shortcut_bindings.size())
      shortcut_rows_layout_->addWidget(new SettingsHairLine(shortcut_rows_));
  }

  loading_shortcut_rows_ = false;
}

void SettingsDialog::BuildShortcutPage(QVBoxLayout* column) {
  AddSection(column, QString::fromUtf8("快捷键"));

  // 旧 settings.json 只有 BackKey / BossKey 这类标量，先折叠成列表，
  // 后面所有编辑都只改列表（与旧版 SettingsService.Normalize 一致）。
  MigrateLegacyShortcutBindings(settings_);

  shortcut_rows_ = new QWidget(column->parentWidget());
  shortcut_rows_layout_ = new QVBoxLayout(shortcut_rows_);
  shortcut_rows_layout_->setContentsMargins(0, 0, 0, 0);
  shortcut_rows_layout_->setSpacing(0);
  AddSectionWidget(column, shortcut_rows_, 4, 8);

  auto* add_button =
      new ElaPushButton(QString::fromUtf8("＋ 新增绑定"),
                        column->parentWidget());
  add_button->setMinimumWidth(120);
  add_button->setProperty("_grancypher_i18n_autosize", true);
  add_button->setProperty("skyboundPrimary", true);
  QObject::connect(add_button, &QAbstractButton::clicked, this, [this] {
    ShortcutBindingEntry entry;
    entry.action = shortcut_actions::kBack;
    settings_->shortcut_bindings.push_back(entry);
    changed_ = true;
    ReloadShortcutRows();
  });

  // 新增按钮靠右，跟行的删除按钮对齐；说明文字作为卡片脚注。
  auto* add_row = new QWidget(column->parentWidget());
  auto* add_layout = new QHBoxLayout(add_row);
  add_layout->setContentsMargins(0, 0, 0, 0);
  add_layout->addStretch(1);
  add_layout->addWidget(add_button);
  AddSectionWidget(column, add_row, 6, 8);

  ReloadShortcutRows();
}


// ===========================================================================
// 配置
// ===========================================================================

void SettingsDialog::LaunchProfile(const std::string& identity) {
  if (!QProcess::startDetached(QCoreApplication::applicationFilePath(),
          {QStringLiteral("--profile"), QString::fromStdString(identity),
           QStringLiteral("--new-window")},
          QCoreApplication::applicationDirPath())) {
    QMessageBox::warning(this, QString::fromUtf8("启动失败"),
                         QString::fromUtf8("无法启动此配置。"));
  }
}

void SettingsDialog::ShowProfileAction(const std::string& identity, const QString& action) {
  ShowPage(QString::fromUtf8("配置"));
  ReloadProfileList();
  for (int i = 0; i < profile_list_->count(); ++i) {
    auto* item = profile_list_->item(i);
    if (item->data(Qt::UserRole).toString().toStdString() == identity) {
      profile_list_->clearSelection();
      profile_list_->setCurrentItem(item);
      item->setSelected(true);
      break;
    }
  }
  if (!action.isEmpty()) {
    if (auto* button = findChild<QPushButton*>(QStringLiteral("profile-") + action))
      QTimer::singleShot(0, button, &QAbstractButton::click);
  }
}

void SettingsDialog::ChooseProfileDirectory() {
    const QString current = QString::fromStdWString(
        profiles_->ProfileDirectory(profile_name_).value());
    const QString selected = QFileDialog::getExistingDirectory(
        this, QString::fromUtf8("选择配置目录"), current,
        QFileDialog::ShowDirsOnly | QFileDialog::DontResolveSymlinks);
    if (selected.isEmpty()) {
      return;
    }
    if (QDir(selected) == QDir(current)) {
      QMessageBox::information(this, QString::fromUtf8("迁移配置"),
                               QString::fromUtf8("已经是当前目录。"));
      return;
    }
    ProfileRelocationMode mode = ProfileRelocationMode::kMove;
    const bool has_settings =
        QFileInfo::exists(QDir(selected).filePath(QString::fromUtf8(
            "settings.json")));
    if (has_settings) {
      mode = ProfileRelocationMode::kExisting;
    } else {
      QMessageBox choice(this);
      choice.setWindowTitle(QString::fromUtf8("迁移配置"));
      choice.setText(QString::fromUtf8("所选目录没有用户配置文件。"));
      choice.setInformativeText(QString::fromUtf8(
          "是否将当前配置和 Cookies 迁移到所选目录？"
          "选择「新建配置」会创建空白配置，不带入现有 Cookies。"));
      QPushButton* migrate = choice.addButton(
          QString::fromUtf8("迁移当前配置"), QMessageBox::AcceptRole);
      QPushButton* fresh = choice.addButton(QString::fromUtf8("新建配置"),
                                            QMessageBox::ActionRole);
      choice.addButton(QString::fromUtf8("取消"), QMessageBox::RejectRole);
      choice.exec();
      if (choice.clickedButton() == migrate) {
        mode = ProfileRelocationMode::kMove;
      } else if (choice.clickedButton() == fresh) {
        mode = ProfileRelocationMode::kNew;
      } else {
        return;
      }
    }
    std::string error;
    if (!profiles_->ScheduleRelocation(
            profile_name_, base::FilePath(selected.toStdWString()), mode,
            &error)) {
      QMessageBox::warning(this, QString::fromUtf8("迁移配置"),
                           QString::fromStdString(error));
      return;
    }
    LogApp("已安排配置目录迁移: " + profile_name_ + " → " +
           selected.toStdString());
    ReloadProfileList();

    const QMessageBox::StandardButton restart = QMessageBox::question(
        this, QString::fromUtf8("需要重新启动"),
        QString::fromUtf8(
            "目录迁移已安排。程序需要关闭后完成迁移，是否现在重启？"),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
    if (restart == QMessageBox::Yes) {
      // 旧版同样起一个辅助进程：它等本进程退出、租约释放后再复制，
      // 复制完直接退出。这里用 --migrate-data --wait-for-pid 复刻。
      const bool started = QProcess::startDetached(
          qApp->applicationFilePath(),
          {QString::fromUtf8("--profile"),
           QString::fromStdString(profile_name_),
           QString::fromUtf8("--migrate-data"),
           QString::fromUtf8("--wait-for-pid"),
           QString::number(QCoreApplication::applicationPid())});
      if (!started) {
        QMessageBox::warning(
            this, QString::fromUtf8("迁移配置"),
            QString::fromUtf8("无法启动迁移进程，下次启动程序时会自动完成。"));
        return;
      }
      qApp->quit();
    } else {
      QMessageBox::information(
          this, QString::fromUtf8("迁移配置"),
          QString::fromUtf8("迁移将在下次启动程序时自动完成。"));
    }
}

void SettingsDialog::BuildProfilePage(QVBoxLayout* column) {
  column->setContentsMargins(18, 10, 18, 12);
  column->setSpacing(8);
  auto* header = new QHBoxLayout;
  auto* title = new ElaText(QString::fromUtf8("账户配置"), 18, column->parentWidget());
  title->setIsBold(true);
  header->addWidget(title);
  header->addStretch(1);
  auto* create_button = new ElaPushButton(QString::fromUtf8("新建"), column->parentWidget());
  auto* refresh = new ElaPushButton(QString::fromUtf8("刷新"), column->parentWidget());
  create_button->setProperty("skyboundPrimary", true);
  create_button->setObjectName(QStringLiteral("profile-create"));
  create_button->setMinimumWidth(96);
  refresh->setMinimumWidth(72);
  header->addWidget(refresh);
  header->addWidget(create_button);
  column->addLayout(header);
  QObject::connect(refresh, &QAbstractButton::clicked, this, &SettingsDialog::ReloadProfileList);

  auto* card = new QFrame(column->parentWidget());
  card->setObjectName(QStringLiteral("ProfileListCard"));
  auto* contents = new QVBoxLayout(card);
  contents->setContentsMargins(8, 8, 8, 6);
  contents->setSpacing(6);
  auto* selection = new QHBoxLayout;
  profile_select_all_ = new ElaCheckBox(QString::fromUtf8("全选可删除项"), card);
  profile_select_all_->setTristate(true);
  selection->addWidget(profile_select_all_);
  selection->addStretch();
  profile_move_up_button_ =
      new ElaPushButton(QString::fromUtf8("上移"), card);
  profile_move_down_button_ =
      new ElaPushButton(QString::fromUtf8("下移"), card);
  selection->addWidget(profile_move_up_button_);
  selection->addWidget(profile_move_down_button_);
  contents->addLayout(selection);
  profile_list_ = new QListWidget(card);
  profile_list_->setObjectName(QStringLiteral("profileList"));
  profile_list_->setMinimumHeight(120);
  profile_list_->setFrameShape(QFrame::NoFrame);
  profile_list_->setStyleSheet(QStringLiteral("QListWidget{background:transparent;border:none;outline:none;}"));
  profile_list_->setItemDelegate(new ProfileRowDelegate(profile_list_));
  profile_list_->setSelectionMode(QAbstractItemView::SingleSelection);
  profile_list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
  profile_list_->setMouseTracking(true);
  contents->addWidget(profile_list_, 1);
  column->addWidget(card, 1);

  auto picked_item = [this]() -> QListWidgetItem* {
    const auto selected = profile_list_->selectedItems();
    return selected.isEmpty() ? profile_list_->currentItem() : selected.first();
  };
  auto move_profile = [this, picked_item](bool up) {
    auto* item = picked_item();
    if (!item) {
      return;
    }
    std::string error;
    if (!profiles_->MoveInDisplayOrder(
            item->data(Qt::UserRole).toString().toStdString(), up, &error)) {
      QMessageBox::warning(this, windowTitle(), Tr(error.c_str()));
      return;
    }
    ReloadProfileList();
    if (auto* moved = profile_list_->currentItem()) {
      profile_list_->scrollToItem(moved);
    }
  };
  QObject::connect(profile_move_up_button_, &QAbstractButton::clicked, this,
                   [move_profile] { move_profile(true); });
  QObject::connect(profile_move_down_button_, &QAbstractButton::clicked, this,
                   [move_profile] { move_profile(false); });
  auto* buttons = new QHBoxLayout;
  buttons->setSpacing(8);
  auto* launch_button = profile_launch_button_ = new ElaPushButton(QString::fromUtf8("启动此配置"), column->parentWidget());
  auto* rename_button = profile_rename_button_ = new ElaPushButton(QString::fromUtf8("重命名"), column->parentWidget());
  auto* delete_button = profile_delete_button_ = new ElaPushButton(QString::fromUtf8("删除所选"), column->parentWidget());
  auto* default_button = profile_default_button_ = new ElaPushButton(QString::fromUtf8("设为默认启动"), column->parentWidget());
  rename_button->setObjectName(QStringLiteral("profile-rename"));
  delete_button->setObjectName(QStringLiteral("profile-delete"));
  delete_button->setMinimumWidth(104);
  buttons->addWidget(delete_button);
  buttons->addStretch();
  for (auto* button : {launch_button, rename_button, default_button}) {
    button->setMinimumWidth(button == rename_button ? 88 : 112);
    buttons->addWidget(button);
  }
  column->addLayout(buttons);
  auto* protection = new ElaText(QString::fromUtf8("勾选后可批量删除；当前、运行中、默认启动及初始配置受保护。"), kHintPixelSize, column->parentWidget());
  protection->setTextStyle(ElaTextType::Caption);
  protection->setIsWrapAnywhere(true);
  column->addWidget(protection);
  profile_hint_ = new ElaText(QString(), kHintPixelSize, column->parentWidget());
  profile_hint_->setTextStyle(ElaTextType::Caption);
  profile_hint_->setWordWrap(false);
  profile_hint_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  column->addWidget(profile_hint_);
  QObject::connect(profile_list_, &QListWidget::itemSelectionChanged, this, &SettingsDialog::UpdateProfileActions);
  QObject::connect(profile_select_all_, &QCheckBox::checkStateChanged, this, [this](Qt::CheckState state) {
    for (int i = 0; i < profile_list_->count(); ++i)
      if (auto* check = ProfileDeleteCheck(profile_list_, profile_list_->item(i)); check && check->isEnabled()) {
        const QSignalBlocker block(check);
        check->setChecked(state != Qt::Unchecked);
      }
    UpdateProfileActions();
  });
  QObject::connect(launch_button, &QAbstractButton::clicked, this,
                   [this, picked_item] {
    if (auto* item = picked_item())
      LaunchProfile(item->data(Qt::UserRole).toString().toStdString());
  });
  QObject::connect(profile_list_, &QListWidget::itemDoubleClicked, this,
                   [this](QListWidgetItem* item) {
    LaunchProfile(item->data(Qt::UserRole).toString().toStdString());
  });

  QObject::connect(create_button, &QAbstractButton::clicked, this, [this] {
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, QString::fromUtf8("新建配置"),
        QString::fromUtf8("配置名（最多 48 字符，不能重名）：\n"
                          "新配置使用独立 Cookies，默认共享缓存，不复制当前登录资料。"),
        QLineEdit::Normal, QString(), &ok);
    if (!ok || name.trimmed().isEmpty()) {
      return;
    }
    std::string error;
    const auto created = profiles_->CreateNamedProfile(
        name.trimmed().toStdString(), settings_->language, &error);
    if (!created.has_value()) {
      QMessageBox::warning(this, QString::fromUtf8("新建失败"),
                           QString::fromStdString(error));
      return;
    }
    ReloadProfileList();
    LaunchProfile(*created);
  });

  QObject::connect(rename_button, &QAbstractButton::clicked, this,
                   [this, picked_item] {
    QListWidgetItem* item = picked_item();
    if (item == nullptr) {
      return;
    }
    const std::string identity = item->data(Qt::UserRole).toString().toStdString();
    const QString current = QString::fromStdString(
        profiles_->DisplayName(identity).value_or(identity));
    bool ok = false;
    const QString name = QInputDialog::getText(
        this, QString::fromUtf8("重命名配置"),
        QString::fromUtf8("新的显示名："), QLineEdit::Normal, current, &ok);
    if (!ok || name.trimmed().isEmpty() || name == current) {
      return;
    }
    std::string error;
    if (!profiles_->Rename(identity, name.trimmed().toStdString(), &error)) {
      QMessageBox::warning(this, QString::fromUtf8("重命名失败"),
                           QString::fromStdString(error));
      return;
    }
    ReloadProfileList();
  });

  QObject::connect(delete_button, &QAbstractButton::clicked, this, [this] {
    QList<QListWidgetItem*> selected;
    for (int i = 0; i < profile_list_->count(); ++i) {
      auto* item = profile_list_->item(i);
      if (auto* check = ProfileDeleteCheck(profile_list_, item); check && check->isChecked()) selected.push_back(item);
    }
    if (selected.isEmpty()) return;
    std::vector<std::pair<std::string, bool>> targets;
    QStringList labels;
    const std::string startup = profiles_->StartupProfileName();
    for (auto* item : selected) {
      const auto id = item->data(Qt::UserRole).toString().toStdString();
      if (id == profile_name_ || id == ProfileManager::kDefaultProfile ||
          id == startup || profiles_->IsInUse(id)) {
        QMessageBox::information(this, QString::fromUtf8("不能删除"),
            QString::fromUtf8("当前、运行中、默认启动和初始配置不能删除。"));
        return;
      }
      // Snapshot sharing for the entire batch before deleting anything.
      targets.emplace_back(id, profiles_->IsCacheShared(id));
      labels << QString::fromStdString(profiles_->DisplayName(id).value_or(id));
    }
    QMessageBox confirmation(QMessageBox::Warning, QString::fromUtf8("删除所选配置？"),
        QString::fromUtf8("将永久删除所选配置的资料目录和 Cookies，无法恢复。共享缓存将保留。\n\n") +
            labels.join(QStringLiteral("\n")), QMessageBox::Yes | QMessageBox::No, this);
    confirmation.setDefaultButton(QMessageBox::No);
    auto* cache = new QCheckBox(QString::fromUtf8("同时删除所选配置独占的缓存文件夹"), &confirmation);
    confirmation.setCheckBox(cache);
    if (confirmation.exec() != QMessageBox::Yes) return;
    QStringList failures;
    for (const auto& [id, shared] : targets) {
      std::string error;
      // Core checks the lease and default selection again at execution time.
      if (!profiles_->Delete(id, cache->isChecked() && !shared, &error))
        failures << QString::fromStdString(profiles_->DisplayName(id).value_or(id) + ": " + error);
      else LogApp("已删除配置: " + id);
    }
    ReloadProfileList();
    if (!failures.isEmpty()) QMessageBox::warning(this, QString::fromUtf8("删除失败"),
                                                 failures.join(QStringLiteral("\n")));
  });

  QObject::connect(default_button, &QAbstractButton::clicked, this,
                   [this, picked_item] {
    QListWidgetItem* item = picked_item();
    if (item == nullptr) {
      return;
    }
    const std::string identity = item->data(Qt::UserRole).toString().toStdString();
    std::string error;
    if (!profiles_->SetStartupProfile(identity, &error)) {
      QMessageBox::warning(this, QString::fromUtf8("设置失败"),
                           QString::fromStdString(error));
      return;
    }
    ReloadProfileList();
  });

  ReloadProfileList();
}

void SettingsDialog::ReloadProfileList() {
  if (!profile_list_) return;
  QString selected_id;
  if (const auto picked = profile_list_->selectedItems(); !picked.isEmpty())
    selected_id = picked.first()->data(Qt::UserRole).toString();
  std::vector<QString> checked;
  for (int i = 0; i < profile_list_->count(); ++i) {
    auto* item = profile_list_->item(i);
    if (auto* check = ProfileDeleteCheck(profile_list_, item); check && check->isChecked())
      checked.push_back(item->data(Qt::UserRole).toString());
  }
  const QSignalBlocker block(profile_list_);
  profile_list_->setProperty("_grancypher_i18n_profile_rows", true);
  profile_list_->clear();
  const std::string startup = profiles_->StartupProfileName();
  for (const auto& id : profiles_->ListInDisplayOrder()) {
    const QString name = QString::fromStdString(profiles_->DisplayName(id).value_or(id));
    const bool running = profiles_->IsInUse(id);
    const bool deletable = id != profile_name_ && id != ProfileManager::kDefaultProfile && id != startup && !running;
    QStringList marks;
    if (id == profile_name_) marks << QString::fromUtf8("当前");
    if (id == startup) marks << QString::fromUtf8("默认启动");
    if (running) marks << QString::fromUtf8("运行中");
    if (profiles_->PendingRelocation(id)) marks << QString::fromUtf8("待迁移");
    const QString accessible = name + (marks.isEmpty() ? QString() : QStringLiteral("  (") + marks.join(QStringLiteral(" · ")) + ")");
    auto* item = new QListWidgetItem(accessible, profile_list_);
    // Preserve the user name separately from translatable status badges.
    item->setData(Qt::UserRole + 100, QStringList{name} + marks);
    item->setData(Qt::UserRole, QString::fromStdString(id));
    item->setSizeHint(QSize(0, kProfileRowHeight));
    auto* holder = new QWidget(profile_list_);
    holder->setAutoFillBackground(false);
    auto* row = new QHBoxLayout(holder);
    row->setContentsMargins(10, 5, 10, 5);
    row->setSpacing(8);
    auto* check = new ElaCheckBox(holder);
    check->setObjectName(QStringLiteral("profile-delete-check"));
    check->setAccessibleName(QString::fromUtf8("选择 %1 用于删除").arg(name));
    check->setFixedWidth(22);
    check->setEnabled(deletable);
    check->setToolTip(deletable ? QString::fromUtf8("勾选此配置以批量删除") : QString::fromUtf8("此配置受保护，不能删除。"));
    check->setChecked(deletable && std::find(checked.begin(), checked.end(), QString::fromStdString(id)) != checked.end());
    row->addWidget(check);
    auto* avatar = new QLabel(holder);
    avatar->setFixedSize(28, 28);
    QPixmap image(qRound(18 * devicePixelRatioF()), qRound(18 * devicePixelRatioF()));
    image.setDevicePixelRatio(devicePixelRatioF()); image.fill(Qt::transparent);
    { QPainter painter(&image); ElaFluentIcon::PaintLegacyTool(painter, ElaIconType::AddressCard, QRectF(1, 1, 16, 16), ui::Role(ElaThemeType::PrimaryNormal)); }
    avatar->setPixmap(image);
    avatar->setAlignment(Qt::AlignCenter);
    avatar->setAttribute(Qt::WA_TransparentForMouseEvents);
    avatar->setStyleSheet(QStringLiteral("QLabel{background:%1;border-radius:6px;}").arg(Tint(ui::Role(ElaThemeType::PrimaryNormal), 20)));
    row->addWidget(avatar);
    auto* text = new QVBoxLayout;
    text->setSpacing(1);
    auto* heading = new QHBoxLayout;
    heading->setSpacing(4);
    heading->addWidget(new ProfileElidedText(name, true, holder));
    for (const auto& mark : marks) {
      auto* badge = new QLabel(mark, holder);
      badge->setAttribute(Qt::WA_TransparentForMouseEvents);
      badge->setStyleSheet(QStringLiteral("QLabel{color:%1;background:%2;border-radius:3px;padding:1px 5px;font-size:10px;}")
          .arg(ui::Role(ElaThemeType::BasicText).name(), Tint(ui::Role(ElaThemeType::PrimaryNormal), 24)));
      heading->addWidget(badge);
    }
    heading->addStretch(1);
    text->addLayout(heading);
    const QString profile_directory =
        QString::fromStdWString(profiles_->ProfileDirectory(id).value());
    const QString folder_name = QFileInfo(profile_directory).fileName();
    auto* folder_label = new ProfileElidedText(
        folder_name.isEmpty() ? QDir::toNativeSeparators(profile_directory)
                              : folder_name,
        false, holder);
    folder_label->setToolTip(QDir::toNativeSeparators(profile_directory));
    text->addWidget(folder_label);
    row->addLayout(text, 1);
    auto* shortcut_button =
        new ElaPushButton(QString::fromUtf8("添加到桌面"), holder);
    shortcut_button->setObjectName(QStringLiteral("profile-desktop-shortcut"));
    shortcut_button->setProperty("_grancypher_i18n_autosize", true);
    shortcut_button->setToolTip(
        QString::fromUtf8("在桌面创建“Grancypher - %1”快捷方式").arg(name));
    row->addWidget(shortcut_button);
    QObject::connect(shortcut_button, &QAbstractButton::clicked, this,
                     [this, id, name] {
      QString path;
      QString error;
      if (!CreateDesktopProfileShortcut(name, id, &path, &error)) {
        QMessageBox::warning(this, QString::fromUtf8("添加到桌面"), error);
        return;
      }
      LogApp("已创建桌面快捷方式: " + path.toStdString());
      QMessageBox::information(
          this, QString::fromUtf8("添加到桌面"),
          QString::fromUtf8("已在桌面创建快捷方式：\n%1").arg(path));
    });
    auto* folder_button =
        new ElaPushButton(QString::fromUtf8("打开配置文件夹"), holder);
    folder_button->setObjectName(QStringLiteral("profile-open-folder"));
    folder_button->setProperty("_grancypher_i18n_autosize", true);
    folder_button->setToolTip(profile_directory);
    row->addWidget(folder_button);
    QObject::connect(folder_button, &QAbstractButton::clicked, this,
                     [this, id] {
      const QString directory =
          QString::fromStdWString(profiles_->ProfileDirectory(id).value());
      if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) {
        QMessageBox::warning(
            this, QString::fromUtf8("打开配置文件夹"),
            QString::fromUtf8("无法打开配置文件夹：\n%1").arg(directory));
      }
    });
    profile_list_->setItemWidget(item, holder);
    QObject::connect(check, &QCheckBox::toggled, this, [this] { UpdateProfileActions(); });
    if (QString::fromStdString(id) == selected_id || (selected_id.isEmpty() && id == profile_name_))
      profile_list_->setCurrentItem(item);
  }
  if (!profile_list_->currentItem() && profile_list_->count()) profile_list_->setCurrentRow(0);
  if (profile_hint_) {
    const auto path = QString::fromStdWString(profiles_->ProfileRoot().value());
    const QString folder_name = QFileInfo(path).fileName();
    profile_hint_->setText(QString::fromUtf8("数据目录：%1")
                               .arg(folder_name.isEmpty() ? path : folder_name));
    profile_hint_->setToolTip(path);
  }
  if (auto* card = findChild<QFrame*>(QStringLiteral("ProfileListCard"))) {
    QColor fill = ui::Role(ElaThemeType::BasicBase);
    if (ui::MaterialActive(this)) fill.setAlpha(ui::LayerAlpha(ui::SurfaceLayer::kCard));
    card->setStyleSheet(QStringLiteral("QFrame#ProfileListCard{background:%1;border:1px solid %2;border-radius:10px;}")
        .arg(fill.name(QColor::HexArgb), Tint(ui::Role(ElaThemeType::BasicBorder), 130)));
  }
  UpdateProfileActions();
  ApplyUiLocalization(profile_list_);
}

void SettingsDialog::UpdateProfileActions() {
  if (!profile_list_ || !profile_select_all_) return;
  int eligible = 0, checked = 0;
  for (int i = 0; i < profile_list_->count(); ++i)
    if (auto* check = ProfileDeleteCheck(profile_list_, profile_list_->item(i)); check && check->isEnabled()) {
      ++eligible;
      if (check->isChecked()) ++checked;
    }
  const QSignalBlocker block(profile_select_all_);
  profile_select_all_->setEnabled(eligible > 0);
  profile_select_all_->setCheckState(checked == 0 ? Qt::Unchecked : checked == eligible ? Qt::Checked : Qt::PartiallyChecked);
  profile_delete_button_->setEnabled(checked > 0);
  const auto selected = profile_list_->selectedItems();
  auto* item = selected.isEmpty() ? profile_list_->currentItem() : selected.first();
  const int row = item ? profile_list_->row(item) : -1;
  profile_move_up_button_->setEnabled(row > 0);
  profile_move_down_button_->setEnabled(
      row >= 0 && row + 1 < profile_list_->count());
  profile_launch_button_->setEnabled(item != nullptr);
  profile_rename_button_->setEnabled(item != nullptr);
  profile_default_button_->setEnabled(item && item->data(Qt::UserRole).toString().toStdString() != profiles_->StartupProfileName());
}

// ===========================================================================
// 书签
// ===========================================================================

void SettingsDialog::BuildBookmarkPage(QVBoxLayout* column) {
  AddSection(column, QString::fromUtf8("书签栏"));

  // 顺序与 BookmarkBarMode 枚举一致：Integrated / Floating / Top / Bottom。
  AddCombo(column, QString::fromUtf8("书签栏形态"), QString(),
           {QString::fromUtf8("内嵌（侧栏菜单）"), QString::fromUtf8("悬浮窗"),
            QString::fromUtf8("窗口顶部"), QString::fromUtf8("窗口底部")},
           reinterpret_cast<int*>(&settings_->bookmark_bar_mode));

  AddCombo(column, QString::fromUtf8("顶部/底部栏显示"), QString(),
           {QString::fromUtf8("仅图标"), QString::fromUtf8("图标 + 标题")},
           reinterpret_cast<int*>(&settings_->bookmark_embedded_display));

  AddSpin(column, QString::fromUtf8("顶部/底部栏最多行数"), QString(), 1, 3,
          1, &settings_->bookmark_embedded_max_rows);

  AddRange(column, QString::fromUtf8("书签栏缩放"), QString(),
           0.75, 2.0, 0.05, &settings_->bookmark_bar_scale);

  AddToggle(column, QString::fromUtf8("允许拖动排序"), QString(),
            &settings_->bookmark_drag_reorder_enabled);

  AddSection(column, QString::fromUtf8("悬浮窗"));

  AddCombo(column, QString::fromUtf8("显示方式"), QString(),
           {QString::fromUtf8("紧凑（悬停展开）"), QString::fromUtf8("完整（图标 + 标题）"), Tr("仅图标")},
           reinterpret_cast<int*>(&settings_->bookmark_float_display));

  AddCombo(column, QString::fromUtf8("贴在主窗口哪一侧"), QString(),
           {QString::fromUtf8("反向"), QString::fromUtf8("左侧"),
            QString::fromUtf8("右侧")},
           reinterpret_cast<int*>(&settings_->bookmark_float_side));

  AddToggle(column, QString::fromUtf8("贴边吸附"), QString(),
            &settings_->bookmark_float_docked);

  AddToggle(column, Tr("跟随主窗口移动"), QString(),
            &settings_->bookmark_float_follow_owner);

  AddToggle(column, QString::fromUtf8("那一侧放不下时自动换边"), QString(),
            &settings_->auto_flip_docked_panels);

  AddToggle(column, QString::fromUtf8("显示拖动把手"), QString(),
            &settings_->bookmark_float_drag_handle_enabled);

  AddToggle(column, QString::fromUtf8("把手放在顶部"), QString(),
            &settings_->bookmark_float_drag_handle_on_top);

  AddPercent(column, QString::fromUtf8("悬浮窗背景透明度"), QString(),
             &settings_->bookmark_float_surface_transparency);

  // 旧版设置页没有「完整宽度 / 图标宽度」两项：宽度靠面板右侧拖动改，
  // 图标态宽度恒为 44×缩放。这里不额外暴露，保持与旧版一致。
  // 书签的增删改统一走书签管理器（竖栏星标 → 管理书签），设置页不再重复
  // 放一份列表和按钮。
}

// ===========================================================================
// 数据：备份与还原（E6）
// ===========================================================================

void SettingsDialog::BuildDataPage(QVBoxLayout* column) {
  if (profiles_ != nullptr) {
    AddSection(column, QString::fromUtf8("配置目录"));
    auto* relocate = new ElaPushButton(QString::fromUtf8("更改目录…"), column->parentWidget());
    AddRow(column, QString::fromUtf8("当前配置资料"),
           QString::fromStdWString(profiles_->ProfileDirectory(profile_name_).value()), relocate);
    QObject::connect(relocate, &QAbstractButton::clicked, this,
                     &SettingsDialog::ChooseProfileDirectory);
  }
  // ---- 缓存面板 ----
  //
  // 旧版这一块还有运行期 / 累计命中统计，那是 WebView2 的指标，CEF 没有
  // 等价数据源。这里只报能如实拿到的：缓存目录、文件数、占用、磁盘剩余、
  // 扫到的缓存分类，外加「强制刷新」和「体检」。
  // E5：内核磁盘缓存和托管资源都在独立缓存目录里，不再是配置目录。
  QString cache_directory;
  QString default_cache_directory;
  if (profiles_ != nullptr) {
    cache_directory = QString::fromStdWString(
        profiles_->CacheDirectory(profile_name_).value());
    default_cache_directory = QString::fromStdWString(
        profiles_->data_directory().AppendASCII("Cache").value());
    // 有未完成的搬移时显示目标目录：用户改完还没重启，应该看到自己选的位置。
    if (const auto pending =
            profiles_->ReadLocation(profile_name_).pending_cache_target) {
      cache_directory = QString::fromStdString(*pending);
    }
  }

  auto describe = [](const QString& directory,
                     const grancypher::CacheInfo& info) {
    if (!info.exists) {
      return QString::fromUtf8(
                 "缓存目录：%1\n还没有创建，首次启动内核时会自动生成。")
          .arg(WrapFriendlyPath(directory));
    }
    const QString free =
        info.free_bytes > 0 ? FormatByteSize(info.free_bytes)
                            : QString::fromUtf8("未知");
    QString text =
        QString::fromUtf8("缓存目录：%1\n%2 个文件，占用 %3；所在磁盘剩余 %4。")
            .arg(WrapFriendlyPath(QString::fromStdString(info.directory)))
            .arg(info.file_count)
            .arg(FormatByteSize(info.total_bytes))
            .arg(free);
    if (info.categories.empty()) {
      text += QString::fromUtf8("\n还没有缓存数据。");
    } else {
      QStringList names;
      for (const std::string& name : info.categories) {
        names << QString::fromStdString(name);
      }
      text += QString::fromUtf8("\n分类：%1").arg(names.join(" / "));
    }
    return text;
  };

  // 缓存目录可能有上万个文件，统计放后台线程；结果回到 UI 线程再写控件。
  // 对话框可能先被关掉，用 QPointer 挡住已经销毁的 this。
  auto measure_async =
      [this](const QString& directory,
             std::function<void(const grancypher::CacheInfo&)> on_done) {
        const std::string utf8 = directory.toStdString();
        QPointer<SettingsDialog> self(this);
        std::thread([self, utf8, on_done = std::move(on_done)] {
          const grancypher::CacheInfo info = grancypher::MeasureCache(utf8);
          QMetaObject::invokeMethod(
              qApp,
              [self, info, on_done] {
                if (self != nullptr) {
                  on_done(info);
                }
              },
              Qt::QueuedConnection);
        }).detach();
      };

  auto refresh_stats = [this, cache_directory, describe, measure_async] {
    if (cache_stats_ == nullptr) {
      return;
    }
    if (cache_directory.isEmpty()) {
      cache_stats_->setText(QString::fromUtf8("取不到当前缓存目录。"));
      return;
    }
    cache_stats_->setText(QString::fromUtf8("正在统计缓存…"));
    measure_async(cache_directory,
                  [this, cache_directory, describe](
                      const grancypher::CacheInfo& info) {
                    if (cache_stats_ != nullptr) {
                      cache_stats_->setText(describe(cache_directory, info));
                    }
                  });
  };

  auto make_row = [](QWidget* parent,
                     std::initializer_list<QPushButton*> buttons) {
    auto* box = new QWidget(parent);
    // 两列网格：缓存面板有四个按钮，英文文案比中文长，一行排不下会撑出
    // 横向滚动条；两行两列在两种语言下都放得开。
    auto* row = new QGridLayout(box);
    row->setContentsMargins(0, 0, 0, 0);
    row->setHorizontalSpacing(6);
    row->setVerticalSpacing(6);
    int index = 0;
    for (QPushButton* button : buttons) {
      // 中文标签比「备份…」长，84 会把「清除全部数据」压成省略号。
      button->setMinimumWidth(
          std::max(84, button->fontMetrics().horizontalAdvance(button->text()) +
                           36));
      // 翻译后文案长度会变，宽度交给本地化层按当前语言重算。
      button->setProperty("_grancypher_i18n_autosize", true);
      row->addWidget(button, index / 2, index % 2);
      ++index;
    }
    // 空出第三列吸收剩余宽度，按钮靠左排。
    row->setColumnStretch(2, 1);
    return box;
  };

  AddSection(column, QString::fromUtf8("缓存"));

  const bool pending_cache_copy =
      profiles_ != nullptr &&
      profiles_->ReadLocation(profile_name_).pending_cache_target.has_value();
  auto describe_location = [](const QString& directory,
                              const QString& default_directory,
                              bool pending) {
    QString text = QString::fromUtf8("缓存位置：%1")
                       .arg(WrapFriendlyPath(directory));
    if (!default_directory.isEmpty() &&
        QDir::cleanPath(directory).compare(
            QDir::cleanPath(default_directory), Qt::CaseInsensitive) == 0) {
      text += QString::fromUtf8("（默认）");
    }
    if (pending) {
      text += QString::fromUtf8(
          "\n重启后切换到该目录；旧缓存会在关闭程序后复制过来。");
    }
    return text;
  };
  cache_location_ = new ElaText(
      describe_location(cache_directory, default_cache_directory,
                        pending_cache_copy),
      kHintPixelSize, column->parentWidget());
  cache_location_->setTextStyle(ElaTextType::Caption);
  cache_location_->setIsWrapAnywhere(true);
  AddSectionWidget(column, cache_location_, 6, 2);

  cache_stats_ = new ElaText(QString::fromUtf8("正在统计缓存…"),
                             kHintPixelSize, column->parentWidget());
  cache_stats_->setTextStyle(ElaTextType::Caption);
  cache_stats_->setIsWrapAnywhere(true);
  AddSectionWidget(column, cache_stats_, 6, 4);

  auto* refresh_button =
      new ElaPushButton(QString::fromUtf8("刷新统计"), column->parentWidget());
  auto* open_button =
      new ElaPushButton(QString::fromUtf8("打开缓存目录"), column->parentWidget());
  auto* check_button =
      new ElaPushButton(QString::fromUtf8("体检缓存"), column->parentWidget());
  auto* reload_button = new ElaPushButton(
      QString::fromUtf8("更新缓存 / 强制刷新"), column->parentWidget());
  auto* change_location_button = new ElaPushButton(
      QString::fromUtf8("更改缓存目录…"), column->parentWidget());
  change_location_button->setObjectName("cache-change-location");
  auto* default_location_button = new ElaPushButton(
      QString::fromUtf8("恢复默认目录"), column->parentWidget());
  default_location_button->setObjectName("cache-default-location");
  AddSectionWidget(
      column,
      make_row(column->parentWidget(),
               {refresh_button, open_button, check_button, reload_button,
                change_location_button, default_location_button}),
      4, 4);

  cache_status_ = new ElaText(QString::fromUtf8("还没有执行缓存操作。"),
                              kHintPixelSize, column->parentWidget());
  cache_status_->setTextStyle(ElaTextType::Caption);
  cache_status_->setIsWrapAnywhere(true);
  AddSectionWidget(column, cache_status_, 4, 10);

  // E5：更改缓存目录。与「配置目录迁移」不同，这里只动缓存（内核磁盘缓存 +
  // 托管资源），登录状态和配置不跟着走；改完必须重启，并让用户三选一：
  // 迁移旧缓存 / 不迁移 / 取消。
  auto choose_cache_directory =
      [this, describe_location,
       default_cache_directory](const QString& target) {
        if (profiles_ == nullptr) {
          return;
        }
        const QString current = QString::fromStdWString(
            profiles_->CacheDirectory(profile_name_).value());
        const QString selected = QDir::toNativeSeparators(
            QDir::cleanPath(QDir::fromNativeSeparators(target)));
        auto reject = [this](const QString& text) {
          QMessageBox::warning(this, QString::fromUtf8("更改缓存目录"), text);
        };
        if (selected.isEmpty() || !QDir(selected).isAbsolute()) {
          reject(QString::fromUtf8("请选择完整的绝对路径。"));
          return;
        }
        if (QDir(selected).isRoot() || selected.startsWith(QStringLiteral("\\\\"))) {
          reject(QString::fromUtf8(
              "请选择本机磁盘上的普通文件夹，不能直接使用磁盘根目录或网络目录。"));
          return;
        }
        if (!QFileInfo(QFileInfo(selected).absolutePath()).isDir()) {
          reject(QString::fromUtf8("保存目录的上级文件夹不存在。"));
          return;
        }
        if (QDir::cleanPath(selected).compare(QDir::cleanPath(current),
                                              Qt::CaseInsensitive) == 0) {
          if (cache_status_ != nullptr) {
            cache_status_->setText(QString::fromUtf8("已经是当前缓存目录。"));
          }
          return;
        }
        const auto overlaps = [](const QString& a, const QString& b) {
          const QString left = QDir::cleanPath(a);
          const QString right = QDir::cleanPath(b);
          return left.compare(right, Qt::CaseInsensitive) == 0 ||
                 left.startsWith(right + '/', Qt::CaseInsensitive) ||
                 right.startsWith(left + '/', Qt::CaseInsensitive);
        };
        if (overlaps(selected, QString::fromStdWString(
                                   profiles_->ProfileDirectory(profile_name_)
                                       .value()))) {
          reject(QString::fromUtf8("用户配置目录与缓存目录不能重叠。"));
          return;
        }
        if (overlaps(selected, QString::fromStdWString(
                                   profiles_->CookiesDirectory(profile_name_)
                                       .value()))) {
          reject(QString::fromUtf8(
              "Cookies 目录与缓存目录必须彼此独立，不能相同或互相包含。"));
          return;
        }

        QMessageBox choice(this);
        choice.setWindowTitle(QString::fromUtf8("更改缓存目录"));
        choice.setText(QString::fromUtf8("新的缓存目录：\n%1")
                           .arg(WrapFriendlyPath(selected)));
        choice.setInformativeText(QString::fromUtf8(
            "是否把现有缓存复制到新目录？复制可能需要一些时间；"
            "选择「不迁移」则从空缓存开始。两者都需要重启程序。"));
        QPushButton* migrate =
            choice.addButton(QString::fromUtf8("迁移缓存"),
                             QMessageBox::AcceptRole);
        QPushButton* discard =
            choice.addButton(QString::fromUtf8("不迁移"),
                             QMessageBox::ActionRole);
        choice.addButton(QString::fromUtf8("取消"), QMessageBox::RejectRole);
        choice.exec();
        const QString stored =
            QDir::cleanPath(selected).compare(
                QDir::cleanPath(default_cache_directory),
                Qt::CaseInsensitive) == 0
                ? QString()
                : selected;

        if (choice.clickedButton() == migrate) {
          std::string error;
          if (!profiles_->ScheduleCacheCopy(
                  profile_name_, base::FilePath(current.toStdWString()),
                  base::FilePath(selected.toStdWString()), &error)) {
            reject(QString::fromStdString(error));
            return;
          }
          // settings 里的 CacheDirectory 先不动：复制完成后由 --migrate-data
          // 进程写新路径。这样即使复制失败，下次启动也不会先落到空目录。
          changed_ = true;
          restart_required_ = true;
          if (cache_location_ != nullptr) {
            cache_location_->setText(
                describe_location(selected, default_cache_directory, true));
          }
          if (cache_status_ != nullptr) {
            cache_status_->setText(QString::fromUtf8(
                "已安排复制缓存；关闭程序后自动完成，重启后使用新目录。"));
          }
          const bool started = QProcess::startDetached(
              qApp->applicationFilePath(),
              {QString::fromUtf8("--profile"),
               QString::fromStdString(profile_name_),
               QString::fromUtf8("--migrate-data"),
               QString::fromUtf8("--wait-for-pid"),
               QString::number(QCoreApplication::applicationPid())});
          if (!started && cache_status_ != nullptr) {
            cache_status_->setText(QString::fromUtf8(
                "已安排复制缓存；迁移进程未能启动，下次启动程序时会自动完成。"));
          }
        } else if (choice.clickedButton() == discard) {
          profiles_->CancelCacheCopy(profile_name_);
          // 空字符串表示默认目录（旧版契约），避免把机器路径写进配置。
          settings_->cache_directory = stored.toStdString();
          changed_ = true;
          restart_required_ = true;
          if (cache_location_ != nullptr) {
            cache_location_->setText(
                describe_location(selected, default_cache_directory, false));
          }
          if (cache_status_ != nullptr) {
            cache_status_->setText(QString::fromUtf8(
                "缓存目录将在重启后切换；旧缓存保持原样。"));
          }
        }
      };

  QObject::connect(refresh_button, &QAbstractButton::clicked, this,
                   [refresh_stats] { refresh_stats(); });

  QObject::connect(change_location_button, &QAbstractButton::clicked, this,
                   [this, cache_directory, choose_cache_directory] {
                     const QString selected = QFileDialog::getExistingDirectory(
                         this, QString::fromUtf8("选择缓存目录"), cache_directory,
                         QFileDialog::ShowDirsOnly |
                             QFileDialog::DontResolveSymlinks);
                     if (!selected.isEmpty()) {
                       choose_cache_directory(selected);
                     }
                   });
  QObject::connect(default_location_button, &QAbstractButton::clicked, this,
                   [default_cache_directory, choose_cache_directory] {
                     choose_cache_directory(default_cache_directory);
                   });

  QObject::connect(open_button, &QAbstractButton::clicked, this,
                   [this, cache_directory] {
                     if (cache_directory.isEmpty()) {
                       if (cache_status_ != nullptr) {
                         cache_status_->setText(
                             QString::fromUtf8("取不到当前缓存目录。"));
                       }
                       return;
                     }
                     QDesktopServices::openUrl(
                         QUrl::fromLocalFile(cache_directory));
                     if (cache_status_ != nullptr) {
                       cache_status_->setText(QString::fromUtf8(
                           "已在资源管理器中打开缓存目录"
                           "（内核缓存在 Default 下，托管资源在 ManagedResources 下）。"));
                     }
                   });

  QObject::connect(
      check_button, &QAbstractButton::clicked, this,
      [this, cache_directory, describe, measure_async] {
        if (cache_status_ == nullptr) {
          return;
        }
        if (cache_directory.isEmpty()) {
          cache_status_->setText(QString::fromUtf8("取不到当前缓存目录，无法体检。"));
          return;
        }
        cache_status_->setText(QString::fromUtf8("正在体检缓存…"));
        measure_async(
            cache_directory,
            [this, cache_directory, describe](const grancypher::CacheInfo& info) {
              if (cache_stats_ != nullptr) {
                cache_stats_->setText(describe(cache_directory, info));
              }
              if (cache_status_ == nullptr) {
                return;
              }
              if (!info.exists) {
                cache_status_->setText(QString::fromUtf8(
                    "缓存目录不存在，会在下次启动内核时重建。"));
                return;
              }
              if (info.file_count == 0) {
                cache_status_->setText(QString::fromUtf8(
                    "缓存目录是空的（可能刚清过），下次加载会重新写入。"));
                return;
              }
              QString text =
                  QString::fromUtf8("缓存可读：%1 个文件，共 %2。")
                      .arg(info.file_count)
                      .arg(FormatByteSize(info.total_bytes));
              bool has_gpu_cache = false;
              for (const std::string& name : info.categories) {
                has_gpu_cache = has_gpu_cache || name == "GPUCache";
              }
              if (!has_gpu_cache) {
                text += QString::fromUtf8(
                    " 没有 GPUCache，通常是没启用 GPU 加速，不算错误。");
              }
              cache_status_->setText(text);
            });
      });

  QObject::connect(reload_button, &QAbstractButton::clicked, this, [this] {
    CefRefPtr<CefBrowser> browser = CurrentBrowser();
    if (browser == nullptr || browser->GetMainFrame() == nullptr) {
      if (cache_status_ != nullptr) {
        cache_status_->setText(QString::fromUtf8("内核还没就绪，无法刷新。"));
      }
      return;
    }
    // 30 秒刷新窗口：这期间的请求绕过托管缓存，新响应会覆盖旧条目。
    grancypher::BeginManagedCacheRefresh();
    browser->ReloadIgnoreCache();
    if (cache_status_ != nullptr) {
      cache_status_->setText(
          QString::fromUtf8("已让当前游戏窗口绕过缓存重新加载。"));
    }
  });

  // ---- 托管资源缓存（I1-I8）----
  //
  // 与上面的内核 HTTP 缓存是两套东西：这里是游戏静态资源的正文缓存，
  // 命中和写入都按旧版 GbfResourceCacheService 的规则来。
  AddSection(column, QString::fromUtf8("托管资源缓存"));

  managed_cache_stats_ =
      new ElaText(QString::fromUtf8("正在统计托管缓存…"), kHintPixelSize,
                  column->parentWidget());
  managed_cache_stats_->setTextStyle(ElaTextType::Caption);
  managed_cache_stats_->setIsWrapAnywhere(true);
  AddSectionWidget(column, managed_cache_stats_, 6, 4);

  auto* managed_refresh = new ElaPushButton(
      QString::fromUtf8("刷新统计"), column->parentWidget());
  auto* managed_open = new ElaPushButton(
      QString::fromUtf8("打开缓存目录"), column->parentWidget());
  auto* managed_check = new ElaPushButton(
      QString::fromUtf8("体检托管缓存"), column->parentWidget());
  AddSectionWidget(
      column,
      make_row(column->parentWidget(),
               {managed_refresh, managed_open, managed_check}),
      4, 10);

  auto describe_managed = [](const ManagedCacheDashboard& dashboard) {
    auto ratio = [](const ManagedCacheStatistics& stats) {
      const int64_t total = stats.hits + stats.misses;
      if (total <= 0) {
        return QString::fromUtf8("—");
      }
      return QString::number(100.0 * static_cast<double>(stats.hits) /
                                 static_cast<double>(total),
                             'f', 1) +
             QStringLiteral("%");
    };
    auto size_of = [](int64_t bytes) {
      return FormatByteSize(static_cast<std::uint64_t>(bytes < 0 ? 0 : bytes));
    };

    if (!dashboard.enabled) {
      return QString::fromUtf8(
          "托管缓存当前已关闭（网络页的「本地资源缓存」）。");
    }
    QString text;
    text += QString::fromUtf8("%1 个条目，占用 %2；所在磁盘剩余 %3。")
                .arg(dashboard.file_count)
                .arg(size_of(dashboard.total_bytes))
                .arg(dashboard.disk.measurement_available
                         ? size_of(dashboard.disk.available_bytes)
                         : QString::fromUtf8("未知"));
    text += QString::fromUtf8(
                "\n会话：命中 %1 / 未命中 %2（命中率 %3），写入 %4 次 %5，"
                "已从缓存送出 %6。")
                .arg(dashboard.session.hits)
                .arg(dashboard.session.misses)
                .arg(ratio(dashboard.session))
                .arg(dashboard.session.writes)
                .arg(size_of(dashboard.session.bytes_written))
                .arg(size_of(dashboard.session.bytes_served));
    text += QString::fromUtf8(
                "\n累计：命中 %1 / 未命中 %2（命中率 %3），写入 %4 次 %5，"
                "已送出 %6。")
                .arg(dashboard.cumulative.hits)
                .arg(dashboard.cumulative.misses)
                .arg(ratio(dashboard.cumulative))
                .arg(dashboard.cumulative.writes)
                .arg(size_of(dashboard.cumulative.bytes_written))
                .arg(size_of(dashboard.cumulative.bytes_served));
    if (dashboard.memory.enabled) {
      text += QString::fromUtf8("\n内存：%1 / %2，%3 条，命中 %4 次。")
                  .arg(size_of(dashboard.memory.bytes))
                  .arg(size_of(dashboard.memory.limit_bytes))
                  .arg(dashboard.memory.entries)
                  .arg(dashboard.memory.hits);
    } else {
      text += QString::fromUtf8("\n内存：已关闭。");
    }
    QString prefetch = QString::fromUtf8(
        "\n预取：页面 %1，依赖 %2；已学 %3 条，预热 %4，下载 %5。")
                           .arg(dashboard.prefetch.enabled
                                    ? QString::fromUtf8("开")
                                    : QString::fromUtf8("关"))
                           .arg(dashboard.prefetch.dependency_enabled
                                    ? QString::fromUtf8("开")
                                    : QString::fromUtf8("关"))
                           .arg(dashboard.prefetch.learned_resources)
                           .arg(dashboard.prefetch.warmed_resources)
                           .arg(dashboard.prefetch.downloaded_resources);
    if (!dashboard.prefetch.predicted_page.empty()) {
      prefetch += QString::fromUtf8(" 下一页面：%1。")
                      .arg(QString::fromStdString(
                          dashboard.prefetch.predicted_page));
    }
    if (dashboard.prefetch.safety_paused) {
      prefetch += QString::fromUtf8("（页面不安全，已暂停）");
    }
    text += prefetch;
    text += QString::fromUtf8(
                "\n依赖扫描：%1 个源 / 找到 %2 条 / 下载 %3；"
                "待处理引用 %4。")
                .arg(dashboard.prefetch.scanned_sources)
                .arg(dashboard.prefetch.found_resources)
                .arg(dashboard.prefetch.downloaded_resources)
                .arg(dashboard.prefetch.pending_references);
    text += QString::fromUtf8(
                "\n后台下载：队列 %1，进行中 %2，已下载 %3；暂停 %4，"
                "前台忙碌 %5，合并 %6。")
                .arg(dashboard.downloads.pending)
                .arg(dashboard.downloads.active)
                .arg(size_of(dashboard.downloads.downloaded_bytes))
                .arg(dashboard.downloads.manually_paused
                         ? QString::fromUtf8("是")
                         : QString::fromUtf8("否"))
                .arg(dashboard.downloads.foreground_busy
                         ? QString::fromUtf8("是")
                         : QString::fromUtf8("否"))
                .arg(dashboard.downloads.foreground_merged +
                     dashboard.downloads.background_merged);
    if (!dashboard.categories.empty()) {
      QStringList parts;
      const size_t limit = std::min<size_t>(dashboard.categories.size(), 6);
      for (size_t i = 0; i < limit; ++i) {
        const ManagedCacheUsageGroup& group = dashboard.categories[i];
        parts << QString::fromUtf8("%1 %2")
                     .arg(QString::fromStdString(group.name))
                     .arg(size_of(group.bytes));
      }
      text += QString::fromUtf8("\n分类：%1").arg(parts.join(" · "));
    }
    if (dashboard.last_health.valid && dashboard.last_health.checked_at_ms > 0) {
      text += QString::fromUtf8("\n体检：%1，检查 %2 项，删除 %3 项 / %4。")
                  .arg(QDateTime::fromMSecsSinceEpoch(
                           dashboard.last_health.checked_at_ms)
                           .toString(QStringLiteral("yyyy-MM-dd HH:mm")))
                  .arg(dashboard.last_health.checked_entries)
                  .arg(dashboard.last_health.removed_entries)
                  .arg(size_of(dashboard.last_health.removed_bytes));
    } else {
      text += QString::fromUtf8("\n体检：尚未执行。");
    }
    return text;
  };

  // 扫上万个 sidecar 要几十到几百毫秒，统一放后台线程。
  auto refresh_managed = [this, describe_managed] {
    if (managed_cache_stats_ == nullptr) {
      return;
    }
    managed_cache_stats_->setText(QString::fromUtf8("正在统计托管缓存…"));
    QPointer<SettingsDialog> self(this);
    std::thread([self, describe_managed] {
      const ManagedCacheDashboard dashboard =
          grancypher::GetManagedCacheDashboard(/*refresh=*/true);
      const QString text = describe_managed(dashboard);
      QMetaObject::invokeMethod(
          qApp,
          [self, text] {
            if (self != nullptr && self->managed_cache_stats_ != nullptr) {
              self->managed_cache_stats_->setText(text);
            }
          },
          Qt::QueuedConnection);
    }).detach();
  };

  auto run_managed_command = [this, refresh_managed](
                                 const QString& pending,
                                 std::function<QString()> job) {
    if (cache_status_ != nullptr) {
      cache_status_->setText(pending);
    }
    QPointer<SettingsDialog> self(this);
    std::thread([self, job = std::move(job), refresh_managed] {
      const QString result = job();
      QMetaObject::invokeMethod(
          qApp,
          [self, result, refresh_managed] {
            if (self == nullptr) {
              return;
            }
            if (self->cache_status_ != nullptr) {
              self->cache_status_->setText(result);
            }
            refresh_managed();
          },
          Qt::QueuedConnection);
    }).detach();
  };

  QObject::connect(managed_refresh, &QAbstractButton::clicked, this,
                   [refresh_managed] { refresh_managed(); });
  QObject::connect(managed_open, &QAbstractButton::clicked, this, [this] {
    const std::wstring root = grancypher::ManagedCacheRootDirectory();
    if (root.empty()) {
      if (cache_status_ != nullptr) {
        cache_status_->setText(QString::fromUtf8("托管缓存还没启用或目录不可用。"));
      }
      return;
    }
    QDesktopServices::openUrl(
        QUrl::fromLocalFile(QString::fromStdWString(root)));
  });
  QObject::connect(
      managed_check, &QAbstractButton::clicked, this,
      [run_managed_command] {
        run_managed_command(
            QString::fromUtf8("正在体检托管缓存…"),
            [] {
              const ManagedCacheHealthSnapshot health =
                  grancypher::CheckManagedCacheHealth();
              if (!health.valid) {
                return QString::fromUtf8(
                    "体检没有完成：托管缓存未启用，或目录被另一个实例占着。");
              }
              return QString::fromUtf8("体检完成：检查 %1 项，删除 %2 项 / %3。")
                  .arg(health.checked_entries)
                  .arg(health.removed_entries)
                  .arg(FormatByteSize(static_cast<std::uint64_t>(
                      health.removed_bytes < 0 ? 0 : health.removed_bytes)));
            });
      });
  // 首次进页面就把统计跑起来，不用等用户点「刷新统计」。
  refresh_stats();
  refresh_managed();

  // ---- 清除浏览器数据（E8）----
  AddSection(column, QString::fromUtf8("清除浏览器数据"));

  auto run_clear = [this, refresh_stats, refresh_managed](grancypher::BrowserDataScope scope,
                          const QString& title, const QString& question,
                          const QString& done_text) {
    if (QMessageBox::question(this, title, question,
                              QMessageBox::Yes | QMessageBox::No,
                              QMessageBox::No) != QMessageBox::Yes) {
      return;
    }
    if (clear_status_ != nullptr) {
      clear_status_->setText(QString::fromUtf8("正在清除…"));
    }
    QPointer<SettingsDialog> self(this);
    grancypher::ClearBrowserData(
        scope,
        [self, done_text, refresh_stats, refresh_managed](bool ok, const std::string& detail) {
          if (self == nullptr || self->clear_status_ == nullptr) {
            return;
          }
          self->clear_status_->setText(
              ok ? done_text
                 : QString::fromUtf8("清除失败：") +
                       QString::fromStdString(detail));
          if (ok) {
            // 面板上的占用跟着变，省得用户再点一次「刷新统计」。
            refresh_stats();
            refresh_managed();
          }
        });
  };

  auto* cache_button =
      new ElaPushButton(QString::fromUtf8("清除缓存"), column->parentWidget());
  auto* cache_row = make_row(column->parentWidget(), {cache_button});
  AddRow(column, QString::fromUtf8("本地缓存"), QString(), cache_row);
  QObject::connect(cache_button, &QAbstractButton::clicked, this,
                   [run_clear] {
                     run_clear(
                         grancypher::BrowserDataScope::kCache,
                         QString::fromUtf8("清除本地缓存？"),
                         Tr("将清除游戏资源缓存和浏览器缓存，保留 Cookies 和登录状态。下次加载需要重新下载资源，确定继续？"),
                         Tr("游戏资源缓存和浏览器缓存已清除。"));
                   });

  auto* cookies_button =
      new ElaPushButton(QString::fromUtf8("清除 Cookies"), column->parentWidget());
  auto* all_button =
      new ElaPushButton(QString::fromUtf8("清除全部数据"), column->parentWidget());
  auto* login_row = make_row(column->parentWidget(),
                                   {cookies_button, all_button});
  AddRow(column, QString::fromUtf8("登录与站点数据"), QString(), login_row);
  QObject::connect(cookies_button, &QAbstractButton::clicked, this,
                   [run_clear] {
                     run_clear(
                         grancypher::BrowserDataScope::kCookies,
                         QString::fromUtf8("清除 Cookies？"),
                         QString::fromUtf8(
                             "将清除全部站点的 Cookies，游戏账号可能需要重新"
                             "登录。此操作不可撤销。"),
                         QString::fromUtf8("Cookies 已清除。"));
                   });
  QObject::connect(all_button, &QAbstractButton::clicked, this,
                   [run_clear] {
                     run_clear(
                         grancypher::BrowserDataScope::kAll,
                         QString::fromUtf8("清除全部浏览器数据？"),
                         QString::fromUtf8(
                             "将清除缓存、Cookies，以及当前站点和游戏站点的"
                             "本地存储（localStorage / IndexedDB / Service "
                             "Worker）。此操作不可撤销。"),
                         QString::fromUtf8("缓存、Cookies 与站点数据已清除。"));
                   });

  clear_status_ = new ElaText(QString::fromUtf8("还没有执行清除操作。"),
                              kHintPixelSize, column->parentWidget());
  clear_status_->setTextStyle(ElaTextType::Caption);
  clear_status_->setIsWrapAnywhere(true);
  AddSectionWidget(column, clear_status_, 6, 10);

  AddSection(column, QString::fromUtf8("备份与还原"));

  auto suggested_path = [](const char* name) {
    QString directory =
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (directory.isEmpty()) {
      directory = QDir::homePath();
    }
    return QDir(directory).filePath(QString::fromUtf8(name));
  };
  auto fail = [this](const QString& text) {
    if (data_status_ != nullptr) {
      data_status_->setText(text);
    }
    QMessageBox::warning(this, QString::fromUtf8("备份与还原"), text);
  };

  // 两种数据各一行：左边说明，右边「备份 / 还原」一对按钮。
  // 备份是主动作（强调色），还原会覆盖现有数据，保持次要样式。
  auto make_actions = [](QWidget* parent, const QString& primary_text,
                         const QString& secondary_text) {
    auto* box = new QWidget(parent);
    auto* row = new QHBoxLayout(box);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(6);
    auto* primary = new ElaPushButton(primary_text, box);
    auto* secondary = new ElaPushButton(secondary_text, box);
    for (QPushButton* button : {primary, secondary}) {
      button->setMinimumWidth(84);
      button->setProperty("_grancypher_i18n_autosize", true);
      row->addWidget(button);
    }
    primary->setProperty("skyboundPrimary", true);
    return std::make_tuple(box, primary, secondary);
  };

  auto [settings_buttons, backup_settings, restore_settings] =
      make_actions(column->parentWidget(), QString::fromUtf8("备份…"),
                   QString::fromUtf8("还原…"));
  AddRow(column, QString::fromUtf8("用户配置"), QString(), settings_buttons);

  auto [bookmark_buttons, backup_bookmarks, restore_bookmarks] =
      make_actions(column->parentWidget(), QString::fromUtf8("备份…"),
                   QString::fromUtf8("还原…"));
  AddRow(column, QString::fromUtf8("书签"), QString(), bookmark_buttons);

  data_status_ = new ElaText(QString::fromUtf8("还没有执行备份或还原。"),
                             kHintPixelSize, column->parentWidget());
  data_status_->setTextStyle(ElaTextType::Caption);
  data_status_->setIsWrapAnywhere(true);
  AddSectionWidget(column, data_status_, 6, 10);

  QObject::connect(
      backup_settings, &QAbstractButton::clicked, this,
      [this, suggested_path, fail] {
        QString path = QFileDialog::getSaveFileName(
            this, QString::fromUtf8("备份用户配置"),
            suggested_path("Grancypher-Profile.json"),
            QString::fromUtf8("JSON 备份 (*.json)"));
        if (path.isEmpty()) {
          return;
        }
        if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
          path += QStringLiteral(".json");
        }
        std::string error;
        if (!ExportSettingsBackup(
                *settings_,
                base::FilePath::FromUTF8Unsafe(path.toStdString()), &error)) {
          fail(QString::fromUtf8("备份失败：") +
               QString::fromStdString(error));
          return;
        }
        data_status_->setText(
            QString::fromUtf8("用户配置备份完成（不含书签和 Cookies）。"));
      });

  QObject::connect(
      restore_settings, &QAbstractButton::clicked, this, [this, fail] {
        const QString path = QFileDialog::getOpenFileName(
            this, QString::fromUtf8("还原用户配置"), QString(),
            QString::fromUtf8("JSON 备份 (*.json);;所有文件 (*.*)"));
        if (path.isEmpty()) {
          return;
        }
        std::string error;
        const std::optional<AppSettings> restored = ImportSettingsBackup(
            base::FilePath::FromUTF8Unsafe(path.toStdString()), *settings_,
            &error);
        if (!restored.has_value()) {
          fail(QString::fromUtf8("还原失败：") +
               QString::fromStdString(error));
          return;
        }
        *settings_ = *restored;
        SetRuntimeLogEnabled(settings_->runtime_log_enabled);
        // 还原的是一整份设置，等于把所有项都改了一遍。调用方会统一落盘、
        // 重排侧栏；内核命令行相关的项仍然要重启才完整生效。
        changed_ = true;
        restart_required_ = true;
        data_status_->setText(QString::fromUtf8(
            "用户配置已还原；当前目录、书签和 Cookies 已保留，请重启程序。"));
      });

  QObject::connect(
      backup_bookmarks, &QAbstractButton::clicked, this,
      [this, suggested_path, fail] {
        QString path = QFileDialog::getSaveFileName(
            this, QString::fromUtf8("备份书签"),
            suggested_path("Grancypher-Bookmarks.json"),
            QString::fromUtf8("JSON 备份 (*.json)"));
        if (path.isEmpty()) {
          return;
        }
        if (!path.endsWith(QStringLiteral(".json"), Qt::CaseInsensitive)) {
          path += QStringLiteral(".json");
        }
        std::string error;
        if (!SaveBookmarks(
                base::FilePath::FromUTF8Unsafe(path.toStdString()),
                store_->bookmarks(), &error)) {
          fail(QString::fromUtf8("备份失败：") +
               QString::fromStdString(error));
          return;
        }
        data_status_->setText(QString::fromUtf8("书签备份完成。"));
      });

  QObject::connect(
      restore_bookmarks, &QAbstractButton::clicked, this, [this, fail] {
        const QString path = QFileDialog::getOpenFileName(
            this, QString::fromUtf8("还原书签"), QString(),
            QString::fromUtf8("JSON 备份 (*.json);;所有文件 (*.*)"));
        if (path.isEmpty()) {
          return;
        }
        std::string error;
        std::optional<std::vector<Bookmark>> bookmarks = LoadBookmarks(
            base::FilePath::FromUTF8Unsafe(path.toStdString()), &error);
        if (!bookmarks.has_value()) {
          fail(QString::fromUtf8("还原失败：") +
               QString::fromStdString(error));
          return;
        }
        store_->Reset(std::move(*bookmarks));
        // settings.json 里的那份也要换掉，避免之后某次保存把旧树写回去。
        settings_->bookmarks = store_->bookmarks();
        bookmarks_changed_ = true;
        data_status_->setText(QString::fromUtf8(
            "书签已还原；侧栏和书签栏会在关闭设置后刷新。"));
      });
}

// ===========================================================================
// 诊断
// ===========================================================================

void SettingsDialog::BuildDiagnosticsPage(QVBoxLayout* column) {
  AddSection(column, QString::fromUtf8("日志"));

  auto* open_log = new ElaPushButton(QString::fromUtf8("打开日志目录"));
  // ElaPushButton 的 sizeHint 没把左右内边距算进去，六字中文会被裁成
  // 「]开日志目」。给足最小宽度，不依赖它的 sizeHint。
  open_log->setMinimumWidth(130);
  open_log->setProperty("_grancypher_i18n_autosize", true);
  QObject::connect(open_log, &QAbstractButton::clicked, this, [this] {
    QString directory;
    if (profiles_ != nullptr) {
      directory = QString::fromStdWString(
                      profiles_->ProfileDirectory(profile_name_).value()) +
          QStringLiteral("/Logs");
    }
    if (directory.isEmpty()) {
      directory = QCoreApplication::applicationDirPath();
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
  });
  AddRow(column, QString::fromUtf8("日志位置"), QString(), open_log);

  auto* open_data = new ElaPushButton(QString::fromUtf8("打开数据目录"));
  open_data->setMinimumWidth(130);
  open_data->setProperty("_grancypher_i18n_autosize", true);
  QObject::connect(open_data, &QAbstractButton::clicked, this, [this] {
    if (profiles_ == nullptr) {
      return;
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(
        QString::fromStdWString(profiles_->ProfileRoot().value())));
  });
  AddRow(column, QString::fromUtf8("配置数据"), QString(), open_data);

  auto* runtime_log = AddToggle(
      column, QString::fromUtf8("记录程序运行日志"), QString(),
      &settings_->runtime_log_enabled, false, [this] {
        SetRuntimeLogEnabled(settings_->runtime_log_enabled);
      });
  runtime_log->setToolTip(Tr("关闭后停止写入，已有日志保留。"));

  AddSection(column, QString::fromUtf8("环境报告"));
  auto* environment = new ElaPushButton(QString::fromUtf8("生成环境报告"));
  environment->setMinimumWidth(130);
  environment->setProperty("_grancypher_i18n_autosize", true);
  QObject::connect(environment, &QAbstractButton::clicked, this, [this, environment] {
    EnvironmentReportContext context;
    context.settings = settings_;
    context.app_version = kAppVersion;
    context.qt_version = qVersion();
    context.cef_version = CEF_VERSION;
    context.profile_name = profile_name_;
    if (profiles_ != nullptr) {
      context.profile_directory =
          QString::fromStdWString(
              profiles_->ProfileDirectory(profile_name_).value())
              .toStdString();
      context.data_directory =
          QString::fromStdWString(profiles_->data_directory().value())
              .toStdString();
    }
    QString log_path = QString::fromStdWString(RuntimeLogPath());
    if (log_path.isEmpty()) {
      log_path = QCoreApplication::applicationDirPath() + "/grancypher_host.log";
    }
    context.log_path = log_path.toStdString();

    auto snapshot = std::make_shared<AppSettings>(*settings_);
    context.settings = snapshot.get();
    environment->setEnabled(false);
    environment->setText(Tr("正在检查网络…"));
    RunNetworkDiagnostics(this, {
        {QString::fromUtf8("游戏主页"), QUrl("https://game.granbluefantasy.jp/")},
        {QString::fromUtf8("游戏静态资源 CDN"), QUrl("https://prd-game-a-granbluefantasy.akamaized.net/")},
        {QString::fromUtf8("GitHub 更新 API"), QUrl("https://api.github.com/repos/rawlkian/grancypher-release/releases/latest")},
        {QString::fromUtf8("GitHub 发布页面"), QUrl("https://github.com/rawlkian/grancypher-release/releases")}},
        QNetworkProxy(QNetworkProxy::DefaultProxy), 8000,
        [this, environment, context, snapshot](std::vector<EnvironmentCheck> checks) mutable {
            context.network_checks = std::move(checks);
            context.network_checks.push_back({"网络", "HTTPS 代理模式", "INFO",
                "系统代理；DNS/TCP 始终直连。此诊断独立于游戏的 CEF 代理设置。", ""});
            CollectRuntimeGraphicsCheck(BrowserDebugPort(), this,
                [this, environment, context, snapshot](EnvironmentCheck graphics) mutable {
            context.network_checks.push_back(std::move(graphics));
            environment->setEnabled(true);
            environment->setText(Tr("生成环境报告"));
            QString text_path;
            QString json_path;
            QString error;
            if (!WriteEnvironmentReport(context, &text_path, &json_path, &error)) {
              LogApp("环境报告：生成失败 " + error.toStdString());
              QMessageBox::warning(this, Tr("环境报告"), error);
              return;
            }
            LogApp("环境报告：已生成 " + text_path.toStdString());
            LogApp("环境报告：JSON " + json_path.toStdString());
            QMessageBox box(this);
            box.setWindowTitle(Tr("环境报告"));
            box.setIcon(QMessageBox::Information);
            box.setText(Tr("已生成环境报告："));
            box.setInformativeText(text_path + "\n" + json_path);
            box.exec();
            });
    });
  });
  AddRow(column, QString::fromUtf8("生成快照"), QString(), environment);
  environment->setToolTip(
      Tr("DNS/TCP 直连，HTTPS 使用系统代理；不代表游戏代理链路。"));

  AddSection(column, QString::fromUtf8("数据体检"));
  auto* diagnose = new ElaPushButton(QString::fromUtf8("检查书签"));
  diagnose->setMinimumWidth(130);
  diagnose->setProperty("_grancypher_i18n_autosize", true);
  QObject::connect(diagnose, &QAbstractButton::clicked, this, [this] {
    const BookmarkStore::Diagnostics report = store_->Diagnose();
    if (report.IsHealthy()) {
      QMessageBox::information(this, QString::fromUtf8("书签体检"),
                               QString::fromUtf8("没有发现问题。"));
      return;
    }
    QStringList lines;
    if (!report.duplicate_ids.empty()) {
      lines << QString::fromUtf8("重复 Id：") +
                   QString::fromStdString(report.duplicate_ids.front());
    }
    if (!report.orphan_ids.empty()) {
      lines << QString::fromUtf8("孤儿节点：") +
                   QString::fromStdString(report.orphan_ids.front());
    }
    if (!report.cyclic_ids.empty()) {
      lines << QString::fromUtf8("父子成环：") +
                   QString::fromStdString(report.cyclic_ids.front());
    }
    QMessageBox::warning(this, QString::fromUtf8("书签体检"),
                         lines.join("\n"));
  });
  AddRow(column, QString::fromUtf8("立即检查"), QString(), diagnose);

  AddSection(column, QString::fromUtf8("开发者"));
  auto* developer = AddToggle(
      column, QString::fromUtf8("开发者模式"), QString(),
      &settings_->developer_mode);
  developer->setToolTip(QString::fromUtf8(
      "开启并应用后重新打开设置，性能页会显示图形后端与渲染显卡选项。"));
}

// ===========================================================================
// 杂项
// ===========================================================================

void SettingsDialog::EnsurePageBuilt(int index) {
  if (index < 0 || index >= static_cast<int>(page_builders_.size())) {
    return;
  }
  if (page_built_[index]) {
    return;
  }
  page_built_[index] = true;
  QVBoxLayout* column = page_columns_[index];
  if (column == nullptr) {
    return;
  }
  (this->*page_builders_[index])(column);
  if (!profiles_only_) column->addStretch(1);
  // 页面是懒建的：Show 事件过去之后才第一次建出来，必须补一次翻译，
  // 否则切到英文后新打开的页仍是中文。
  QWidget* page = column->parentWidget();
  if (page != nullptr) {
    grancypher::ApplyUiLocalization(page);
  }
  // 翻译要排在量宽度之前：带 _grancypher_i18n_autosize 的按钮是翻译时才把
  // 最小宽度抬到 max(84, 文字+36) 的，先量的话会少算，行尾控件照样被挤出可视区。
  RaiseMinimumWidthForPage(index, page);
}

// QScrollArea 不会把内容的 minimumSizeHint 报给外层布局（实测它只报 56x56），
// 所以页面内容比视口宽时窗口不会跟着变宽，只会冒出横向滚动条，把快捷键行尾的
// 删除按钮和「＋ 新增绑定」推出可视区。窗口最小宽度只能自己按最宽的那页算。
void SettingsDialog::RaiseMinimumWidthForPage(int index, QWidget* page) {
  auto* scroll = qobject_cast<QScrollArea*>(pages_->widget(index));
  if (page == nullptr || scroll == nullptr) {
    return;
  }
  const int scrollbar =
      qMax(12, scroll->verticalScrollBar()->sizeHint().width());
  const int needed =
      (profiles_only_ ? 0 : kNavWidth) + page->minimumSizeHint().width() +
      scrollbar + 2;
  content_min_width_ = std::max(content_min_width_, needed);
  if (content_min_width_ > minimumWidth()) {
    setMinimumSize(content_min_width_, minimumHeight());
  }
}

void SettingsDialog::ShowPage(const QString& title) {
  for (int i = 0; i < nav_->count(); ++i) {
    const QString item_text = nav_->item(i)->text();
    // 导航项在构造时是中文原文，Show 事件之后才翻译；调试开关
    // GRANCYPHER_SETTINGS_PAGE 在 exec() 之前调用本函数，所以中英文都要认。
    if (item_text != title &&
        Tr(item_text.toUtf8().constData()) != title) {
      continue;
    }
    // 目标页可能还没建过；而且 currentRow 没变时 setCurrentRow 不发信号，
    // 这里必须先建。
    EnsurePageBuilt(i);
    nav_->setCurrentRow(i);
    return;
  }
}

void SettingsDialog::ApplyListStyles() {
  if (nav_ != nullptr) {
    nav_->setStyleSheet(NavStyle());
  }
  for (QListWidget* list :
       {profile_list_}) {
    if (list != nullptr) {
      ReloadProfileList();
    }
  }
}

}  // namespace grancypher
