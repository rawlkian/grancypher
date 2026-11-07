#include "ElaProgressBarStyle.h"

#include <QDebug>
#include <QPainter>
#include <QPainterPath>
#include <QProgressBar>
#include <QStyleOption>

#include "ElaTheme.h"
#include "ElaSkyboundPaint.h"
ElaProgressBarStyle::ElaProgressBarStyle(QStyle* style)
{
    setProperty("busyStartValue", 0);
    setProperty("busyEndValue", 0);
    _themeMode = eTheme->getThemeMode();
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        _themeMode = themeMode;
    });
}

ElaProgressBarStyle::~ElaProgressBarStyle()
{
}

void ElaProgressBarStyle::drawControl(ControlElement element, const QStyleOption* option, QPainter* painter, const QWidget* widget) const
{
    switch (element)
    {
    case QStyle::CE_ProgressBar:
    {
        if (!ElaSkyboundPaint::active()) break;
        const auto* o=qstyleoption_cast<const QStyleOptionProgressBar*>(option);
        const auto* bar=qobject_cast<const QProgressBar*>(widget);
        if (!o || !bar) break;
        const bool horizontal=bar->orientation()==Qt::Horizontal;
        const bool busy=o->minimum==0 && o->maximum==0;
        const bool label=o->textVisible && !busy && horizontal;
        const int labelWidth=label ? painter->fontMetrics().horizontalAdvance(o->text)+12 : 0;
        QRectF area=QRectF(o->rect).adjusted(1.5,1.5,-1.5,-1.5);
        QRectF track;
        if(horizontal) {
            const qreal h=qMin(7.0,area.height());
            track=QRectF(area.x(),area.center().y()-h/2,qMax(0.0,area.width()-labelWidth),h);
        } else {
            const qreal w=qMin(7.0,area.width());
            track=QRectF(area.center().x()-w/2,area.y(),w,area.height());
        }
        painter->save();painter->setRenderHint(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);painter->setBrush(ElaThemeColor(_themeMode,BasicChute));
        painter->drawRoundedRect(track,3.5,3.5);
        QPainterPath clip;clip.addRoundedRect(track,3.5,3.5);painter->setClipPath(clip);
        qreal ratio=qBound(0.0,(o->progress-o->minimum)/qreal(qMax(1,o->maximum-o->minimum)),1.0);
        bool reverse=horizontal ? o->direction==Qt::RightToLeft : true;
        if(o->invertedAppearance) reverse=!reverse;
        QRectF fill=track;
        if(busy) {
            const qreal length=horizontal ? area.width() : area.height();
            const qreal start=property("busyStartValue").toReal()/qMax(1.0,length);
            const qreal end=property("busyEndValue").toReal()/qMax(1.0,length);
            if(horizontal) fill=QRectF(track.x()+start*track.width(),track.y(),(end-start)*track.width(),track.height());
            else fill=QRectF(track.x(),track.y()+start*track.height(),track.width(),(end-start)*track.height());
        } else if(horizontal) {
            fill.setWidth(track.width()*ratio);
            if(reverse) fill.moveRight(track.right());
        } else {
            fill.setHeight(track.height()*ratio);
            if(reverse) fill.moveBottom(track.bottom());
        }
        QLinearGradient g(track.topLeft(),horizontal?track.bottomLeft():track.topRight());
        g.setColorAt(0,ElaThemeColor(_themeMode,PrimaryHover));g.setColorAt(1,ElaThemeColor(_themeMode,PrimaryNormal));
        painter->setBrush(g);painter->drawRoundedRect(fill,3.5,3.5);painter->setClipping(false);
        if(label) {painter->setPen(ElaThemeColor(_themeMode,BasicText));painter->drawText(QRectF(area.right()-labelWidth,area.top(),labelWidth,area.height()),Qt::AlignRight|Qt::AlignVCenter,o->text);}
        painter->restore();return;
    }
    case QStyle::CE_ProgressBarLabel:
    {
        if (const QStyleOptionProgressBar* popt = qstyleoption_cast<const QStyleOptionProgressBar*>(option))
        {
            painter->save();
            painter->setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
            painter->setPen(ElaThemeColor(_themeMode, BasicText));
            painter->drawText(popt->rect, Qt::AlignCenter, popt->text);
            painter->restore();
        }
        return;
    }
    case QStyle::CE_ProgressBarGroove:
    {
        //背景轨道
        painter->save();
        painter->setRenderHints(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        painter->setBrush(ElaThemeColor(_themeMode, BasicChute));
        painter->drawRoundedRect(option->rect, 3, 3);
        painter->restore();
        return;
    }
    case QStyle::CE_ProgressBarContents:
    {
        //滑块
        const QStyleOptionProgressBar* popt = qstyleoption_cast<const QStyleOptionProgressBar*>(option);
        if (!popt)
        {
            break;
        }
        QRect contentRect = popt->rect;
        painter->save();
        painter->setRenderHints(QPainter::Antialiasing);
        painter->setPen(Qt::NoPen);
        if (ElaSkyboundPaint::active()) {
            QLinearGradient g(option->rect.topLeft(),option->rect.bottomLeft());
            g.setColorAt(0,ElaThemeColor(_themeMode, PrimaryHover));
            g.setColorAt(1,ElaThemeColor(_themeMode, PrimaryNormal));
            painter->setBrush(g);
        } else painter->setBrush(ElaThemeColor(_themeMode, PrimaryNormal));
        const bool inverted = popt->invertedAppearance;
        bool reverse = popt->direction == Qt::RightToLeft;
        if (inverted)
        {
            reverse = !reverse;
        }
        if (popt->minimum == 0 && popt->maximum == 0)
        {
            //忙碌动画
            int startValue = this->property("busyStartValue").toInt();
            if (startValue < 0)
            {
                startValue = 0;
            }
            int endValue = this->property("busyEndValue").toInt();
            if (popt->state & QStyle::State_Horizontal)
            {
                if (endValue > contentRect.width())
                {
                    endValue = contentRect.width();
                }
                int busyWidth = endValue - startValue;
                if (reverse)
                {
                    painter->translate((contentRect.x() + contentRect.width()) / 2, contentRect.y());
                    painter->rotate(180);
                    painter->translate(-(contentRect.x() + contentRect.width()) / 2, -contentRect.y() - contentRect.height() * 0.90);
                }
                painter->drawRoundedRect(QRectF(startValue, contentRect.y(), busyWidth, contentRect.height()), 3, 3);
            }
            else
            {
                if (endValue > contentRect.height())
                {
                    endValue = contentRect.height();
                }
                int busyHeight = endValue - startValue;
                painter->drawRoundedRect(QRectF(contentRect.x(), contentRect.height() - endValue, contentRect.width(), busyHeight), 3, 3);
            }
        }
        else
        {
            qreal ratio = qBound(0.0, (popt->progress - popt->minimum) / qreal(qMax(1, popt->maximum - popt->minimum)), 1.0);
            if (popt->state & QStyle::State_Horizontal)
            {
                if (reverse)
                {
                    painter->translate((contentRect.x() + contentRect.width()) / 2, contentRect.y());
                    painter->rotate(180);
                    painter->translate(-(contentRect.x() + contentRect.width()) / 2, -contentRect.y() - contentRect.height() * 0.90);
                }
                painter->drawRoundedRect(QRectF(contentRect.x(), contentRect.y(), contentRect.width() * ratio, contentRect.height()), 3, 3);
            }
            else
            {
                painter->drawRoundedRect(QRectF(contentRect.x(), contentRect.y() + contentRect.height() * (1 - ratio), contentRect.width(), contentRect.height() * ratio), 3, 3);
            }
        }
        painter->restore();
        return;
    }
    default:
    {
        break;
    }
    }
    QProxyStyle::drawControl(element, option, painter, widget);
}

QRect ElaProgressBarStyle::subElementRect(SubElement element, const QStyleOption* option, const QWidget* widget) const
{
    switch (element)
    {
    case QStyle::SE_ProgressBarGroove:
    case QStyle::SE_ProgressBarContents:
    {
        QRect textRect = subElementRect(SE_ProgressBarLabel, option, widget);
        const QStyleOptionProgressBar* popt = qstyleoption_cast<const QStyleOptionProgressBar*>(option);
        if (!popt)
        {
            break;
        }
        QRect contentRect = popt->rect;
        int width = contentRect.width();
        int height = contentRect.height();
        if (popt->state & QStyle::State_Horizontal)
        {
            contentRect.setTop(contentRect.top() + height * 0.45);
            contentRect.setBottom(contentRect.bottom() - height * 0.30);
            if (!(popt->minimum == 0 && popt->maximum == 0))
            {
                contentRect.setWidth(contentRect.width() - textRect.width());
            }
        }
        else
        {
            contentRect.setLeft(contentRect.left() + width * 0.375);
            contentRect.setRight(contentRect.right() - width * 0.375);
        }
        return contentRect;
    }
    default:
    {
        break;
    }
    }
    return QProxyStyle::subElementRect(element, option, widget);
}
