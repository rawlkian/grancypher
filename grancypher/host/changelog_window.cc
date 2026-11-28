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
    "<h3>1.0.20 更新</h3>"
    "<ol>"
    "<li>修复数字 1 左边的反引号键（<code>`</code>）绑定为速达键后，"
    "在游戏页面按下无反应的问题。已有绑定会直接生效。</li>"
    "</ol>"
    "<h3>1.0.19 更新</h3>"
    "<ol>"
    "<li>页面快捷键改为按鼠标悬停的网页触发，覆盖双窗格及后开的窗口，"
    "无需先点击切换焦点；输入框编辑仍受保护。</li>"
    "<li>鼠标离开网页区域时不触发已绑定的页面快捷键，"
    "避免 F5 等按键回退到焦点网页执行。</li>"
    "<li>修复鼠标快捷键只覆盖首个窗口、分屏后遗漏副窗格以及动作排队后目标漂移的问题，"
    "改善连续触发与跨窗格松键的稳定性。</li>"
    "<li>老板键统一隐藏和恢复同一程序目录内各配置的主窗口、独立窗口及弹窗。"
    "隐藏期间新出现的窗口也会收起，恢复时保留原先的显示状态，跳过已关闭窗口。</li>"
    "</ol>"
    "<h3>1.0.18 更新</h3>"
    "<ol>"
    "<li>修复新窗口加载时重复改写原窗口页面设置的问题："
    "初始化、滚动条和页面设置只应用到对应游戏窗口，减少对原画面布局的干扰。</li>"
    "<li>新窗口和新窗格继承当前页面设置，避免重新套用启动时的旧设置。</li>"
    "<li>补全程序内更新说明，同步最近两个版本的改动。</li>"
    "</ol>"
    "<h3>1.0.17 更新</h3>"
    "<ol>"
    "<li>用户配置管理增加上移、下移排序，保存后同步到账户启动菜单。</li>"
    "<li>拖动分屏分隔条时合并浏览器尺寸更新，复用页面圆角图像，减少重复绘制。</li>"
    "<li>限制每次缓存下载队列扫描量，减少大量任务连续占用界面线程；"
    "开启运行日志后可查看页面处理和缓存调度的耗时统计。</li>"
    "</ol>"
    "<p>CEF 保持当前正式版本，单窗格真实战斗卡顿仍在排查。</p>";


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
