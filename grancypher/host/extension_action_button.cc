// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/extension_action_button.h"

#include <algorithm>

#include <QtGui/QFont>
#include <QtGui/QFontMetrics>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtGui/QResizeEvent>

#include <ElaTheme.h>

namespace grancypher {

ExtensionActionButton::ExtensionActionButton(int button_size, int icon_size,
                                             QWidget* parent)
    : ElaIconButton(QPixmap(), parent), icon_size_(icon_size) {
  setFixedSize(button_size, button_size);
}

void ExtensionActionButton::SetActionIcon(const QPixmap& icon) {
  if (icon_.cacheKey() == icon.cacheKey()) return;
  icon_ = icon;
  update();
}

void ExtensionActionButton::SetFallbackText(const QString& text) {
  if (fallback_ == text) return;
  fallback_ = text;
  update();
}

void ExtensionActionButton::SetBadge(const QString& text,
                                     const QColor& background) {
  if (badge_text_ == text && badge_color_ == background) {
    return;
  }
  badge_text_ = text;
  badge_color_ = background;
  update();
}

void ExtensionActionButton::resizeEvent(QResizeEvent* event) {
  ElaIconButton::resizeEvent(event);
  // 图标按按钮高度等比缩放，比例与竖栏的 28 → 15 一致。构造时传进来的
  // icon_size 只是初值：ApplySettings 之后按钮可能被放大/缩小。
  icon_size_ = std::max(8, (height() * 15 + 14) / 28);
}

void ExtensionActionButton::paintEvent(QPaintEvent* event) {
  // 基类：hover 底色 + 圆角，不画 pixmap（构造时传了空 pixmap）。
  ElaIconButton::paintEvent(event);

  QPainter painter(this);
  painter.translate(property("GrancypherIconOffsetX").toDouble(), 0);
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

  const QRectF target((width() - icon_size_) / 2.0, (height() - icon_size_) / 2.0,
                     icon_size_, icon_size_);
  if (!icon_.isNull()) {
    painter.drawPixmap(target, icon_, QRectF(icon_.rect()));
  } else if (!fallback_.isEmpty()) {
    QFont font = painter.font();
    font.setPixelSize(std::max(8, icon_size_ - 2));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(ElaThemeColor(eTheme->getThemeMode(), BasicText));
    painter.drawText(rect(), Qt::AlignCenter, fallback_);
  }

  if (badge_text_.isEmpty()) {
    return;
  }
  QFont badge_font = font();
  badge_font.setPixelSize(8);
  badge_font.setBold(true);
  painter.setFont(badge_font);
  const QFontMetrics metrics(badge_font);
  const int text_width = metrics.horizontalAdvance(badge_text_);
  constexpr int kBadgeHeight = 12;
  const int bubble_width =
      std::min(width() - 2, std::max(kBadgeHeight, text_width + 6));
  const QRect badge(width() - bubble_width - 1, 0, bubble_width, kBadgeHeight);
  painter.setPen(Qt::NoPen);
  painter.setBrush(badge_color_);
  painter.drawRoundedRect(badge, kBadgeHeight / 2.0, kBadgeHeight / 2.0);
  painter.setPen(Qt::white);
  painter.drawText(badge, Qt::AlignCenter, badge_text_);
}

}  // namespace grancypher
