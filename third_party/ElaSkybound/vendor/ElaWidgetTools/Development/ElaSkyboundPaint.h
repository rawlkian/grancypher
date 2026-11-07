// Skybound additions. Upstream ElaWidgetTools is MIT licensed.
#pragma once
#include "ElaTheme.h"
#include <QCoreApplication>
#include <QLinearGradient>
#include <QPainter>
namespace ElaSkyboundPaint {
inline bool active() {
    return QCoreApplication::instance() &&
           QCoreApplication::instance()->property("elaSkybound").toBool();
}
inline bool dark() { return eTheme->getThemeMode() == ElaThemeType::Dark; }
inline QColor color(ElaThemeType::ThemeColor role) {
    return eTheme->getThemeColor(eTheme->getThemeMode(), role);
}
inline void surface(QPainter &p, const QRectF &rect, QColor base, QColor border, qreal radius = 6,
                    bool sunken = false) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient g(rect.topLeft(), rect.bottomLeft());
    g.setColorAt(0, sunken ? base.darker(104) : base.lighter(dark() ? 112 : 102));
    g.setColorAt(1, sunken ? base : base.darker(dark() ? 102 : 104));
    p.setPen(QPen(border, 1));
    p.setBrush(g);
    p.drawRoundedRect(rect, radius, radius);
    if (rect.width() > 6 && rect.height() > 6) {
        p.setPen(QPen(QColor(255, 255, 255, dark() ? 18 : 145), 1));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(rect.adjusted(1, 1, -1, -1), qMax(0.0, radius - 1),
                          qMax(0.0, radius - 1));
    }
    p.restore();
}
} // namespace ElaSkyboundPaint
