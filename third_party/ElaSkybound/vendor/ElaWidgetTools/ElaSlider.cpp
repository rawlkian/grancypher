#include "ElaSlider.h"

#include <QEvent>

#include "ElaSliderStyle.h"
ElaSlider::ElaSlider(QWidget* parent)
    : QSlider(parent)
{
    setOrientation(Qt::Horizontal);
    auto* ownedStyle = new ElaSliderStyle(style());
    ownedStyle->setParent(this);
    setStyle(ownedStyle);
}

ElaSlider::ElaSlider(Qt::Orientation orientation, QWidget* parent)
    : QSlider(orientation, parent)
{
    auto* ownedStyle = new ElaSliderStyle(style());
    ownedStyle->setParent(this);
    setStyle(ownedStyle);
}

ElaSlider::~ElaSlider()
{
    // Keep the owned style alive until QWidget finishes focus teardown.
}
