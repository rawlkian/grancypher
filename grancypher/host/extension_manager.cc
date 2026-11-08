// Copyright 2026 Grancypher. All rights reserved.
#include "grancypher/host/extension_manager.h"

#include <cmath>
#include <algorithm>
#include <QtCore/QTimer>
#include <QtCore/QBuffer>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include "grancypher/host/extension_manager_skin.h"
#include <QtCore/QEvent>
#include <QtCore/QPointer>
#include <QtGui/QPainter>
#include <QtGui/QShowEvent>
#include <QtWidgets/QVBoxLayout>
#include "grancypher/core/app_settings.h"
#include "grancypher/host/cef_host.h"
#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"

namespace grancypher {
ExtensionManagerWindow::ExtensionManagerWindow(
    AppSettings* settings, ExtensionManagerCallbacks callbacks, QWidget* parent)
    : ElaDialog(parent), settings_(settings), resolver_(std::move(callbacks.extension_id)),
      pin_changed_(std::move(callbacks.pin_changed)) {
  setWindowTitle(QString::fromUtf8("Grancypher · 扩展程序"));
  if (parent) setWindowIcon(parent->windowIcon());
  setAppBarHeight(30);
  setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
  setProperty("GrancypherCustomFrame", true);
  setProperty("GrancypherShellWindow", true);
  EnsureShellBackdrop(this);
  TrackWindowOpacity(this);
  ApplyWindowOpacity(this, settings ? settings->window_opacity : LastWindowOpacity());
  setIsFixedSize(true);
  setFixedSize(1040, 700);
  if (parent) move(parent->frameGeometry().center() - rect().center());
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(1, 0, 1, 1);
  viewport_ = new QWidget(this);
  viewport_->setAttribute(Qt::WA_NativeWindow);
  viewport_->setAttribute(Qt::WA_OpaquePaintEvent);
  viewport_->installEventFilter(this);
  layout->addWidget(viewport_);
  connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { ApplyTheme(); });
  ui::AttachAccentChangedHook(this, [this] { ApplyTheme(); });
  auto* pin_timer = new QTimer(this);
  connect(pin_timer, &QTimer::timeout, this, [this] {
    if (browser_ && PinnedState() != pinned_state_) ApplyTheme();
  });
  pin_timer->start(300);

}
ExtensionManagerWindow::~ExtensionManagerWindow() {
  if (browser_) {
    SetAuxBrowserConsoleHandler(browser_, {});
    CloseAuxBrowser(browser_);
  }
}
void ExtensionManagerWindow::paintEvent(QPaintEvent* event) {
  QPainter painter(this);
  ui::PaintWindowBackdrop(painter, rect());
  painter.end();
  QDialog::paintEvent(event);
}
void ExtensionManagerWindow::Reload() {
  // Native WebUI observes developerPrivate.onItemStateChanged itself.
  if (!detail_folder_.isEmpty()) ShowExtension(detail_folder_);
}
void ExtensionManagerWindow::ShowExtension(const QString& folder) {
  detail_folder_ = folder;
  QString id;
  // Both store and unpacked extensions resolve through the live registry.
  if (!folder.isEmpty() && resolver_) id = resolver_(folder);
  QString next = QStringLiteral("chrome://extensions/");
  if (!id.isEmpty()) next += QStringLiteral("?id=") + id;
  if (next == target_url_) return;
  target_url_ = next;
  if (browser_) NavigateAuxBrowser(browser_, target_url_.toStdString());
}
void ExtensionManagerWindow::showEvent(QShowEvent* event) {
  ElaDialog::showEvent(event);
  EnsureBrowser();
  SyncBrowserBounds();
}
void ExtensionManagerWindow::EnsureBrowser() {
  if (browser_) return;
  const QPointer<ExtensionManagerWindow> guard(this);
  RECT bounds{};
  const qreal ratio = viewport_->devicePixelRatioF();
  bounds.right = std::lround(viewport_->width() * ratio);
  bounds.bottom = std::lround(viewport_->height() * ratio);
  browser_ = CreateAuxBrowser(reinterpret_cast<void*>(viewport_->winId()), bounds,
      target_url_.toStdString(), [guard] { if (guard) guard->browser_ = 0; },
      false, {}, [guard] {
        if (guard) { guard->SyncBrowserBounds(); FocusAuxBrowser(guard->browser_); }
      });
  SetAuxBrowserConsoleHandler(browser_, [guard](const std::string& message) {
    const std::string prefix = "__grancypher_pin__";
    if (!guard || message.rfind(prefix, 0) != 0) return;
    const auto object = QJsonDocument::fromJson(QByteArray::fromStdString(message.substr(prefix.size()))).object();
    const QString id = object.value(QStringLiteral("id")).toString();
    if (id.isEmpty() || !object.value(QStringLiteral("pinned")).isBool()) return;
    const bool pinned = object.value(QStringLiteral("pinned")).toBool();
    QMetaObject::invokeMethod(guard.data(), [guard, id, pinned] {
      if (guard && guard->pin_changed_) guard->pin_changed_(id, pinned);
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
  theme["border"] = ui::Role(ElaThemeType::BasicBorder).name();
  theme["accent"] = ui::Role(ElaThemeType::PrimaryNormal).name();
  theme["dark"] = ui::Dark();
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
