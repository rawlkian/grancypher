// Copyright 2026 Grancypher. All rights reserved.
#include "grancypher/host/extension_manager.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <windows.h>
#include <commctrl.h>
#include <QtCore/QTimer>
#include <QtCore/QBuffer>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include "grancypher/host/extension_manager_skin.h"
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtGui/QGuiApplication>
#include <QtGui/QHideEvent>
#include <QtGui/QMoveEvent>
#include <QtGui/QPainter>
#include <QtGui/QResizeEvent>
#include <QtGui/QScreen>
#include <QtGui/QShowEvent>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QLabel>
#include "grancypher/core/app_settings.h"
#include "grancypher/host/cef_host.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"

namespace grancypher {
namespace {

constexpr int kManagerWidth = 1040;
constexpr int kManagerHeight = 700;
constexpr int kManagerMinWidth = 760;
constexpr int kManagerMinHeight = 520;
// 和网页弹窗共用 settings.json 的 TarouWindowSizes 映射：键就是这扇窗的身份。
constexpr char kManagerGeometryKey[] = "extensions/manager";

// CEF 的 browser 子窗口盖在内容区上，鼠标命中到最里面的子窗口就停了，
// 顶层窗口收不到 WM_NCHITTEST，标题栏那边的边框判定永远走不到。离边框
// 几像素时答 HTTRANSPARENT，让系统继续问父窗口，最终落到 ElaAppBar 的
// HTLEFT/HTRIGHT/HTBOTTOM。网页弹窗用的是同一套办法。
constexpr UINT_PTR kManagerEdgeSubclass = 0x47434D45;

LRESULT CALLBACK ManagerEdgeHitTest(HWND window, UINT message, WPARAM wp,
                                    LPARAM lp, UINT_PTR id, DWORD_PTR root_data);
BOOL CALLBACK InstallManagerEdgeHitTest(HWND child, LPARAM root) {
  SetWindowSubclass(child, ManagerEdgeHitTest, kManagerEdgeSubclass,
                    static_cast<DWORD_PTR>(root));
  return TRUE;
}
LRESULT CALLBACK ManagerEdgeHitTest(HWND window, UINT message, WPARAM wp,
                                    LPARAM lp, UINT_PTR id, DWORD_PTR root_data) {
  const HWND root = reinterpret_cast<HWND>(root_data);
  if (message == WM_NCHITTEST && IsWindow(root) && !IsZoomed(root)) {
    RECT bounds{};
    GetWindowRect(root, &bounds);
    const int px = static_cast<short>(LOWORD(lp));
    const int py = static_cast<short>(HIWORD(lp));
    const int margin = std::max(1, MulDiv(8, GetDpiForWindow(root), 96));
    if (px >= bounds.left && px < bounds.right && py >= bounds.top &&
        py < bounds.bottom &&
        (px < bounds.left + margin || px >= bounds.right - margin ||
         py >= bounds.bottom - margin))
      return HTTRANSPARENT;
  }
  if (message == WM_PARENTNOTIFY && LOWORD(wp) == WM_CREATE) {
    InstallManagerEdgeHitTest(reinterpret_cast<HWND>(lp),
                              reinterpret_cast<LPARAM>(root));
    EnumChildWindows(reinterpret_cast<HWND>(lp), InstallManagerEdgeHitTest,
                     reinterpret_cast<LPARAM>(root));
  }
  if (message == WM_NCDESTROY) RemoveWindowSubclass(window, ManagerEdgeHitTest, id);
  return DefSubclassProc(window, message, wp, lp);
}

}  // namespace

ExtensionManagerWindow::ExtensionManagerWindow(
    AppSettings* settings, ExtensionManagerCallbacks callbacks, QWidget* parent)
    : ElaDialog(parent), settings_(settings), resolver_(std::move(callbacks.extension_id)),
      pin_changed_(std::move(callbacks.pin_changed)),
      reload_unpacked_(std::move(callbacks.reload_unpacked)),
      save_settings_(std::move(callbacks.save_settings)) {
  setWindowTitle(QString::fromUtf8("Grancypher · 扩展程序"));
  if (parent) setWindowIcon(parent->windowIcon());
  setAppBarHeight(30);
  // 和设置窗口一样可缩放：扩展页自己会随宽度重排。
  setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                       ElaAppBarType::MaximizeButtonHint |
                       ElaAppBarType::CloseButtonHint);
  setProperty("GrancypherCustomFrame", true);
  setProperty("GrancypherShellWindow", true);
  EnsureShellBackdrop(this);
  setWindowOpacity(LastWindowOpacity());
  AttachWindowOpacityHook(this, [this](double opacity) {
    if (!pending_show_) setWindowOpacity(opacity);
  });
  setIsFixedSize(false);
  setMinimumSize(kManagerMinWidth, kManagerMinHeight);
  RestoreGeometry();
  geometry_ready_ = true;
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(1, 0, 1, 1);
  viewport_ = new QWidget(this);
  viewport_->setAttribute(Qt::WA_NativeWindow);
  viewport_->setAttribute(Qt::WA_OpaquePaintEvent);
  viewport_->installEventFilter(this);
  layout->addWidget(viewport_);
  load_error_ = new QLabel(QString::fromUtf8("扩展管理页加载失败，请关闭窗口后重试。"), this);
  load_error_->setAlignment(Qt::AlignCenter);
  load_error_->setWordWrap(true);
  layout->addWidget(load_error_);
  load_error_->hide();
  connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { ApplyTheme(); });
  ui::AttachAccentChangedHook(this, [this] { ApplyTheme(); });
  auto* pin_timer = new QTimer(this);
  connect(pin_timer, &QTimer::timeout, this, [this] {
    if (browser_ && PinnedState() != pinned_state_) ApplyTheme();
  });
  pin_timer->start(300);

}
ExtensionManagerWindow::~ExtensionManagerWindow() {
  SaveGeometry();
  CloseBrowser();
}
void ExtensionManagerWindow::CloseBrowser() {
  ++browser_generation_;
  page_ready_ = false;
  if (const int id = std::exchange(browser_, 0)) {
    SetAuxBrowserConsoleHandler(id, {});
    CloseAuxBrowser(id);
  }
}
void ExtensionManagerWindow::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  ui::PaintWindowBackdrop(painter, rect());
  painter.end();
  QDialog::paintEvent(event);
}
void ExtensionManagerWindow::Reload() {
  // 重新执行注入页脚本，让它立刻再拉一次 developerPrivate 状态。
  ApplyTheme();
}
void ExtensionManagerWindow::ShowExtension(const QString& folder) {
  detail_folder_ = folder;
  ++focus_seq_;
  // 不再跳 URL（不刷新 WebUI），把要选中的扩展随主题脚本一起推给页面。
  ApplyTheme();
}
void ExtensionManagerWindow::ShowWhenReady() {
  if (pending_show_) return;
  if (isVisible()) {
    raise();
    activateWindow();
    return;
  }
  pending_show_ = !page_ready_;
  const int generation = ++show_generation_;
  setWindowOpacity(pending_show_ ? 0.0 : LastWindowOpacity());
  load_error_->hide();
  viewport_->show();
  ElaDialog::show();
  if (!browser_) {
    ShowLoadError();
    return;
  }
  if (!pending_show_) {
    raise();
    activateWindow();
    FocusAuxBrowser(browser_);
    return;
  }
  QTimer::singleShot(4000, this, [this, generation] {
    if (!pending_show_ || show_generation_ != generation) return;
    if (page_ready_) Reveal();
    else ShowLoadError();
  });
}
void ExtensionManagerWindow::Reveal() {
  if (!pending_show_) return;
  pending_show_ = false;
  setWindowOpacity(LastWindowOpacity());
  raise();
  activateWindow();
  if (page_ready_) FocusAuxBrowser(browser_);
}
void ExtensionManagerWindow::ShowLoadError() {
  LogApp("扩展管理页加载失败");
  CloseBrowser();
  viewport_->hide();
  load_error_->show();
  Reveal();
}
void ExtensionManagerWindow::showEvent(QShowEvent* event) {
  ElaDialog::showEvent(event);
  if (!load_error_->isHidden()) return;
  EnsureBrowser();
  SyncBrowserBounds();
  InstallEdgeHitTest();
  // CEF 的页面窗口可能比宿主晚一步建出来。
  QTimer::singleShot(100, this, [this] { InstallEdgeHitTest(); });
}
void ExtensionManagerWindow::hideEvent(QHideEvent* event) {
  if (!event->spontaneous()) {
    pending_show_ = false;
    ++show_generation_;
    SaveGeometry();
  }
  ElaDialog::hideEvent(event);
}
void ExtensionManagerWindow::resizeEvent(QResizeEvent* event) {
  ElaDialog::resizeEvent(event);
  if (geometry_ready_) geometry_dirty_ = true;
}
void ExtensionManagerWindow::moveEvent(QMoveEvent* event) {
  ElaDialog::moveEvent(event);
  if (geometry_ready_) geometry_dirty_ = true;
}
void ExtensionManagerWindow::InstallEdgeHitTest() {
  if (viewport_ == nullptr) return;
  const HWND host = reinterpret_cast<HWND>(viewport_->winId());
  const HWND root = reinterpret_cast<HWND>(winId());
  SetWindowSubclass(host, ManagerEdgeHitTest, kManagerEdgeSubclass,
                    reinterpret_cast<DWORD_PTR>(root));
  EnumChildWindows(host, InstallManagerEdgeHitTest,
                   reinterpret_cast<LPARAM>(root));
}
void ExtensionManagerWindow::RestoreGeometry() {
  int width = kManagerWidth;
  int height = kManagerHeight;
  bool has_position = false;
  QPoint position;
  if (settings_ != nullptr) {
    const auto found = settings_->tarou_window_sizes.find(kManagerGeometryKey);
    if (found != settings_->tarou_window_sizes.end() &&
        found->second.width > 0 && found->second.height > 0) {
      width = found->second.width;
      height = found->second.height;
      if (found->second.x.has_value() && found->second.y.has_value()) {
        has_position = true;
        position = QPoint(*found->second.x, *found->second.y);
      }
    }
  }
  // 记下的位置必须还抓得住（副屏拔掉、分辨率改了）：标题栏那条带子
  // 落在某块屏的可用区里才认，否则回到父窗口居中。
  QScreen* screen = nullptr;
  if (has_position) {
    const QRect grab(position, QSize(width, 40));
    for (QScreen* candidate : QGuiApplication::screens()) {
      if (candidate->availableGeometry().intersects(grab)) {
        screen = candidate;
        break;
      }
    }
    if (screen == nullptr) has_position = false;
  }
  if (screen == nullptr) {
    screen = parentWidget() ? parentWidget()->screen() : QGuiApplication::primaryScreen();
  }
  if (screen == nullptr) screen = QGuiApplication::primaryScreen();
  const QRect area = screen != nullptr ? screen->availableGeometry()
                                       : QRect(0, 0, width, height);
  width = std::clamp(width, kManagerMinWidth, std::max(kManagerMinWidth, area.width()));
  height = std::clamp(height, kManagerMinHeight,
                      std::max(kManagerMinHeight, area.height()));
  resize(width, height);
  QPoint target;
  if (has_position) {
    target = position;
  } else if (parentWidget() != nullptr) {
    target = parentWidget()->frameGeometry().center() - rect().center();
  } else {
    target = area.center() - rect().center();
  }
  target.setX(std::clamp(target.x(), area.left(),
                         std::max(area.left(), area.right() - width + 1)));
  target.setY(std::clamp(target.y(), area.top(),
                         std::max(area.top(), area.bottom() - height + 1)));
  move(target);
}
void ExtensionManagerWindow::SaveGeometry() {
  if (!geometry_dirty_ || settings_ == nullptr) return;
  // 最大化/最小化时的 pos()/size() 不是用户摆的那个矩形。
  const QRect rect = (isMaximized() || isMinimized()) ? normalGeometry()
                                                      : QRect(pos(), size());
  if (rect.width() < kManagerMinWidth || rect.height() < kManagerMinHeight) return;
  PopupWindowSize size;
  size.width = rect.width();
  size.height = rect.height();
  size.x = rect.x();
  size.y = rect.y();
  settings_->tarou_window_sizes[kManagerGeometryKey] = size;
  geometry_dirty_ = false;
  if (save_settings_ && !save_settings_(nullptr)) {
    LogApp("扩展管理窗口：几何写入配置失败");
  }
}
void ExtensionManagerWindow::EnsureBrowser() {
  if (browser_) return;
  const QPointer<ExtensionManagerWindow> guard(this);
  const int browser_generation = ++browser_generation_;
  RECT bounds{};
  const qreal ratio = viewport_->devicePixelRatioF();
  bounds.right = std::lround(viewport_->width() * ratio);
  bounds.bottom = std::lround(viewport_->height() * ratio);
  browser_ = CreateAuxBrowser(reinterpret_cast<void*>(viewport_->winId()), bounds,
      target_url_.toStdString(), [guard, browser_generation] {
        if (!guard || guard->browser_generation_ != browser_generation) return;
        guard->browser_ = 0;
        guard->page_ready_ = false;
        QMetaObject::invokeMethod(guard.data(), [guard, browser_generation] {
          if (guard && guard->browser_generation_ == browser_generation &&
              guard->isVisible()) {
            guard->ShowLoadError();
          }
        }, Qt::QueuedConnection);
      },
      false, {}, [guard] {
        if (guard) guard->SyncBrowserBounds();
      });
  if (!browser_) return;
  SetAuxBrowserConsoleHandler(browser_, [guard, browser_generation](const std::string& message) {
    if (!guard || guard->browser_generation_ != browser_generation) return;
    if (message == "__grancypher_ext_dismiss__") {
      QMetaObject::invokeMethod(guard.data(), [guard, browser_generation] {
        if (guard && guard->browser_generation_ == browser_generation &&
            guard->isVisible()) {
          guard->hide();
        }
      }, Qt::QueuedConnection);
      return;
    }
    if (message == "__grancypher_ext_ready__") {
      QMetaObject::invokeMethod(guard.data(), [guard, browser_generation] {
        if (!guard || guard->browser_generation_ != browser_generation) return;
        guard->page_ready_ = true;
        if (!guard->pending_show_) return;
        const int generation = guard->show_generation_;
        QTimer::singleShot(80, guard.data(), [guard, generation] {
          if (guard && guard->show_generation_ == generation) guard->Reveal();
        });
      }, Qt::QueuedConnection);
      return;
    }
    const std::string reload_prefix = "__grancypher_reload__";
    if (message.rfind(reload_prefix, 0) == 0) {
      const QString id = QString::fromStdString(message.substr(reload_prefix.size()));
      QMetaObject::invokeMethod(guard.data(), [guard, id] {
        if (guard && guard->reload_unpacked_) guard->reload_unpacked_(id);
      }, Qt::QueuedConnection);
      return;
    }
    const std::string prefix = "__grancypher_pin__";
    if (message.rfind(prefix, 0) == 0) {
      const auto object = QJsonDocument::fromJson(QByteArray::fromStdString(message.substr(prefix.size()))).object();
      const QString id = object.value(QStringLiteral("id")).toString();
      if (id.isEmpty() || !object.value(QStringLiteral("pinned")).isBool()) return;
      const bool pinned = object.value(QStringLiteral("pinned")).toBool();
      QMetaObject::invokeMethod(guard.data(), [guard, id, pinned] {
        if (guard && guard->pin_changed_) guard->pin_changed_(id, pinned);
      }, Qt::QueuedConnection);
      return;
    }
    const std::string dev_prefix = "__grancypher_dev_mode__";
    if (!guard || message.rfind(dev_prefix, 0) != 0) return;
    const std::string value = message.substr(dev_prefix.size());
    const bool enabled = value == "1" || value == "true";
    QMetaObject::invokeMethod(guard.data(), [guard, enabled] {
      if (!guard || !guard->settings_) return;
      guard->settings_->extensions_developer_mode = enabled;
      guard->settings_->extensions_developer_mode_initialized = true;
      if (guard->save_settings_ && !guard->save_settings_(nullptr))
        LogApp("扩展管理窗口：开发者模式写入配置失败");
    }, Qt::QueuedConnection);
  });
  ApplyTheme();
}
QByteArray ExtensionManagerWindow::PinnedState() const {
  QJsonObject pins;
  if (settings_ && resolver_) {
    for (const auto& folder : settings_->extension_folders) {
      const QString id = resolver_(QString::fromStdString(folder));
      if (id.isEmpty()) continue;
      const std::string tool_id = "extension:" + id.toStdString();
      pins[id] = std::find(settings_->hidden_tools.begin(), settings_->hidden_tools.end(), tool_id) == settings_->hidden_tools.end();
    }
  }
  return QJsonDocument(pins).toJson(QJsonDocument::Compact);
}
void ExtensionManagerWindow::ApplyTheme() {
  if (!browser_) return;
  QByteArray image;
  QBuffer buffer(&image);
  buffer.open(QIODevice::WriteOnly);
  windowIcon().pixmap(32, 32).save(&buffer, "PNG");
  QJsonObject theme;
  pinned_state_ = PinnedState();
  theme["pins"] = QJsonDocument::fromJson(pinned_state_).object();
  theme["background"] = ui::Role(ElaThemeType::WindowBase).name();
  theme["card"] = ui::Role(ElaThemeType::BasicBase).name();
  theme["text"] = ui::Role(ElaThemeType::BasicText).name();
  theme["secondary"] = ui::Role(ElaThemeType::BasicTextNoFocus).name();
  theme["details"] = ui::Role(ElaThemeType::BasicDetailsText).name();
  theme["border"] = ui::Role(ElaThemeType::BasicBorder).name();
  theme["line"] = ui::Role(ElaThemeType::BasicBaseLine).name();
  theme["hover"] = ui::Role(ElaThemeType::BasicHover).name();
  theme["deep"] = ui::Role(ElaThemeType::BasicBaseDeep).name();
  theme["accent"] = ui::Role(ElaThemeType::PrimaryNormal).name();
  theme["danger"] = ui::Role(ElaThemeType::StatusDanger).name();
  theme["dark"] = ui::Dark();
  theme["developer_mode"] =
      settings_ ? settings_->extensions_developer_mode : true;
  theme["focus_seq"] = focus_seq_;
  theme["focus_folder"] = detail_folder_;
  QString focus_id;
  if (!detail_folder_.isEmpty() && resolver_)
    focus_id = resolver_(detail_folder_);
  theme["focus_id"] = focus_id;
  theme["logo"] = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(image.toBase64());
  QString script = QString::fromUtf8(kExtensionManagerSkin);
  script.replace(QStringLiteral("__GRANCYPHER_THEME__"),
      QString::fromUtf8(QJsonDocument(theme).toJson(QJsonDocument::Compact)));
  SetAuxBrowserStyleScript(browser_, script.toStdString());
}
void ExtensionManagerWindow::SyncBrowserBounds() {
  if (!browser_) return;
  const qreal ratio = viewport_->devicePixelRatioF();
  RECT bounds{0, 0, static_cast<LONG>(std::lround(viewport_->width() * ratio)),
      static_cast<LONG>(std::lround(viewport_->height() * ratio))};
  ResizeAuxBrowser(browser_, bounds);
}
bool ExtensionManagerWindow::eventFilter(QObject* watched, QEvent* event) {
  if (watched == viewport_ && (event->type() == QEvent::Resize || event->type() == QEvent::Show))
    SyncBrowserBounds();
  return ElaDialog::eventFilter(watched, event);
}
}  // namespace grancypher
