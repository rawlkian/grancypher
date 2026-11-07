// Theme-aware accent picker, sharing the shell's material and controls.
#ifndef GRANCYPHER_HOST_ACCENT_COLOR_DIALOG_H_
#define GRANCYPHER_HOST_ACCENT_COLOR_DIALOG_H_

#include <algorithm>
#include <functional>
#include <QtCore/QRegularExpression>
#include <QtCore/QSignalBlocker>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QRegularExpressionValidator>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QSlider>
#include <QtWidgets/QVBoxLayout>
#include <ElaLineEdit.h>
#include <ElaPushButton.h>
#include <ElaSpinBox.h>
#include <ElaText.h>
#include "grancypher/host/shell_dialog.h"

namespace grancypher {

class AccentColorPlane : public QWidget {
 public:
  explicit AccentColorPlane(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(160);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
    setAccessibleName(QString::fromUtf8("颜色区域"));
  }
  void SetColor(const QColor& color) {
    if (color.hsvHueF() >= 0) hue_ = color.hsvHueF();
    saturation_ = color.hsvSaturationF();
    value_ = color.valueF();
    update();
  }
  void SetHue(int hue) { hue_ = hue / 360.0; update(); }
  std::function<void(const QColor&)> changed;
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF area = QRectF(rect()).adjusted(4, 4, -4, -4);
    QPainterPath shape;
    shape.addRoundedRect(area, 6, 6);
    painter.save();
    painter.setClipPath(shape);
    painter.fillRect(area, QColor::fromHsvF(hue_, 1, 1));
    QLinearGradient white(area.topLeft(), area.topRight());
    white.setColorAt(0, Qt::white);
    white.setColorAt(1, QColor(255, 255, 255, 0));
    painter.fillRect(area, white);
    QLinearGradient black(area.topLeft(), area.bottomLeft());
    black.setColorAt(0, QColor(0, 0, 0, 0));
    black.setColorAt(1, Qt::black);
    painter.fillRect(area, black);
    painter.restore();
    const QPointF point(area.left() + saturation_ * area.width(),
                        area.top() + (1 - value_) * area.height());
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0, 0, 0, 150), 3));
    painter.drawEllipse(point, 4, 4);
    painter.setPen(QPen(Qt::white, 1.5));
    painter.drawEllipse(point, 4, 4);
  }
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) Select(event->position());
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (event->buttons() & Qt::LeftButton) Select(event->position());
  }
  void keyPressEvent(QKeyEvent* event) override {
    const qreal step = event->modifiers() & Qt::ShiftModifier ? .1 : .01;
    if (event->key() == Qt::Key_Left) saturation_ -= step;
    else if (event->key() == Qt::Key_Right) saturation_ += step;
    else if (event->key() == Qt::Key_Up) value_ += step;
    else if (event->key() == Qt::Key_Down) value_ -= step;
    else { QWidget::keyPressEvent(event); return; }
    Commit();
  }
 private:
  void Select(const QPointF& point) {
    const QRectF area = QRectF(rect()).adjusted(4, 4, -4, -4);
    saturation_ = (point.x() - area.left()) / area.width();
    value_ = 1 - (point.y() - area.top()) / area.height();
    Commit();
  }
  void Commit() {
    saturation_ = std::clamp(saturation_, qreal(0), qreal(1));
    value_ = std::clamp(value_, qreal(0), qreal(1));
    update();
    if (changed) changed(QColor::fromHsvF(hue_, saturation_, value_));
  }
  qreal hue_ = .6, saturation_ = .5, value_ = .9;
};

class AccentHueSlider : public QSlider {
 public:
  explicit AccentHueSlider(QWidget* parent) : QSlider(Qt::Horizontal, parent) {
    setRange(0, 359);
    setPageStep(15);
    setFixedHeight(24);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName(QString::fromUtf8("色相"));
  }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QLinearGradient hue(7, 0, width() - 7, 0);
    for (int i = 0; i <= 6; ++i)
      hue.setColorAt(i / 6.0, QColor::fromHsv((i * 60) % 360, 255, 255));
    painter.setPen(Qt::NoPen);
    painter.setBrush(hue);
    painter.drawRoundedRect(QRectF(7, 7, width() - 14, 10), 5, 5);
    painter.setBrush(QColor::fromHsv(value(), 255, 255));
    painter.setPen(QPen(Qt::white, 2));
    painter.drawEllipse(QPointF(7 + value() / 359.0 * (width() - 14), 12), 6, 6);
  }
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) Select(event->position().x());
  }
  void mouseMoveEvent(QMouseEvent* event) override {
    if (event->buttons() & Qt::LeftButton) Select(event->position().x());
  }
 private:
  void Select(qreal x) { setValue(qRound(std::clamp((x - 7) / (width() - 14), qreal(0), qreal(1)) * 359)); }
};

class AccentColorPreview : public QWidget {
 public:
  AccentColorPreview(const QColor& original, QWidget* parent)
      : QWidget(parent), original_(original), current_(original) { setFixedHeight(32); }
  void SetColor(const QColor& color) { current_ = color; update(); }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    QPainterPath shape;
    shape.addRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 5, 5);
    painter.setClipPath(shape);
    painter.fillRect(rect(), original_);
    painter.fillRect(QRect(width() / 2, 0, width(), height()), current_);
    painter.setPen(QPen(ui::Role(ElaThemeType::BasicBorderDeep), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(shape);
  }
 private:
  QColor original_, current_;
};

inline QColor ShowAccentColorDialog(
    const QColor& initial, QWidget* parent,
    std::function<void(const QColor&)> live_preview = {}) {
  ShellDialog dialog(parent);
  dialog.setWindowTitle(QString::fromUtf8("自定义强调色"));
  dialog.setIsFixedSize(true);
  dialog.resize(420, 460);
  auto* layout = new QVBoxLayout(&dialog);
  layout->setContentsMargins(18, 12, 18, 16);
  layout->setSpacing(10);
  auto* plane = new AccentColorPlane(&dialog);
  layout->addWidget(plane, 1);
  auto* hue = new AccentHueSlider(&dialog);
  layout->addWidget(hue);
  auto* fields = new QGridLayout;
  ElaSpinBox* rgb[3];
  const char* channels[] = {"R", "G", "B"};
  for (int i = 0; i < 3; ++i) {
    fields->addWidget(new ElaText(QString::fromLatin1(channels[i]), 12, &dialog), 0, i);
    rgb[i] = new ElaSpinBox(&dialog);
    rgb[i]->setRange(0, 255);
    rgb[i]->setAccessibleName(QString::fromLatin1(channels[i]));
    fields->addWidget(rgb[i], 1, i);
  }
  layout->addLayout(fields);
  auto* hex = new ElaLineEdit(&dialog);
  hex->setObjectName(QStringLiteral("customAccentHex"));
  hex->setAccessibleName(QString::fromUtf8("颜色值"));
  hex->setPlaceholderText(QStringLiteral("#RRGGBB"));
  hex->setMaxLength(7);
  hex->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("#?[0-9a-fA-F]{6}")), hex));
  layout->addWidget(hex);
  auto* labels = new QHBoxLayout;
  labels->addWidget(new ElaText(QString::fromUtf8("原颜色"), 12, &dialog));
  labels->addStretch();
  labels->addWidget(new ElaText(QString::fromUtf8("新颜色"), 12, &dialog));
  layout->addLayout(labels);
  auto* preview = new AccentColorPreview(initial, &dialog);
  layout->addWidget(preview);
  auto* buttons = new QHBoxLayout;
  auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), &dialog);
  auto* accept = new ElaPushButton(QString::fromUtf8("确定"), &dialog);
  accept->setProperty("skyboundPrimary", true);
  accept->setDefault(true);
  cancel->setMinimumWidth(100);
  accept->setMinimumWidth(100);
  buttons->addStretch();
  buttons->addWidget(cancel);
  buttons->addWidget(accept);
  layout->addLayout(buttons);
  QColor selected = initial.isValid() ? initial : QColor(QStringLiteral("#88aee0"));
  const auto sync = [&](const QColor& color, bool update_hex) {
    selected = color;
    plane->SetColor(color);
    preview->SetColor(color);
    const QSignalBlocker hue_block(hue);
    if (color.hsvHue() >= 0) hue->setValue(color.hsvHue());
    const int values[] = {color.red(), color.green(), color.blue()};
    for (int i = 0; i < 3; ++i) {
      const QSignalBlocker block(rgb[i]);
      rgb[i]->setValue(values[i]);
    }
    if (update_hex) {
      const QSignalBlocker block(hex);
      hex->setText(color.name());
    }
    accept->setEnabled(hex->hasAcceptableInput());
    if (live_preview) live_preview(color);
  };
  sync(selected, true);
  plane->changed = [&](const QColor& color) { sync(color, true); };
  QObject::connect(hue, &QSlider::valueChanged, &dialog, [&](int value) {
    plane->SetHue(value);
    sync(QColor::fromHsv(value, selected.hsvSaturation(), selected.value()), true);
  });
  for (int i = 0; i < 3; ++i)
    QObject::connect(rgb[i], QOverload<int>::of(&QSpinBox::valueChanged), &dialog,
                     [&, i](int) { sync(QColor(rgb[0]->value(), rgb[1]->value(), rgb[2]->value()), true); });
  QObject::connect(hex, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
    accept->setEnabled(hex->hasAcceptableInput());
    if (!hex->hasAcceptableInput()) return;
    const QColor color(text.startsWith(QLatin1Char('#')) ? text : QStringLiteral("#") + text);
    if (color.isValid()) sync(color, false);
  });
  QObject::connect(cancel, &QAbstractButton::clicked, &dialog, &QDialog::reject);
  QObject::connect(accept, &QAbstractButton::clicked, &dialog, &QDialog::accept);
  if (dialog.exec() == QDialog::Accepted) return selected;
  if (live_preview) live_preview(initial);
  return QColor();
}

}  // namespace grancypher
#endif
