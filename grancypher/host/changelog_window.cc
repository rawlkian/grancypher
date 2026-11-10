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
    "<h3>太郎</h3>"
    "<ol>"
    "<li>支持设置默认启动方式（侧边栏 / 弹出窗口）。</li>"
    "<li>弹出窗口模式与主窗体融为一体，同时激活、最小化、置顶。</li>"
    "<li>侧边栏模式直接左右拖放调节大小。</li>"
    "<li>侧边栏去除顶部标题栏，现在通过太郎图标本身开启/关闭侧边栏。</li>"
    "<li>弹出窗口模式支持 Ctrl + 滚轮缩放页面。</li>"
    "<li>添加了太郎背景自定义个性化，透明度等功能。</li>"
    "</ol>"
    "<h3>自动页面裁切</h3>"
    "<ol>"
    "<li>添加了全局开关。</li>"
    "<li>添加了适用场景开关，可以按需选择是否适用。</li>"
    "</ol>"
    "<h3>问题修复</h3>"
    "<ol>"
    "<li>游戏界面静音恢复正常工作。</li>"
    "<li>修复了伪装成 Chrome.exe 时，无法启动其他配置的问题。</li>"
    "<li>修复了取消伪装成 Chrome.exe 时，后台检测自身失败导致循环尝试重启的问题。</li>"
    "<li>修复了书签栏图标显示的模式，更加统一，提升了清晰度。</li>"
    "<li>修复了插件图标无法移动到工具区顶端的问题。</li>"
    "<li>修复了拖拽图标时，会强制重置各侧栏区大小的问题。</li>"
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
