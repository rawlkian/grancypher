#ifndef GRANCYPHER_HOST_ACCENT_SWATCH_H_
#define GRANCYPHER_HOST_ACCENT_SWATCH_H_
#include <QtWidgets/QAbstractButton>
#include <QtGui/QPainter>
#include "grancypher/host/ui_surface.h"
namespace grancypher {
class AccentSwatch : public QAbstractButton {
 public:
  AccentSwatch(const QColor& color, QWidget* parent, bool rainbow = false)
      : QAbstractButton(parent), color_(color), rainbow_(rainbow) {
    setFixedSize(26, 26);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover, true);
  }

  void setSelected(bool selected) {
    if (selected_ == selected) {
      return;
    }
    selected_ = selected;
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QRectF circle = QRectF(rect()).adjusted(5, 5, -5, -5);
    painter.setPen(Qt::NoPen);
    if (rainbow_) {
      QConicalGradient rainbow(circle.center(), 0);
      for (int i = 0; i <= 12; ++i)
        rainbow.setColorAt(i / 12.0, QColor::fromHsv((i * 30) % 360, 205, 235));
      painter.setBrush(rainbow);
    } else {
      painter.setBrush(color_);
    }
    painter.drawEllipse(circle);
    painter.setPen(QPen(QColor(0, 0, 0, ui::Dark() ? 80 : 40), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawEllipse(circle.adjusted(0.5, 0.5, -0.5, -0.5));
    if (selected_ || underMouse()) {
      QColor ring = ui::Role(ElaThemeType::PrimaryNormal);
      ring.setAlpha(selected_ ? 230 : 120);
      painter.setPen(QPen(ring, 2));
      painter.drawEllipse(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
    }
  }

 private:
  QColor color_;
  bool rainbow_ = false;
  bool selected_ = false;
};

}
#endif
