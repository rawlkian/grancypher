#include "ElaToolButton.h"

#include <QApplication>
#include <QDebug>
#include <QEvent>
#include <QMouseEvent>
#include <QPropertyAnimation>

#include "ElaFluentIcon.h"
#include "ElaIcon.h"
#include "ElaMenu.h"
#include "ElaToolButtonPrivate.h"
#include "ElaToolButtonStyle.h"
ElaToolButton::ElaToolButton(QWidget* parent)
    : QToolButton(parent), d_ptr(new ElaToolButtonPrivate())
{
    Q_D(ElaToolButton);
    d->q_ptr = this;
    setObjectName("ElaToolButton");
    setStyleSheet("#ElaToolButton{background-color:transparent;}");
    setIconSize(QSize(22, 22));
    setPopupMode(QToolButton::InstantPopup);
    d->_toolButtonStyle = new ElaToolButtonStyle(style());
    d->_toolButtonStyle->setParent(this);
    setStyle(d->_toolButtonStyle);
}

ElaToolButton::~ElaToolButton()
{
    Q_D(ElaToolButton);
    // Proxy style is a QObject child; QWidget may use it during focus teardown.
}

void ElaToolButton::setBorderRadius(int borderRadius)
{
    Q_D(ElaToolButton);
    d->_toolButtonStyle->setBorderRadius(borderRadius);
    Q_EMIT pBorderRadiusChanged();
}

int ElaToolButton::getBorderRadius() const
{
    Q_D(const ElaToolButton);
    return d->_toolButtonStyle->getBorderRadius();
}

void ElaToolButton::setIsSelected(bool isSelected)
{
    Q_D(ElaToolButton);
    d->_toolButtonStyle->setIsSelected(isSelected);
    Q_EMIT pIsSelectedChanged();
}

bool ElaToolButton::getIsSelected() const
{
    Q_D(const ElaToolButton);
    return d->_toolButtonStyle->getIsSelected();
}

void ElaToolButton::setIsTransparent(bool isTransparent)
{
    Q_D(ElaToolButton);
    d->_toolButtonStyle->setIsTransparent(isTransparent);
    update();
}

bool ElaToolButton::getIsTransparent() const
{
    Q_D(const ElaToolButton);
    return d->_toolButtonStyle->getIsTransparent();
}

void ElaToolButton::setMenu(ElaMenu* menu)
{
    if (!menu || menu == this->menu())
    {
        return;
    }
    menu->setMenuItemHeight(27);
    QToolButton::setMenu(menu);
    menu->installEventFilter(this);
}

void ElaToolButton::setElaIcon(ElaIconType::IconName icon)
{
    // Grancypher：优先用 Fluent 图标字体（Segoe Fluent Icons / MDL2）。
    // 映射不到的图标仍走 ElaAwesome，不会变成方框。
    //
    // 字体名不能在这里 setFont：ElaToolButtonStyle 绘制图标时自己 new 了
    // 一个 QFont("ElaAwesome")，控件字体根本传不进去。所以用一个动态属性
    // 告诉 Style 该用哪套字体，改在 Development/ElaToolButtonStyle.cpp 里。
    const char16_t fluent = ElaFluentIcon::GlyphFor(icon);
    if (fluent != 0 && ElaFluentIcon::IsAvailable())
    {
        setProperty("ElaIconFluent", true);
        setProperty("ElaIconType", QString(QChar(fluent)));
    }
    else
    {
        setProperty("ElaIconFluent", false);
        setProperty("ElaIconType", QChar(icon));
    }
    setIcon(ElaIcon::getInstance()->getElaIcon(ElaIconType::Broom, 1));
}

void ElaToolButton::setElaIcon(ElaIconType::IconName icon, int rotate)
{
    setElaIcon(icon);
    setProperty("ElaIconRotate", rotate);
}

bool ElaToolButton::eventFilter(QObject* watched, QEvent* event)
{
    Q_D(ElaToolButton);
    if (watched == menu())
    {
        switch (event->type())
        {
        case QEvent::Show:
        {
            //指示器动画
            QPropertyAnimation* rotateAnimation = new QPropertyAnimation(d->_toolButtonStyle, "pExpandIconRotate");
            connect(rotateAnimation, &QPropertyAnimation::valueChanged, this, [=](const QVariant& value) {
                update();
            });
            rotateAnimation->setDuration(300);
            rotateAnimation->setEasingCurve(QEasingCurve::InOutSine);
            rotateAnimation->setStartValue(d->_toolButtonStyle->getExpandIconRotate());
            rotateAnimation->setEndValue(-180);
            rotateAnimation->start(QAbstractAnimation::DeleteWhenStopped);
            break;
        }
        case QEvent::Hide:
        {
            //指示器动画
            QPropertyAnimation* rotateAnimation = new QPropertyAnimation(d->_toolButtonStyle, "pExpandIconRotate");
            connect(rotateAnimation, &QPropertyAnimation::valueChanged, this, [=](const QVariant& value) {
                update();
            });
            rotateAnimation->setDuration(300);
            rotateAnimation->setEasingCurve(QEasingCurve::InOutSine);
            rotateAnimation->setStartValue(d->_toolButtonStyle->getExpandIconRotate());
            rotateAnimation->setEndValue(0);
            rotateAnimation->start(QAbstractAnimation::DeleteWhenStopped);
            QMouseEvent focusEvent(QEvent::MouseButtonPress, QPoint(-1, -1), QPoint(-1, -1), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(parentWidget(), &focusEvent);
            break;
        }
        default:
        {
            break;
        }
        }
    }
    return QObject::eventFilter(watched, event);
}
