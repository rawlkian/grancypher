// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳窗口的圆角 + 发丝边框。
//
// ElaWindow（主窗口）自带一层 SkyboundWindowFrame，但 ElaDialog（设置、
// 书签管理器、扩展管理、图标管理、关于）没有：它们的客户区一直画到
// 窗口边缘，和主窗口放在一起看就成了「一块方板」。这里把同样的画法
// 抽出来，给所有挂了 GrancypherShellWindow 的窗口补一层覆盖控件。
//
// 边框用 width 0 的 cosmetic pen：正好一个设备像素，125% / 150% 缩放下
// 不会摊成两像素的灰边。

#ifndef GRANCYPHER_HOST_SHELL_FRAME_H_
#define GRANCYPHER_HOST_SHELL_FRAME_H_

#include <QtCore/QEvent>
#include <QtCore/QObject>
#include <QtCore/QRectF>
#include <QtGui/QColor>
#include <QtGui/QPainter>
#include <QtGui/QPen>
#include <QtWidgets/QWidget>

#include <ElaSkyboundPaint.h>
#include <ElaTheme.h>

namespace grancypher {

class ShellFrameOverlay : public QWidget {
 public:
  explicit ShellFrameOverlay(QWidget* window) : QWidget(window) {
    setObjectName("GrancypherShellFrame");
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    window->installEventFilter(this);
    setGeometry(window->rect());
    raise();
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    QWidget* window = parentWidget();
    if (watched == window &&
        (event->type() == QEvent::Resize || event->type() == QEvent::Show ||
         event->type() == QEvent::LayoutRequest)) {
      setGeometry(window->rect());
      // 内容和 AppBar 都是构造后才加进来的，显示时要把边框重新提到最上层。
      raise();
      update();
    }
    return false;
  }

  void paintEvent(QPaintEvent*) override {
    QWidget* window = parentWidget();
    if (window == nullptr || window->isMaximized() || window->isFullScreen()) {
      return;
    }
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor border = ElaSkyboundPaint::color(ElaThemeType::BasicBorderDeep);
    if (window->property("GrancypherNativeBackdrop").toBool()) {
      border.setAlpha(ElaSkyboundPaint::dark() ? 160 : 120);
    }
    QPen pen(border);
    pen.setWidth(0);
    painter.setPen(pen);
    painter.setBrush(Qt::NoBrush);
    const qreal hairline = 0.5 / devicePixelRatioF();
    const QRectF outline =
        QRectF(rect()).adjusted(hairline, hairline, -hairline, -hairline);
    if (window->property("GrancypherRoundedFrame").toBool()) {
      painter.drawRoundedRect(outline, 8, 8);
    } else {
      painter.drawRect(outline);
    }
  }
};

inline void EnsureShellFrame(QWidget* window) {
  if (window == nullptr) {
    return;
  }
  // ElaWindow 自带 SkyboundWindowFrame；再叠一层只会把同一条发丝线画两遍。
  if (window->findChild<QWidget*>("SkyboundWindowFrame",
                                  Qt::FindDirectChildrenOnly) != nullptr) {
    return;
  }
  if (window->findChild<QWidget*>("GrancypherShellFrame",
                                  Qt::FindDirectChildrenOnly) != nullptr) {
    return;
  }
  new ShellFrameOverlay(window);
}

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SHELL_FRAME_H_
