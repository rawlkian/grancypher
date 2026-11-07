#include "ElaSoftHighlight.h"
#include "ElaPushButton.h"

#include "ElaApplication.h"
#include <QPainter>
#include <QPainterPath>
#include <QEvent>
#include <QVariantAnimation>

#include "ElaTheme.h"
#include "ElaSkyboundPaint.h"
#include "private/ElaPushButtonPrivate.h"
ELA_PROPERTY_Q_CPP(ElaPushButton, int, BorderRadius)
ELA_PROPERTY_Q_CPP(ElaPushButton, QColor, LightDefaultColor)
ELA_PROPERTY_Q_CPP(ElaPushButton, QColor, DarkDefaultColor)
ELA_PROPERTY_Q_CPP(ElaPushButton, QColor, LightHoverColor)
ELA_PROPERTY_Q_CPP(ElaPushButton, QColor, DarkHoverColor)
ELA_PROPERTY_Q_CPP(ElaPushButton, QColor, LightPressColor)
ELA_PROPERTY_Q_CPP(ElaPushButton, QColor, DarkPressColor)
ElaPushButton::ElaPushButton(QWidget* parent)
    : QPushButton(parent), d_ptr(new ElaPushButtonPrivate())
{
    Q_D(ElaPushButton);
    d->q_ptr = this;
    d->_pBorderRadius = 6;
    d->_themeMode = eTheme->getThemeMode();
    d->_pLightDefaultColor = ElaThemeColor(ElaThemeType::Light, BasicBase);
    d->_pDarkDefaultColor = ElaThemeColor(ElaThemeType::Dark, BasicBase);
    d->_pLightHoverColor = ElaThemeColor(ElaThemeType::Light, BasicHover);
    d->_pDarkHoverColor = ElaThemeColor(ElaThemeType::Dark, BasicHover);
    d->_pLightPressColor = ElaThemeColor(ElaThemeType::Light, BasicPress);
    d->_pDarkPressColor = ElaThemeColor(ElaThemeType::Dark, BasicPress);
    d->_lightTextColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_darkTextColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    setMouseTracking(true);
    setFixedHeight(30);
    QFont font = this->font();
    font.setPixelSize(eApp->getFontPixelSize() + 2);
    setFont(font);
    setObjectName("ElaPushButton");
    setStyleSheet("#ElaPushButton{background-color:transparent;}");
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
    });
}

ElaPushButton::ElaPushButton(const QString& text, QWidget* parent)
    : ElaPushButton(parent)
{
    setText(text);
}

ElaPushButton::~ElaPushButton()
{
    for(auto* fade:findChildren<QVariantAnimation*>(QString(),Qt::FindDirectChildrenOnly)) {
        QObject::disconnect(fade,nullptr,this,nullptr);fade->stop();delete fade;
    }
}

QSize ElaPushButton::sizeHint() const
{
    QSize result = QPushButton::sizeHint();
    const int textWidth = fontMetrics().size(Qt::TextShowMnemonic, text()).width();
    const int iconWidth = icon().isNull() ? 0 : iconSize().width() + 7;
    // Custom painting reserves 10 px on each side, plus the surface inset.
    result.setWidth(qMax(result.width(), textWidth + iconWidth + 32));
    return result;
}

QSize ElaPushButton::minimumSizeHint() const
{
    return sizeHint();
}

void ElaPushButton::setLightTextColor(const QColor& color)
{
    Q_D(ElaPushButton);
    d->_lightTextColor = color;
}

const QColor& ElaPushButton::getLightTextColor() const
{
    Q_D(const ElaPushButton);
    return d->_lightTextColor;
}

void ElaPushButton::setDarkTextColor(const QColor& color)
{
    Q_D(ElaPushButton);
    d->_darkTextColor = color;
}

const QColor& ElaPushButton::getDarkTextColor() const
{
    Q_D(const ElaPushButton);
    return d->_darkTextColor;
}

void ElaPushButton::mousePressEvent(QMouseEvent* event)
{
    Q_D(ElaPushButton);
    d->_isPressed = true;
    QPushButton::mousePressEvent(event);
}

bool ElaPushButton::event(QEvent* event)
{
    const bool result=QPushButton::event(event);
    if(event->type()==QEvent::Enter || event->type()==QEvent::Leave || event->type()==QEvent::EnabledChange) {
        if(_hoverFade){_hoverFade->stop();_hoverFade->deleteLater();}
        auto* fade=new QVariantAnimation(this);_hoverFade=fade;
        fade->setStartValue(_hoverProgress);fade->setEndValue(isEnabled() && underMouse()?1.:0.);
        fade->setDuration(180);fade->setEasingCurve(QEasingCurve::OutCubic);
        connect(fade,&QVariantAnimation::valueChanged,this,[this](const QVariant& value){_hoverProgress=value.toReal();update();});
        fade->start(QAbstractAnimation::DeleteWhenStopped);
    }
    return result;
}

void ElaPushButton::mouseReleaseEvent(QMouseEvent* event)
{
    Q_D(ElaPushButton);
    d->_isPressed = false;
    QPushButton::mouseReleaseEvent(event);
}

void ElaPushButton::paintEvent(QPaintEvent* event)
{
    Q_D(ElaPushButton);
    QPainter painter(this);
    painter.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing | QPainter::TextAntialiasing);

    if (ElaSkyboundPaint::active())
    {
        const bool dark = d->_themeMode == ElaThemeType::Dark;
        const bool pressed = isDown() || isChecked();
        const bool primary = property("skyboundPrimary").toBool();
        QColor base = !isEnabled() ? ElaThemeColor(d->_themeMode, BasicDisable)
          : primary ? eTheme->getThemeColor(d->_themeMode, pressed ? ElaThemeType::PrimaryPress : underMouse() ? ElaThemeType::PrimaryHover : ElaThemeType::PrimaryNormal)
          : dark ? d->_pDarkDefaultColor : d->_pLightDefaultColor;
        QRectF box = QRectF(rect()).adjusted(1.5,1.5,-1.5,-2.5);
        ElaSkyboundPaint::surface(painter,box,base,ElaThemeColor(d->_themeMode, BasicBorder),d->_pBorderRadius,pressed);
        if (isEnabled() && (_hoverProgress > 0 || pressed)) {
            QColor glow = ElaThemeColor(d->_themeMode, PrimaryNormal);
            glow.setAlpha(pressed ? 80 : qRound(64 * _hoverProgress));
            ElaPaintSoftHighlight(painter, box, glow);
        }
        QColor textColor = !isEnabled() ? ElaThemeColor(d->_themeMode, BasicTextDisable)
           : primary ? QColor(dark ? "#102c38" : "#ffffff") : dark ? d->_darkTextColor : d->_lightTextColor;
        painter.setPen(textColor);
        const int flags = Qt::AlignVCenter | Qt::TextShowMnemonic;
        QRect labelRect = box.toRect().adjusted(10,0,-10,0);
        if (!icon().isNull()) {
            const int groupWidth = iconSize().width()+7+painter.fontMetrics().horizontalAdvance(text());
            const int x = qMax(labelRect.left(), (width()-groupWidth)/2);
            icon().paint(&painter,QRect(x,(height()-iconSize().height())/2,iconSize().width(),iconSize().height()),Qt::AlignCenter,isEnabled()?QIcon::Normal:QIcon::Disabled);
            labelRect.setLeft(x+iconSize().width()+7);
            painter.drawText(labelRect,flags|Qt::AlignLeft,text());
        } else painter.drawText(labelRect,flags|Qt::AlignHCenter,text());
        if (hasFocus() && window()->testAttribute(Qt::WA_KeyboardFocusChange)) {
            painter.setPen(QPen(ElaThemeColor(d->_themeMode, PrimaryNormal),1.5));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(box.adjusted(-.5,-.5,.5,.5),d->_pBorderRadius,d->_pBorderRadius);
        }
        return;
    }

    // 背景绘制
    painter.save();
    QRect foregroundRect = rect().adjusted(1, 1, -1, -1);
    if (d->_themeMode == ElaThemeType::Light)
    {
        painter.setPen(ElaThemeColor(ElaThemeType::Light, BasicBorder));
        painter.setBrush(isEnabled() ? d->_isPressed ? d->_pLightPressColor : (underMouse() ? d->_pLightHoverColor : d->_pLightDefaultColor) : ElaThemeColor(d->_themeMode, BasicDisable));
    }
    else
    {
        painter.setPen(Qt::NoPen);
        painter.setBrush(isEnabled() ? d->_isPressed ? d->_pDarkPressColor : (underMouse() ? d->_pDarkHoverColor : d->_pDarkDefaultColor) : ElaThemeColor(d->_themeMode, BasicDisable));
    }
    painter.drawRoundedRect(foregroundRect, d->_pBorderRadius, d->_pBorderRadius);
    // 底边线绘制
    if (!d->_isPressed)
    {
        painter.setPen(ElaThemeColor(d->_themeMode, BasicBaseLine));
        painter.drawLine(foregroundRect.x() + d->_pBorderRadius, height() - 1, foregroundRect.width() - d->_pBorderRadius, height() - 1);
    }
    //文字绘制
    painter.setPen(isEnabled() ? d->_themeMode == ElaThemeType::Light ? d->_lightTextColor : d->_darkTextColor : ElaThemeColor(d->_themeMode, BasicTextDisable));
    painter.drawText(foregroundRect, Qt::AlignCenter, text());
    painter.restore();
}
