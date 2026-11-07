#pragma once
#include <QPainter>
#include <QRadialGradient>
#include <algorithm>

// A feathered highlight painted directly, without per-widget blur effects or
// offscreen surfaces. The outer edge is fully transparent in both themes.
inline void ElaPaintSoftHighlight(QPainter& painter, const QRectF& bounds, QColor color)
{
    if (bounds.isEmpty() || color.alpha() == 0) return;
    color.setAlpha(std::min(color.alpha(), 90));
    const auto stop = [color](qreal opacity) {
        QColor value = color;
        value.setAlphaF(color.alphaF() * opacity);
        return value;
    };
    QRadialGradient glow(QPointF(0, 0), 1);
    glow.setColorAt(0, stop(0.85));
    glow.setColorAt(0.35, stop(0.65));
    glow.setColorAt(0.7, stop(0.25));
    glow.setColorAt(1, stop(0));
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.translate(bounds.center());
    painter.scale(bounds.width() / 2, bounds.height() / 2);
    painter.setPen(Qt::NoPen);
    painter.setBrush(glow);
    painter.drawEllipse(QRectF(-1, -1, 2, 2));
    painter.restore();
}
