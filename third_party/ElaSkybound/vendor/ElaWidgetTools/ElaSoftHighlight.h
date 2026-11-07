#pragma once
#include <QPainter>
#include <QPainterPath>
#include <algorithm>

// Keep the original fill across the center; soften only the outer edge.
// Disjoint bands avoid repeated alpha blending and offscreen blur surfaces.
inline void ElaPaintSoftHighlight(QPainter& painter, const QRectF& bounds, QColor color)
{
    if (bounds.isEmpty() || color.alpha() == 0) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    const qreal feather = std::min<qreal>(7, std::min(bounds.width(), bounds.height()) * .2);
    const qreal radius = std::min<qreal>(12, std::min(bounds.width(), bounds.height()) / 2);
    constexpr int steps = 12;
    auto shape = [&](qreal inset) {
        QPainterPath path;
        path.addRoundedRect(bounds.adjusted(inset,inset,-inset,-inset),
                            std::max<qreal>(0,radius-inset),std::max<qreal>(0,radius-inset));
        return path;
    };
    for(int i=0;i<steps;++i) {
        const qreal t=(i+.5)/steps;
        QColor edge=color;edge.setAlphaF(color.alphaF()*t*t*(3-2*t));
        QPainterPath ring=shape(feather*i/steps);
        ring.addPath(shape(feather*(i+1)/steps));
        ring.setFillRule(Qt::OddEvenFill);
        painter.fillPath(ring,edge);
    }
    painter.fillPath(shape(feather),color);
    painter.restore();
}
