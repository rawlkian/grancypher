// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/changelog_window.h"

#include <algorithm>
#include <cmath>
#include <memory>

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

// 每次发版替换这段正文，只保留 kAppVersion 对应的更新说明。
constexpr char kCurrentReleaseNotes[] =
    "<p><b>网络代理</b>　新增「直接连接」模式，不经过任何代理直接访问游戏；"
    "可在 设置 → 网络 → 代理 中选择，改后需重启生效。</p>"
    "<p><b>设置界面</b>　重新整理功能分区，新增独立的「太郎」页，去掉冗长说明，"
    "改用提示气泡与占位文字，布局更紧凑。</p>"
    "<p><b>配置管理</b>　每个配置行新增「添加到桌面」和「打开配置文件夹」按钮，"
    "状态标签移到配置名后，列表更紧凑。</p>"
    "<p><b>侧边栏图标</b>　加深按重点色自动调配的图标颜色，提高对比度，保持原有线宽。</p>";

class ChangelogWindow : public ShellDialog {
 public:
  ChangelogWindow(QWidget* parent, bool offer_dont_show)
      : ShellDialog(parent) {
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
    const int dialog_width = std::min(476, area.width() - 32);
    setMinimumSize(std::min(350, dialog_width), 150);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 10, 16, 14);
    root->setSpacing(10);

    body_ = new QTextBrowser(this);
    body_->setObjectName(QStringLiteral("changelogBody"));
    body_->setOpenExternalLinks(false);
    body_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body_->setFocusPolicy(Qt::StrongFocus);
    body_->document()->setDocumentMargin(14);
    root->addWidget(body_, 1);

    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(0, 0, 0, 0);
    footer->setSpacing(12);
    if (offer_dont_show) {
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
    ok->setFixedHeight(32);
    ok->setMinimumWidth(80);
    ok->setBorderRadius(7);
    footer->addWidget(ok, 0, Qt::AlignVCenter);
    root->addLayout(footer);

    connect(ok, &QAbstractButton::clicked, this, [this] {
      suppressed_ = dont_show_ != nullptr && dont_show_->isChecked();
      LogApp("更新日志：已确认");
      accept();
    });

    ApplyTheme();
    const QMargins margins = root->contentsMargins();
    // Measure outside the browser so its current viewport cannot reset the width.
    const auto measurement = std::unique_ptr<QTextDocument>(body_->document()->clone());
    measurement->setTextWidth(dialog_width - margins.left() - margins.right() - 2);
    const int content_height = static_cast<int>(std::ceil(measurement->size().height()));
    const int chrome_height = getAppBarHeight() + margins.top() + margins.bottom() +
                              root->spacing() + footer->sizeHint().height() +
                              body_->frameWidth() * 2;
    resize(dialog_width, std::clamp(content_height + chrome_height, 150,
                                   std::max(150, std::min(440, area.height() - 32))));
    move(area.center() - rect().center());
    ok->setFocus(Qt::OtherFocusReason);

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
    const QString line =
        ui::Role(ElaThemeType::BasicBaseLine).name(QColor::HexArgb);
    body_->setStyleSheet(
        QStringLiteral("QTextBrowser{background:transparent;border:1px solid %1;"
                       "border-radius:9px;color:%2;}")
            .arg(line, text) +
        ui::ScrollBarStyle());
    body_->document()->setDefaultStyleSheet(
        QStringLiteral("body{color:%1;}"
                       "h2{font-size:22px;font-weight:700;margin:0 0 8px 0;}"
                       "p{margin:0 0 6px 0;}")
            .arg(text));
    body_->setHtml(QStringLiteral("<h2>%1</h2>")
                       .arg(QString::fromLatin1(kAppVersion)) +
                   QString::fromUtf8(kCurrentReleaseNotes));
  }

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
