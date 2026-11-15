// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/about_window.h"

#include <algorithm>
#include <utility>

#include <QtCore/QCoreApplication>
#include <QtCore/QEvent>
#include <QtCore/QPoint>
#include <QtCore/QString>
#include <QtCore/QUrl>
#include <QtCore/QVariant>
#include <QtGui/QCloseEvent>
#include <QtGui/QDesktopServices>
#include <QtGui/QFont>
#include <QtGui/QGuiApplication>
#include <QtGui/QIcon>
#include <QtGui/QPainter>
#include <QtGui/QPixmap>
#include <QtGui/QScreen>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

#include <ElaAppBar.h>
#include <ElaProgressBar.h>
#include <ElaPushButton.h>
#include <ElaText.h>
#include <ElaTheme.h>
#include <ElaToggleSwitch.h>

#include "grancypher/core/update_check.h"
#include "grancypher/host/changelog_window.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/ui_localization.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/update_service.h"
#include "grancypher/host/window_opacity.h"

namespace grancypher {
namespace {

constexpr int kWindowWidth = 480;
constexpr int kWindowHeight = 500;
constexpr int kTitleBarHeight = 30;
// 与设置页卡片一致：圆角 10、分节标题 15px、正文 13px、说明 12px。
constexpr int kLabelPixelSize = 13;
constexpr int kHintPixelSize = 12;
constexpr int kSectionPixelSize = 15;

QString Utf8(const char* text) {
  return QString::fromUtf8(text);
}

QString LabelStyle(ElaThemeType::ThemeColor role) {
  return QStringLiteral("color:%1;background:transparent;")
      .arg(ui::Role(role).name());
}

QLabel* MakeLabel(QWidget* parent,
                  const QString& text,
                  int pixel_size,
                  bool semibold,
                  ElaThemeType::ThemeColor role) {
  auto* label = new QLabel(text, parent);
  QFont font = label->font();
  font.setPixelSize(pixel_size);
  if (semibold) {
    font.setWeight(QFont::DemiBold);
  }
  label->setFont(font);
  label->setWordWrap(true);
  // 记下角色，明暗切换时整窗重刷，不留下按旧主题算出的字色。
  label->setProperty("ElaThemeRole", static_cast<int>(role));
  label->setStyleSheet(LabelStyle(role));
  return label;
}

// 卡片。版式照设置页：圆角 10、发丝描边、很淡的投影；材质生效时换成
// 半透明卡片层，让窗口背后的系统材质透出来。
class CardWidget : public QWidget {
 public:
  explicit CardWidget(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_StyledBackground, false);
    ui::AttachCardShadow(this);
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

// 卡片内的行分隔线。1px，颜色压到三成，是「分隔」而不是「边框」。
class HairLine : public QWidget {
 public:
  explicit HairLine(QWidget* parent) : QWidget(parent) {
    setFixedHeight(1);
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [this](ElaThemeType::ThemeMode) { update(); });
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    QColor line = ui::Role(ElaThemeType::BasicBaseLine);
    line.setAlpha(ui::Dark() ? 90 : 70);
    painter.fillRect(rect(), line);
  }
};

// 分节标题前的小竖条，和设置页同一个层级线索。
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

void AddSectionHeading(QVBoxLayout* column,
                       QWidget* parent,
                       const QString& title) {
  auto* heading = new QWidget(parent);
  auto* row = new QHBoxLayout(heading);
  row->setContentsMargins(0, 0, 0, 0);
  row->setSpacing(8);
  row->addWidget(new SectionMarker(heading), 0, Qt::AlignVCenter);
  auto* label = new ElaText(title, kSectionPixelSize, heading);
  label->setIsBold(true);
  row->addWidget(label, 0, Qt::AlignVCenter);
  row->addStretch(1);
  heading->setFixedHeight(22);
  column->addWidget(heading);
  column->addSpacing(6);
}

// 品牌名与标题栏同一套衬线字体，About 页才不像页面上随便一段正文。
QFont BrandFont(int pixel_size) {
  QFont font;
  font.setFamilies({QStringLiteral("Baskerville Old Face"),
                    QStringLiteral("Baskerville"),
                    QStringLiteral("Libre Baskerville"),
                    QStringLiteral("Palatino Linotype"),
                    QStringLiteral("Georgia"),
                    QStringLiteral("DejaVu Serif")});
  font.setStyleHint(QFont::Serif);
  font.setPixelSize(pixel_size);
  font.setWeight(QFont::Bold);
  font.setLetterSpacing(QFont::AbsoluteSpacing, 0.4);
  return font;
}

// ElaPushButton 的 sizeHint 没算它自己 paintEvent 的左右各 10 px 内边距，
// 英文/日文文案切换后会截掉首字。按当前 text 兜一层最小宽度。
class AutoWidthButton : public ElaPushButton {
 public:
  explicit AutoWidthButton(const QString& text, QWidget* parent)
      : ElaPushButton(text, parent) {}

  QSize sizeHint() const override {
    QSize hint = ElaPushButton::sizeHint();
    hint.setWidth(std::max(hint.width(),
                           fontMetrics().horizontalAdvance(text()) + 28));
    return hint;
  }

  QSize minimumSizeHint() const override { return sizeHint(); }
};

QString VersionLine() {
#if defined(_M_ARM64) || defined(__aarch64__)
  const QString architecture = QStringLiteral("arm64");
#else
  const QString architecture = QStringLiteral("x64");
#endif
  return QString::fromUtf8("版本 ") +
         QString::fromStdString(kAppVersion) + QStringLiteral(" · Windows ") +
         architecture;
}

}  // namespace

AboutWindow::AboutWindow(QWidget* parent,
                         AppSettings* settings,
                         UpdateService* updates,
                         Hooks hooks)
    : QWidget(parent),
      settings_(settings),
      updates_(updates),
      hooks_(std::move(hooks)) {
  // 固定尺寸，保留系统边框标志但不显示原生标题栏：NativeBackdropProbe 的
  // 非分层 alpha 通道要求窗口不是 FramelessWindowHint，标题栏交给 ElaAppBar
  // 自绘（它同时处理 NCCALCSIZE / 拖动 / 命中测试）。
  setWindowFlags(Qt::Dialog);
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(Utf8("Grancypher · 关于"));
  const QString app_icon_path = QCoreApplication::applicationDirPath() +
                                QStringLiteral("/assets/grancypher_icon.png");
  const QIcon app_icon(app_icon_path);
  if (!app_icon.isNull()) {
    setWindowIcon(app_icon);
  }
  setFixedSize(kWindowWidth, kWindowHeight);
  setProperty("GrancypherCustomFrame", true);
  setProperty("GrancypherShellWindow", true);
  if (settings_ != nullptr) {
    setWindowFlag(Qt::WindowStaysOnTopHint, settings_->window_always_on_top);
  }
  // 标题栏必须在建内容之前：ElaAppBar 会替窗口让出顶部边距。
  app_bar_ = new ElaAppBar(this);
  app_bar_->setAppBarHeight(kTitleBarHeight);
  app_bar_->setIsFixedSize(true);
  app_bar_->setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
  EnsureShellBackdrop(this);
  TrackWindowOpacity(this);
  ApplyWindowOpacity(this, settings_ != nullptr ? settings_->window_opacity
                                                : 1.0);

  BuildUi();

  // 居中到主窗口，再夹进屏幕工作区（旧版同样的两步）。
  QWidget* owner = parentWidget() != nullptr ? parentWidget()->window()
                                             : nullptr;
  QScreen* screen = owner != nullptr ? owner->screen()
                                     : QGuiApplication::primaryScreen();
  const QRect area = screen != nullptr ? screen->availableGeometry()
                                       : QRect(0, 0, kWindowWidth, kWindowHeight);
  QPoint target;
  if (owner != nullptr) {
    target = owner->frameGeometry().center() - rect().center() +
             QPoint(0, 0);
  } else if (screen != nullptr) {
    target = area.center() - rect().center();
  }
  target.setX(std::clamp(target.x(), area.left(),
                         std::max(area.left(), area.right() - width() + 1)));
  target.setY(std::clamp(target.y(), area.top(),
                         std::max(area.top(), area.bottom() - height() + 1)));
  move(target);
  LogApp("关于窗口：已创建 480x500 @ " +
         std::to_string(target.x()) + "," + std::to_string(target.y()));
}

AboutWindow::~AboutWindow() {
  LogApp("关于窗口：已销毁");
  // 窗口关掉时取消本窗口发起的任务。用共享标志区分「菜单发起的下载」，
  // 别把用户的另一条更新流程顺手掐了。
  if (check_active_ != nullptr && *check_active_ && updates_ != nullptr) {
    *check_active_ = false;
    updates_->Cancel();
  }
  if (download_active_ != nullptr && *download_active_ &&
      updates_ != nullptr) {
    *download_active_ = false;
    updates_->CancelDownload();
  }
}

void AboutWindow::BuildUi() {
  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(1, 1, 1, 1);
  root->setSpacing(0);

  // 内容滚动：窗口固定，日文 / 下载状态多行时滚动，而不是把底部内容裁掉。
  auto* scroll = new QScrollArea(this);
  ui::MakeScrollTransparent(scroll);
  scroll->setWidgetResizable(true);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* content = new QWidget(scroll);
  auto* column = new QVBoxLayout(content);
  // 上边距只留 20：标题栏下不再铺一条意味不明的空带。
  column->setContentsMargins(22, 20, 22, 20);
  column->setSpacing(0);
  scroll->setWidget(content);
  root->addWidget(scroll, 1);

  // ---- 头部：应用图标 + 品牌名 ----
  auto* header = new QWidget(content);
  header->setFixedHeight(80);
  auto* header_row = new QHBoxLayout(header);
  header_row->setContentsMargins(0, 0, 0, 0);
  header_row->setSpacing(16);

  auto* icon = new QLabel(header);
  icon->setFixedSize(72, 72);
  const QIcon app_icon(QCoreApplication::applicationDirPath() +
                       QStringLiteral("/assets/grancypher_icon.png"));
  if (!app_icon.isNull()) {
    icon->setPixmap(app_icon.pixmap(QSize(72, 72), devicePixelRatioF()));
  }
  header_row->addWidget(icon, 0, Qt::AlignVCenter);

  auto* title_box = new QWidget(header);
  auto* title_column = new QVBoxLayout(title_box);
  title_column->setContentsMargins(0, 0, 0, 0);
  title_column->setSpacing(2);
  auto* name = MakeLabel(title_box, QStringLiteral("Grancypher"), 28, true,
                         ElaThemeType::BasicText);
  name->setFont(BrandFont(28));
  title_column->addWidget(name);
  title_column->addWidget(MakeLabel(title_box, VersionLine(), kHintPixelSize,
                                    false, ElaThemeType::BasicDetailsText));
  title_column->addWidget(MakeLabel(
      title_box, Utf8("专为《碧蓝幻想》设计的桌面浏览器。"), 13, false,
      ElaThemeType::BasicText));
  header_row->addWidget(title_box, 1);
  column->addWidget(header);
  column->addSpacing(18);

  // ---- 更新 ----
  AddSectionHeading(column, content, Tr("更新"));
  auto* update_card = new CardWidget(content);
  auto* update_layout = new QVBoxLayout(update_card);
  update_layout->setContentsMargins(0, 1, 0, 1);
  update_layout->setSpacing(0);

  auto* startup_row = new QWidget(update_card);
  startup_row->setMinimumHeight(46);
  auto* startup_layout = new QHBoxLayout(startup_row);
  startup_layout->setContentsMargins(14, 8, 14, 8);
  startup_layout->setSpacing(12);
  startup_layout->addWidget(MakeLabel(startup_row, Utf8("启动时检查更新"),
                                      kLabelPixelSize, false,
                                      ElaThemeType::BasicText),
                            1, Qt::AlignVCenter);
  startup_check_ = new ElaToggleSwitch(startup_row);
  if (settings_ != nullptr) {
    startup_check_->setIsToggled(settings_->check_for_updates_on_startup);
  }
  startup_layout->addWidget(startup_check_, 0, Qt::AlignVCenter);
  QObject::connect(startup_check_, &ElaToggleSwitch::toggled, this,
                   [this](bool checked) {
                     if (!hooks_.set_check_for_updates) {
                       return;
                     }
                     const std::string error =
                         hooks_.set_check_for_updates(checked);
                     if (!error.empty() && status_ != nullptr) {
                       status_->setText(Utf8("保存失败：") +
                                        QString::fromStdString(error));
                     }
                   });
  update_layout->addWidget(startup_row);
  update_layout->addWidget(new HairLine(update_card));

  auto* update_row = new QWidget(update_card);
  auto* update_row_layout = new QVBoxLayout(update_row);
  update_row_layout->setContentsMargins(14, 12, 14, 12);
  update_row_layout->setSpacing(8);

  status_ = new ElaText(Tr("尚未检查更新。"), kHintPixelSize, update_row);
  status_->setWordWrap(true);
  update_row_layout->addWidget(status_);

  release_link_ = new QLabel(update_row);
  release_link_->setOpenExternalLinks(true);
  release_link_->setTextFormat(Qt::RichText);
  release_link_->setStyleSheet(
      QStringLiteral("background:transparent;color:%1;")
          .arg(ui::Role(ElaThemeType::PrimaryNormal).name()));
  release_link_->hide();
  update_row_layout->addWidget(release_link_);

  progress_ = new ElaProgressBar(update_row);
  progress_->setMinimum(0);
  progress_->setMaximum(1000);
  progress_->setValue(0);
  progress_->hide();
  update_row_layout->addWidget(progress_);

  auto* button_row = new QHBoxLayout();
  button_row->setContentsMargins(0, 0, 0, 0);
  button_row->setSpacing(8);
  check_button_ = new AutoWidthButton(Utf8("检查更新"), update_row);
  install_button_ = new AutoWidthButton(Utf8("下载并更新"), update_row);
  cancel_button_ = new AutoWidthButton(Utf8("取消"), update_row);
  changelog_button_ = new AutoWidthButton(Tr("更新日志"), update_row);
  // ElaPushButton 的默认最小宽度按四个字算，「下载并更新」会被截掉最后一字。
  install_button_->setMinimumWidth(96);
  cancel_button_->setMinimumWidth(64);
  install_button_->hide();
  cancel_button_->hide();
  button_row->addWidget(changelog_button_);
  button_row->addStretch(1);
  button_row->addWidget(check_button_);
  button_row->addWidget(install_button_);
  button_row->addWidget(cancel_button_);
  update_row_layout->addLayout(button_row);

  update_layout->addWidget(update_row);
  column->addWidget(update_card);

  // 留白放在两块之间，底部就不会空出一大条。
  column->addStretch(1);

  // ---- 关于 ----
  AddSectionHeading(column, content, Tr("关于"));
  auto* info_card = new CardWidget(content);
  auto* info_layout = new QVBoxLayout(info_card);
  info_layout->setContentsMargins(14, 12, 14, 12);
  info_layout->setSpacing(8);
  info_layout->addWidget(MakeLabel(info_card, Utf8("作者：空野汰輝"), 13,
                                   false, ElaThemeType::BasicText));
  info_layout->addWidget(new HairLine(info_card));
  info_layout->addWidget(MakeLabel(info_card,
                                   Utf8("基于 Qt 6 与 Chromium（CEF）"),
                                   kHintPixelSize, false,
                                   ElaThemeType::BasicDetailsText));
  info_layout->addWidget(MakeLabel(info_card,
                                   Utf8("© 2026 空野汰輝。保留所有权利。"),
                                   kHintPixelSize, false,
                                   ElaThemeType::BasicDetailsText));
  info_layout->addWidget(MakeLabel(
      info_card, Utf8("非官方应用。游戏相关名称及素材版权归各自权利人所有。"),
      kHintPixelSize, false, ElaThemeType::BasicDetailsText));
  column->addWidget(info_card);

  QObject::connect(check_button_, &QAbstractButton::clicked, this,
                   [this] { CheckForUpdates(); });
  QObject::connect(changelog_button_, &QAbstractButton::clicked, this,
                   [this] { ShowChangelogWindow(this, false); });
  QObject::connect(install_button_, &QAbstractButton::clicked, this,
                   [this] { BeginDownload(); });
  QObject::connect(cancel_button_, &QAbstractButton::clicked, this,
                   [this] { CancelDownload(); });

  // Ela 控件自己跟随明暗切换，样式表里的字色要在这里重刷。
  ui::AttachAccentChangedHook(this, [this] {
    if (release_link_ != nullptr)
      release_link_->setStyleSheet(
          QStringLiteral("background:transparent;color:%1;")
              .arg(ui::Role(ElaThemeType::PrimaryNormal).name()));
  });
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                   [this](ElaThemeType::ThemeMode) {
                     for (QLabel* label : findChildren<QLabel*>()) {
                       const QVariant role = label->property("ElaThemeRole");
                       if (!role.isValid()) {
                         continue;
                       }
                       label->setStyleSheet(LabelStyle(
                           static_cast<ElaThemeType::ThemeColor>(
                               role.toInt())));
                     }
                     if (release_link_ != nullptr) {
                       release_link_->setStyleSheet(
                           QStringLiteral("background:transparent;color:%1;")
                               .arg(ui::Role(ElaThemeType::PrimaryNormal)
                                        .name()));
                     }
                   });
}

void AboutWindow::SetAlwaysOnTop(bool enabled) {
  setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
  if (isVisible()) {
    show();
  }
}

void AboutWindow::ShowRelease(const AppRelease& release) {
  release_ = release;
  has_release_ = true;
  const QString version =
      QString::fromStdString(FormatAppVersion(release.version));
  status_->setText(
      Tr("发现新版本 {0}").replace(QStringLiteral("{0}"), version));
  if (!release.page_url.empty()) {
    release_link_->setText(
        QStringLiteral("<a href=\"%1\">%2</a>")
            .arg(QString::fromStdString(release.page_url),
                 Tr("查看发布说明")));
    release_link_->setVisible(true);
  } else {
    release_link_->hide();
  }
  install_button_->setVisible(release.has_asset);
  if (!release.has_asset) {
    status_->setText(
        status_->text() + QStringLiteral("\n") +
        Tr("未找到适配当前架构且可校验的更新包，请前往 Release 手动下载。"));
  }
  LogApp("关于窗口：发现新版本 " +
         FormatAppVersion(release.version));
}

void AboutWindow::CheckForUpdates() {
  if (updates_ == nullptr) {
    return;
  }
  if (updates_->busy()) {
    status_->setText(Tr("正在检查更新…"));
    return;
  }
  LogApp("关于窗口：检查更新");
  check_button_->setEnabled(false);
  install_button_->setEnabled(false);
  status_->setText(Tr("正在检查更新…"));

  check_active_ = std::make_shared<bool>(true);
  const QPointer<AboutWindow> self(this);
  const std::shared_ptr<bool> active = check_active_;
  updates_->CheckAsync([self, active](UpdateCheckResult result) {
    if (!self || !*active) {
      return;
    }
    *active = false;
    self->HandleCheckResult(result);
  });
}

void AboutWindow::HandleCheckResult(const UpdateCheckResult& result) {
  check_button_->setEnabled(true);
  install_button_->setEnabled(true);
  switch (result.status) {
    case UpdateCheckResult::Status::kNoUpdate:
      has_release_ = false;
      install_button_->hide();
      release_link_->hide();
      status_->setText(Tr("当前已是最新版本。"));
      break;
    case UpdateCheckResult::Status::kUpdate:
      ShowRelease(result.release);
      break;
    case UpdateCheckResult::Status::kFailed:
      status_->setText(
          Tr("检查更新失败：") + QString::fromStdString(result.error));
      break;
  }
}

void AboutWindow::BeginDownload() {
  if (updates_ == nullptr || !has_release_ || !release_.has_asset ||
      updates_->downloading()) {
    return;
  }
  LogApp("关于窗口：下载并更新 " +
         FormatAppVersion(release_.version));
  check_button_->setEnabled(false);
  install_button_->setEnabled(false);
  progress_->setValue(0);
  progress_->show();
  cancel_button_->show();
  status_->setText(Tr("正在下载更新…"));

  download_active_ = std::make_shared<bool>(true);
  const QPointer<AboutWindow> self(this);
  const std::shared_ptr<bool> active = download_active_;
  updates_->DownloadAsync(
      release_, settings_ && settings_->accelerate_update_downloads,
      [self, active](qint64 received, qint64 total) {
        if (!self || !*active) {
          return;
        }
        self->progress_->setValue(
            total > 0 ? static_cast<int>(received * 1000 / total) : 0);
        self->status_->setText(
            Tr("正在下载更新… %1 / %2 MB")
                .arg(received / (1024.0 * 1024.0), 0, 'f', 1)
                .arg(total / (1024.0 * 1024.0), 0, 'f', 1));
      },
      [self, active](UpdateDownloadResult result) {
        if (!self || !*active) {
          return;
        }
        *active = false;
        self->HandleDownloadResult(result);
      });
}

void AboutWindow::HandleDownloadResult(const UpdateDownloadResult& result) {
  progress_->hide();
  cancel_button_->hide();
  check_button_->setEnabled(true);
  install_button_->setEnabled(true);

  if (result.status == UpdateDownloadResult::Status::kFailed) {
    status_->setText(Tr("更新失败：") +
                     QString::fromStdString(result.error));
    install_button_->setVisible(has_release_ && release_.has_asset);
    return;
  }

  status_->setText(Tr("更新包已校验，等待安装。"));
  const QMessageBox::StandardButton answer = QMessageBox::question(
      this, Tr("安装更新"),
      Tr("更新包已校验。安装将关闭当前程序，完成后重新打开当前账户。"
         "请先关闭其他账户窗口。"),
      QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
  if (answer != QMessageBox::Yes) {
    return;
  }
  if (hooks_.save_settings) {
    hooks_.save_settings();
  }
  const QString profile =
      hooks_.profile_name ? hooks_.profile_name() : QString();
  status_->setText(Tr("正在启动更新…"));
  check_button_->setEnabled(false);
  install_button_->setEnabled(false);
  const QPointer<AboutWindow> self(this);
  updates_->StartApply(
      result.package_path, result.payload_root, result.installer, profile,
      [self](const UpdateApplyResult& applied) {
        if (!self) {
          return;
        }
        self->check_button_->setEnabled(true);
        self->install_button_->setEnabled(true);
        if (!applied.started) {
          QMessageBox::warning(
              self, Tr("安装更新失败"),
              QString::fromStdString(applied.error));
          self->status_->setText(Tr("安装更新失败：") +
                                 QString::fromStdString(applied.error));
          return;
        }
        LogApp("关于窗口：更新脚本已就绪，关闭主窗口");
        if (self->hooks_.close_for_update) {
          self->hooks_.close_for_update();
        }
      });
}

void AboutWindow::CancelDownload() {
  if (download_active_ != nullptr && *download_active_) {
    *download_active_ = false;
  }
  if (updates_ != nullptr) {
    updates_->CancelDownload();
  }
  progress_->hide();
  cancel_button_->hide();
  check_button_->setEnabled(true);
  install_button_->setEnabled(true);
  install_button_->setVisible(has_release_ && release_.has_asset);
  status_->setText(Tr("更新已取消。"));
}

void AboutWindow::closeEvent(QCloseEvent* event) {
  LogApp("关于窗口：收到关闭请求");
  QWidget::closeEvent(event);
}

void AboutWindow::paintEvent(QPaintEvent* event) {
  QWidget::paintEvent(event);
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing, true);
  // 和主窗口 / 设置页同一块表面：纯色时是 WindowBase 渐变，材质生效时
  // 让出透明像素给 DWM。标题栏、内容区之间不再画分隔线。
  ui::PaintWindowBackdrop(painter, rect());
}

bool AboutWindow::nativeEvent(const QByteArray& eventType,
                              void* message,
                              qintptr* result) {
  // ElaAppBar 会把标题栏按钮的最小宽度写进 WM_GETMINMAXINFO，收到后 Qt
  // 不再自己按 setFixedSize 的 min==max 兜底，窗口会被撑宽。固定尺寸窗口
  // 把这条消息让回 Qt。
  if (app_bar_ != nullptr && app_bar_->getIsFixedSize() &&
      eventType == "windows_generic_MSG" && message != nullptr &&
      static_cast<MSG*>(message)->message == WM_GETMINMAXINFO) {
    return QWidget::nativeEvent(eventType, message, result);
  }
  if (app_bar_ != nullptr) {
    const int handled =
        app_bar_->takeOverNativeEvent(eventType, message, result);
    if (handled != -1) {
      return handled != 0;
    }
  }
  return QWidget::nativeEvent(eventType, message, result);
}

}  // namespace grancypher
