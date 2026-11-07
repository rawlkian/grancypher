#include "ElaIcon.h"
#include "ElaFluentIcon.h"

#include "ElaApplication.h"
#include <QPainter>
#include <QPixmap>
ELA_SINGLETON_CPP(ElaIcon)
ElaIcon::ElaIcon()
{
}

ElaIcon::~ElaIcon()
{
}

QIcon ElaIcon::getElaIcon(ElaIconType::IconName awesome)
{
    QFont iconFont = ElaFluentIcon::FontFor(awesome, 16);
    QPixmap pix(30, 30);
    pix.fill(Qt::transparent);
    QPainter painter;
    painter.begin(&pix);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    // painter.setPen(QColor("#1570A5"));
    // painter.setBrush(QColor("#1570A5"));
    iconFont.setPixelSize(eApp->getFontPixelSize() + 12);
    painter.setFont(iconFont);
    const qreal side = iconFont.pixelSize();
    if (!ElaFluentIcon::PaintLegacyTool(painter, awesome,
            QRectF((pix.width()-side)/2, (pix.height()-side)/2, side, side), painter.pen().color()))
    painter.drawText(pix.rect(), Qt::AlignCenter, ElaFluentIcon::SymbolFor(awesome));
    painter.end();
    return QIcon(pix);
}

QIcon ElaIcon::getElaIcon(ElaIconType::IconName awesome, QColor iconColor)
{
    QFont iconFont = ElaFluentIcon::FontFor(awesome, 16);
    QPixmap pix(30, 30);
    pix.fill(Qt::transparent);
    QPainter painter;
    painter.begin(&pix);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter.setPen(iconColor);
    // painter.setBrush(QColor("#1570A5"));
    iconFont.setPixelSize(eApp->getFontPixelSize() + 12);
    painter.setFont(iconFont);
    const qreal side = iconFont.pixelSize();
    if (!ElaFluentIcon::PaintLegacyTool(painter, awesome,
            QRectF((pix.width()-side)/2, (pix.height()-side)/2, side, side), painter.pen().color()))
    painter.drawText(pix.rect(), Qt::AlignCenter, ElaFluentIcon::SymbolFor(awesome));
    painter.end();
    return QIcon(pix);
}

QIcon ElaIcon::getElaIcon(ElaIconType::IconName awesome, int pixelSize)
{
    QFont iconFont = ElaFluentIcon::FontFor(awesome, 16);
    QPixmap pix(pixelSize, pixelSize);
    pix.fill(Qt::transparent);
    QPainter painter;
    painter.begin(&pix);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    iconFont.setPixelSize(pixelSize);
    painter.setFont(iconFont);
    // 画图形字体
    const qreal side = iconFont.pixelSize();
    if (!ElaFluentIcon::PaintLegacyTool(painter, awesome,
            QRectF((pix.width()-side)/2, (pix.height()-side)/2, side, side), painter.pen().color()))
    painter.drawText(pix.rect(), Qt::AlignCenter, ElaFluentIcon::SymbolFor(awesome));
    painter.end();
    return QIcon(pix);
}

QIcon ElaIcon::getElaIcon(ElaIconType::IconName awesome, int pixelSize, QColor iconColor)
{
    QFont iconFont = ElaFluentIcon::FontFor(awesome, 16);
    QPixmap pix(pixelSize, pixelSize);
    pix.fill(Qt::transparent);
    QPainter painter;
    painter.begin(&pix);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter.setPen(iconColor);
    iconFont.setPixelSize(pixelSize);
    painter.setFont(iconFont);
    // 画图形字体
    const qreal side = iconFont.pixelSize();
    if (!ElaFluentIcon::PaintLegacyTool(painter, awesome,
            QRectF((pix.width()-side)/2, (pix.height()-side)/2, side, side), painter.pen().color()))
    painter.drawText(pix.rect(), Qt::AlignCenter, ElaFluentIcon::SymbolFor(awesome));
    painter.end();
    return QIcon(pix);
}

QIcon ElaIcon::getElaIcon(ElaIconType::IconName awesome, int pixelSize, int fixedWidth, int fixedHeight)
{
    QFont iconFont = ElaFluentIcon::FontFor(awesome, 16);
    QPixmap pix(fixedWidth, fixedHeight);
    pix.fill(Qt::transparent);
    QPainter painter;
    painter.begin(&pix);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    iconFont.setPixelSize(pixelSize);
    painter.setFont(iconFont);
    // 画图形字体
    const qreal side = iconFont.pixelSize();
    if (!ElaFluentIcon::PaintLegacyTool(painter, awesome,
            QRectF((pix.width()-side)/2, (pix.height()-side)/2, side, side), painter.pen().color()))
    painter.drawText(pix.rect(), Qt::AlignCenter, ElaFluentIcon::SymbolFor(awesome));
    painter.end();
    return QIcon(pix);
}

QIcon ElaIcon::getElaIcon(ElaIconType::IconName awesome, int pixelSize, int fixedWidth, int fixedHeight, QColor iconColor)
{
    QFont iconFont = ElaFluentIcon::FontFor(awesome, 16);
    QPixmap pix(fixedWidth, fixedHeight);
    pix.fill(Qt::transparent);
    QPainter painter;
    painter.begin(&pix);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
    painter.setPen(iconColor);
    iconFont.setPixelSize(pixelSize);
    painter.setFont(iconFont);
    // 画图形字体
    const qreal side = iconFont.pixelSize();
    if (!ElaFluentIcon::PaintLegacyTool(painter, awesome,
            QRectF((pix.width()-side)/2, (pix.height()-side)/2, side, side), painter.pen().color()))
    painter.drawText(pix.rect(), Qt::AlignCenter, ElaFluentIcon::SymbolFor(awesome));
    painter.end();
    return QIcon(pix);
}
