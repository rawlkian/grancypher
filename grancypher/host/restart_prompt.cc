// Copyright 2026 Grancypher. All rights reserved.
//
// 「需要重启」提示框实现。布局尺寸全是算出来的：说明文字要按真实宽度
// 换行后才量得出高度，写死一个高度在字号偏大的系统上会被裁掉。

#include "grancypher/host/restart_prompt.h"

#include <algorithm>
#include <memory>

#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtGui/QFontMetrics>
#include <QtGui/QGuiApplication>
#include <QtGui/QPainter>
#include <QtGui/QScreen>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

#include <ElaIcon.h>
#include <ElaPushButton.h>
#include <ElaText.h>
#include <ElaTheme.h>

#include "grancypher/host/host_log.h"
#include "grancypher/host/shell_dialog.h"
#include "grancypher/host/ui_surface.h"

namespace grancypher {
namespace {

constexpr int kBodyPixelSize = 13;
constexpr int kHintPixelSize = 12;
constexpr int kWindowWidth = 460;
constexpr int kSideMargin = 16;
constexpr int kCardPadding = 16;
constexpr int kIconBox = 34;
constexpr int kIconGap = 14;
constexpr int kCardTextLeft = kCardPadding + kIconBox + kIconGap;
constexpr int kCardTextRight = 16;
constexpr int kAppBarHeight = 30;

// 按固定宽度换行后的文字高度。QLabel 自己会把换行结果藏起来，只能提前
// 用同一套字体度量量一遍。
int WrappedHeight(const QFont& font, const QString& text, int width) {
  const QFontMetrics metrics(font);
  return metrics
      .boundingRect(QRect(0, 0, width, 10000), Qt::TextWordWrap, text)
      .height();
}

// 说明卡片：左边信息图标，右边一段说明。卡片是外壳里唯一「比表面高一层」
// 的元素，画法统一走 ui::PaintCard。
class NoticeCard : public QWidget {
 public:
  NoticeCard(const QString& text, int card_width, QWidget* parent)
      : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(kCardTextLeft, 14, kCardTextRight, 14);
    column->setSpacing(0);

    const int text_width = card_width - kCardTextLeft - kCardTextRight;
    auto* body = new ElaText(text, kBodyPixelSize, this);
    body->setWordWrap(true);
    body->setFixedHeight(WrappedHeight(body->font(), text, text_width) + 2);
    column->addWidget(body);

    setFixedHeight(body->height() + 28);
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    ui::PaintCard(painter, card, 10.0, this);

    const QRectF circle(card.left() + kCardPadding, card.top() + 14, kIconBox,
                        kIconBox);
    QColor tint = ui::Role(ElaThemeType::PrimaryNormal);
    tint.setAlpha(ui::Dark() ? 46 : 28);
    painter.setPen(Qt::NoPen);
    painter.setBrush(tint);
    painter.drawEllipse(circle);

    ElaIcon::getInstance()
        ->getElaIcon(ElaIconType::CircleInfo, 16,
                     ui::Role(ElaThemeType::PrimaryNormal))
        .paint(&painter, circle.adjusted(9, 9, -9, -9).toRect());
  }
};

}  // namespace

QDialog* ShowRestartPrompt(QWidget* parent, RestartLauncher restart,
                           std::function<void(bool)> completed) {
  auto* owned_dialog = new ShellDialog(parent);
  owned_dialog->setAttribute(Qt::WA_DeleteOnClose);
  ShellDialog& dialog = *owned_dialog;
  dialog.setWindowTitle(QString::fromUtf8("需要重启"));
  dialog.setWindowButtonFlags(ElaAppBarType::CloseButtonHint);
  dialog.setAppBarHeight(kAppBarHeight);
  dialog.setIsFixedSize(true);

  const int card_width = kWindowWidth - 2 * kSideMargin;
  auto* card = new NoticeCard(
      QString::fromUtf8(
          "界面语言、代理、User-Agent、GPU 硬件加速、图形后端、缓存目录及"
          "进程名伪装的更改，需要重启程序后才会生效。"),
      card_width, &dialog);

  auto* hint = new ElaText(
      QString::fromUtf8(
          "立即重启会先启动新实例，再关闭当前窗口；选择「稍后」则保留已保存"
          "的设置，下次打开时生效。"),
      kHintPixelSize, &dialog);
  hint->setWordWrap(true);
  hint->setFixedHeight(
      WrappedHeight(hint->font(), hint->text(), card_width) + 2);
  // 失败时同一行改成危险色，不再叠一个消息框。
  auto error_shown = std::make_shared<bool>(false);
  const auto restyle_hint = [hint, error_shown] {
    const ElaThemeType::ThemeColor role =
        *error_shown ? ElaThemeType::StatusDanger
                     : ElaThemeType::BasicDetailsText;
    hint->setStyleSheet(
        QStringLiteral("color:%1;").arg(ui::Role(role).name()));
  };
  restyle_hint();
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, hint,
                   [restyle_hint](ElaThemeType::ThemeMode) { restyle_hint(); });

  auto* later = new ElaPushButton(QString::fromUtf8("稍后"), &dialog);
  auto* restart_now = new ElaPushButton(QString::fromUtf8("立即重启"), &dialog);
  for (ElaPushButton* button : {later, restart_now}) {
    button->setMinimumWidth(96);
    button->setProperty("_grancypher_i18n_autosize", true);
  }
  restart_now->setProperty("skyboundPrimary", true);
  // 回车落在「稍后」上：点错重启会打断正在看的页面。
  later->setDefault(true);

  auto* root = new QVBoxLayout(&dialog);
  // 30 高的 AppBar 已经由窗口边距让出，这里只留内容边距。
  root->setContentsMargins(kSideMargin, 12, kSideMargin, 14);
  root->setSpacing(10);
  root->addWidget(card);
  root->addWidget(hint);
  auto* actions = new QHBoxLayout();
  actions->setContentsMargins(0, 0, 0, 0);
  actions->setSpacing(8);
  actions->addStretch(1);
  actions->addWidget(later);
  actions->addWidget(restart_now);
  root->addLayout(actions);

  // 所有子项高度都已固定，totalSizeHint 已经把窗口的标题栏边距算进去了
  // （QLayout::totalSizeHint 会加窗口自身的 contentsMargins），再补一次就是
  // 多留一整条标题栏的空白。
  dialog.setFixedSize(kWindowWidth, root->totalSizeHint().height());

  QWidget* owner = parent != nullptr ? parent->window() : nullptr;
  QScreen* screen = owner != nullptr ? owner->screen()
                                     : QGuiApplication::primaryScreen();
  const QRect area = screen != nullptr
                         ? screen->availableGeometry()
                         : QRect(0, 0, kWindowWidth, dialog.height());
  QPoint target;
  if (owner != nullptr) {
    target = owner->frameGeometry().center() -
             QPoint(dialog.width() / 2, dialog.height() / 2);
  } else {
    target = area.center() -
             QPoint(dialog.width() / 2, dialog.height() / 2);
  }
  target.setX(std::clamp(target.x(), area.left(),
                         std::max(area.left(),
                                  area.right() - dialog.width() + 1)));
  target.setY(std::clamp(target.y(), area.top(),
                         std::max(area.top(),
                                  area.bottom() - dialog.height() + 1)));
  dialog.move(target);
  LogApp("重启提示：已弹出");

  QObject::connect(later, &QAbstractButton::clicked, &dialog,
                   &QDialog::reject);
  QObject::connect(restart_now, &QAbstractButton::clicked, &dialog,
                   [&dialog, restart, hint, error_shown, restyle_hint] {
                     if (!restart) {
                       dialog.accept();
                       return;
                     }
                     QString error;
                     if (restart(&error)) {
                       dialog.accept();
                       return;
                     }
                     *error_shown = true;
                     restyle_hint();
                     hint->setText(
                         QString::fromUtf8("重启失败：") +
                         (error.isEmpty()
                              ? QString::fromUtf8("无法启动新实例，请手动重开程序。")
                              : error));
                   });

  QObject::connect(&dialog, &QDialog::finished, &dialog,
                   [completed = std::move(completed)](int result) {
                     if (completed) completed(result == QDialog::Accepted);
                   });
  dialog.open();
  return owned_dialog;
}

}  // namespace grancypher
