// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/changelog_window.h"

#include <algorithm>

#include <QtCore/QString>
#include <QtGui/QFont>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/QTextDocument>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QTextBrowser>
#include <QtWidgets/QVBoxLayout>

#include <ElaCheckBox.h>
#include <ElaPushButton.h>
#include <ElaTheme.h>

#include "grancypher/core/update_check.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/shell_dialog.h"
#include "grancypher/host/ui_localization.h"
#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace {

// 发布说明正文。它是发布内容而不是界面文案，四种语言各写一份的收益不大，
// 这里保持中文原文；标题、按钮和复选框仍走界面词典。
constexpr char kChangelogSections[] =
    "<h3>显卡与流畅度</h3>"
    "<ol>"
    "<li>默认图形路径改回与旧版 WebView2 一致：不再强制指定图形后端或"
    "显卡，交给内核自行选择，修复部分 A 卡用户的卡顿。</li>"
    "<li>「图形后端」「优先使用高性能显卡」「指定显卡」移入"
    "「设置 → 诊断 → 开发者模式」，默认随内核选择。</li>"
    "</ol>"
    "<h3>更新提示</h3>"
    "<ol>"
    "<li>启动时检查到新版本会弹出提示，可立即下载更新或稍后，仍不会"
    "自动下载。</li>"
    "<li>选择「跳过此版本」后，同一版本不再提示。</li>"
    "</ol>";

class ChangelogWindow : public ShellDialog {
 public:
  ChangelogWindow(QWidget* parent, bool offer_dont_show)
      : ShellDialog(parent), offer_dont_show_(offer_dont_show) {
    setObjectName(QStringLiteral("changelogWindow"));
    setWindowTitle(Tr("更新日志"));
    setProperty("_grancypher_i18n_windowTitle", QString::fromUtf8("更新日志"));
    setWindowModality(Qt::ApplicationModal);

    QFont body_font;
    body_font.setFamilies({QStringLiteral("Segoe UI"),
                           QStringLiteral("Microsoft YaHei UI")});
    body_font.setPixelSize(13);
    setFont(body_font);

    const QRect area = parent != nullptr && parent->screen() != nullptr
                           ? parent->screen()->availableGeometry()
                           : QGuiApplication::primaryScreen() != nullptr
                                 ? QGuiApplication::primaryScreen()
                                       ->availableGeometry()
                                 : QRect(0, 0, 1200, 800);
    resize(std::min(600, area.width() - 40), std::min(640, area.height() - 40));
    setMinimumSize(std::min(420, area.width() - 40),
                   std::min(360, area.height() - 40));
    move(area.center() - rect().center());

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(24, 14, 24, 20);
    root->setSpacing(12);

    body_ = new QTextBrowser(this);
    body_->setObjectName(QStringLiteral("changelogBody"));
    body_->setOpenExternalLinks(false);
    body_->setFocusPolicy(Qt::StrongFocus);
    root->addWidget(body_, 1);

    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(0, 0, 0, 0);
    footer->setSpacing(12);
    if (offer_dont_show_) {
      dont_show_ = new ElaCheckBox(
          QString::fromUtf8("下次更新前不再弹出"), this);
      dont_show_->setObjectName(QStringLiteral("changelogDontShow"));
      dont_show_->setFont(body_font);
      footer->addWidget(dont_show_, 0, Qt::AlignVCenter);
    }
    footer->addStretch(1);
    auto* ok = new ElaPushButton(QString::fromUtf8("确定"), this);
    ok->setObjectName(QStringLiteral("changelogOk"));
    ok->setProperty("skyboundPrimary", true);
    ok->setDefault(true);
    ok->setFixedHeight(36);
    ok->setMinimumWidth(96);
    ok->setBorderRadius(8);
    footer->addWidget(ok, 0, Qt::AlignVCenter);
    root->addLayout(footer);

    connect(ok, &QAbstractButton::clicked, this, [this] {
      suppressed_ = dont_show_ != nullptr && dont_show_->isChecked();
      LogApp("更新日志：已确认");
      accept();
    });

    ApplyTheme();
    ui::AttachAccentChangedHook(this, [this] { ApplyTheme(); });
    connect(eTheme, &ElaTheme::themeModeChanged, this,
            [this](ElaThemeType::ThemeMode) { ApplyTheme(); });
    LogApp(std::string("更新日志：已打开 ") + kAppVersion);
  }

  bool suppressed() const { return suppressed_; }

 private:
  void ApplyTheme() {
    const QString text =
        ui::Role(ElaThemeType::BasicText).name(QColor::HexArgb);
    body_->setStyleSheet(
        QStringLiteral("QTextBrowser{background:transparent;border:none;"
                       "color:%1;}")
            .arg(text) +
        ui::ScrollBarStyle());
    body_->document()->setDefaultStyleSheet(
        QStringLiteral("body{color:%1;}"
                       "h2{font-size:18px;margin:0 0 8px 0;}"
                       "h3{font-size:14px;margin:14px 0 4px 0;}"
                       "ol{margin:0 0 0 18px;}"
                       "li{margin:2px 0;}")
            .arg(text));
    body_->setHtml(QStringLiteral("<h2>%1 %2</h2>")
                       .arg(QString::fromStdString(kAppVersion), Tr("更新日志")) +
                   QString::fromUtf8(kChangelogSections));
  }

  bool offer_dont_show_ = false;
  bool suppressed_ = false;
  QTextBrowser* body_ = nullptr;
  ElaCheckBox* dont_show_ = nullptr;
};

}  // namespace

bool ShowChangelogWindow(QWidget* parent, bool offer_hide_until_next_update) {
  ChangelogWindow dialog(parent, offer_hide_until_next_update);
  dialog.exec();
  return dialog.suppressed();
}

}  // namespace grancypher
