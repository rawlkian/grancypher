#include "ElaSoftHighlight.h"
#include "ElaIconButton.h"

#include "ElaApplication.h"
#include "ElaFluentIcon.h"
#include <QEvent>
#include <QFont>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>

#include "ElaTheme.h"
#include "private/ElaIconButtonPrivate.h"
ELA_PROPERTY_Q_CPP(ElaIconButton, int, BorderRadius)
ELA_PROPERTY_Q_CPP(ElaIconButton, qreal, Opacity);
ELA_PROPERTY_Q_CPP(ElaIconButton, QColor, LightHoverColor);
ELA_PROPERTY_Q_CPP(ElaIconButton, QColor, DarkHoverColor);
ELA_PROPERTY_Q_CPP(ElaIconButton, QColor, LightIconColor);
ELA_PROPERTY_Q_CPP(ElaIconButton, QColor, DarkIconColor);
ELA_PROPERTY_Q_CPP(ElaIconButton, QColor, LightHoverIconColor);
ELA_PROPERTY_Q_CPP(ElaIconButton, QColor, DarkHoverIconColor);
ELA_PROPERTY_Q_CPP(ElaIconButton, bool, IsSelected);
ElaIconButton::ElaIconButton(const QPixmap& pix, QWidget* parent)
    : QPushButton(parent), d_ptr(new ElaIconButtonPrivate())
{
    Q_D(ElaIconButton);
    d->q_ptr = this;
    d->_iconPix = pix.copy();
    // Pixmap buttons have no font glyph. An empty pixmap is also used by
    // subclasses that paint their own content after the shared background.
    d->_pAwesome = static_cast<ElaIconType::IconName>(0);
    d->_pHoverAlpha = 0;
    d->_pOpacity = 1;
    d->_pLightHoverColor = ElaThemeColor(ElaThemeType::Light, BasicHoverAlpha);
    d->_pDarkHoverColor = ElaThemeColor(ElaThemeType::Dark, BasicHoverAlpha);
    d->_pLightIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pLightHoverIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkHoverIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pIsSelected = false;
    d->_pBorderRadius = 0;
    d->_themeMode = eTheme->getThemeMode();
    connect(this, &ElaIconButton::pIsSelectedChanged, this, [this]() {
        AnimateHighlight();
    });
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
    });
}

ElaIconButton::ElaIconButton(ElaIconType::IconName awesome, QWidget* parent)
    : QPushButton(parent), d_ptr(new ElaIconButtonPrivate())
{
    Q_D(ElaIconButton);
    d->q_ptr = this;
    d->_pHoverAlpha = 0;
    d->_pOpacity = 1;
    d->_pLightHoverColor = ElaThemeColor(ElaThemeType::Light, BasicHoverAlpha);
    d->_pDarkHoverColor = ElaThemeColor(ElaThemeType::Dark, BasicHoverAlpha);
    d->_pLightIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pLightHoverIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkHoverIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pIsSelected = false;
    d->_pBorderRadius = 0;
    d->_themeMode = eTheme->getThemeMode();
    QFont iconFont = QFont("ElaAwesome");
    iconFont.setWeight(QFont::Normal);
    iconFont.setPixelSize(eApp->getFontPixelSize() + 2);
    this->setFont(iconFont);
    d->_pAwesome = awesome;
    this->setText(QChar(awesome));
    connect(this, &ElaIconButton::pIsSelectedChanged, this, [this]() {
        AnimateHighlight();
    });
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
    });
}

ElaIconButton::ElaIconButton(ElaIconType::IconName awesome, int pixelSize, QWidget* parent)
    : QPushButton(parent), d_ptr(new ElaIconButtonPrivate())
{
    Q_D(ElaIconButton);
    d->q_ptr = this;
    d->_pHoverAlpha = 0;
    d->_pOpacity = 1;
    d->_pLightHoverColor = ElaThemeColor(ElaThemeType::Light, BasicHoverAlpha);
    d->_pDarkHoverColor = ElaThemeColor(ElaThemeType::Dark, BasicHoverAlpha);
    d->_pLightIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pLightHoverIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkHoverIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pIsSelected = false;
    d->_pBorderRadius = 0;
    d->_themeMode = eTheme->getThemeMode();
    QFont iconFont = QFont("ElaAwesome");
    iconFont.setWeight(QFont::Normal);
    iconFont.setPixelSize(pixelSize);
    this->setFont(iconFont);
    d->_pAwesome = awesome;
    this->setText(QChar(awesome));
    connect(this, &ElaIconButton::pIsSelectedChanged, this, [this]() {
        AnimateHighlight();
    });
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
    });
}

ElaIconButton::ElaIconButton(ElaIconType::IconName awesome, int pixelSize, int fixedWidth, int fixedHeight, QWidget* parent)
    : QPushButton(parent), d_ptr(new ElaIconButtonPrivate())
{
    Q_D(ElaIconButton);
    d->q_ptr = this;
    d->_pHoverAlpha = 0;
    d->_pOpacity = 1;
    d->_pLightHoverColor = ElaThemeColor(ElaThemeType::Light, BasicHoverAlpha);
    d->_pDarkHoverColor = ElaThemeColor(ElaThemeType::Dark, BasicHoverAlpha);
    d->_pLightIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pLightHoverIconColor = ElaThemeColor(ElaThemeType::Light, BasicText);
    d->_pDarkHoverIconColor = ElaThemeColor(ElaThemeType::Dark, BasicText);
    d->_pIsSelected = false;
    d->_pBorderRadius = 0;
    d->_themeMode = eTheme->getThemeMode();
    QFont iconFont = QFont("ElaAwesome");
    iconFont.setWeight(QFont::Normal);
    iconFont.setPixelSize(pixelSize);
    this->setFont(iconFont);
    d->_pAwesome = awesome;
    this->setText(QChar(awesome));
    this->setFixedSize(fixedWidth, fixedHeight);
    connect(this, &ElaIconButton::pIsSelectedChanged, this, [this]() {
        AnimateHighlight();
    });
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
    });
}

ElaIconButton::~ElaIconButton()
{
    // Animation targets live in the private object, which is released before
    // QObject deletes child animations. Stop them while both are still valid.
    for(auto* fade:findChildren<QPropertyAnimation*>(QString(),Qt::FindDirectChildrenOnly)) {
        QObject::disconnect(fade,nullptr,this,nullptr);fade->stop();delete fade;
    }
}

void ElaIconButton::setAwesome(ElaIconType::IconName awesome)
{
    Q_D(ElaIconButton);
    d->_pAwesome = awesome;
    this->setText(QChar(awesome));
}

ElaIconType::IconName ElaIconButton::getAwesome() const
{
    return this->d_ptr->_pAwesome;
}

void ElaIconButton::setPixmap(const QPixmap& pix)
{
    Q_D(ElaIconButton);
    d->_iconPix = pix.copy();
}

void ElaIconButton::setFluentGlyph(char16_t glyph)
{
    _fluentGlyph = glyph;
    update();
}

char16_t ElaIconButton::getFluentGlyph() const
{
    return _fluentGlyph;
}

void ElaIconButton::setGlyphRotation(qreal degrees)
{
    if (qFuzzyCompare(_glyphRotation, degrees))
    {
        return;
    }
    _glyphRotation = degrees;
    update();
}

void ElaIconButton::AnimateHighlight()
{
    Q_D(ElaIconButton);
    const QColor color=d->_themeMode==ElaThemeType::Light?d->_pLightHoverColor:d->_pDarkHoverColor;
    const int target=isEnabled() && (underMouse() || d->_pIsSelected)?color.alpha():0;
    if(d->_hoverAnimation){d->_hoverAnimation->stop();d->_hoverAnimation->deleteLater();}
    auto* fade=new QPropertyAnimation(d,"pHoverAlpha",this);d->_hoverAnimation=fade;
    fade->setStartValue(d->_pHoverAlpha);fade->setEndValue(target);
    fade->setDuration(target?160:210);fade->setEasingCurve(QEasingCurve::OutCubic);
    connect(fade,&QPropertyAnimation::valueChanged,this,[this]{update();});
    fade->start(QAbstractAnimation::DeleteWhenStopped);
}

bool ElaIconButton::event(QEvent* event)
{
    const bool result=QPushButton::event(event);
    if(event->type()==QEvent::Enter || event->type()==QEvent::Leave || event->type()==QEvent::EnabledChange)
        AnimateHighlight();
    return result;
}

void ElaIconButton::paintEvent(QPaintEvent* event)
{
    Q_D(ElaIconButton);
    QPainter painter(this);
    painter.save();
    painter.translate(property("GrancypherIconOffsetX").toDouble(), 0);
    painter.setOpacity(d->_pOpacity);
    painter.setRenderHints(QPainter::SmoothPixmapTransform | QPainter::Antialiasing | QPainter::TextAntialiasing);
    painter.setPen(Qt::NoPen);
    QColor hoverColor=d->_themeMode==ElaThemeType::Light?d->_pLightHoverColor:d->_pDarkHoverColor;
    const bool solid=property("GrancypherSolidHighlight").toBool();
    hoverColor.setAlpha(!isEnabled()?0:solid && d->_pIsSelected?hoverColor.alpha():d->_pHoverAlpha);
    painter.setBrush(hoverColor);
    if(property("GrancypherSolidHighlight").toBool())
        painter.drawRoundedRect(rect(), d->_pBorderRadius, d->_pBorderRadius);
    else
        ElaPaintSoftHighlight(painter, QRectF(rect()), painter.brush().color());
    if (isEnabled() && isDown())
    {
        painter.setBrush(ElaThemeColor(d->_themeMode, BasicPressAlpha));
        if(property("GrancypherSolidHighlight").toBool())
            painter.drawRoundedRect(rect(), d->_pBorderRadius, d->_pBorderRadius);
        else
            ElaPaintSoftHighlight(painter, QRectF(rect()), painter.brush().color());
    }
    // Grancypher：不画键盘焦点描边。图标按钮点完会保留焦点，那条 1.5px
    // 的主题色边框会一直留在按钮上；点击反馈已经有按下的底色，不需要它。
    // 图标绘制
    if (!d->_iconPix.isNull())
    {
        QPainterPath path;
        path.addEllipse(rect());
        painter.setClipPath(path);
        painter.drawPixmap(rect(), d->_iconPix);
    }
    else if (_fluentGlyph != 0 || static_cast<int>(d->_pAwesome) != 0)
    {
        // Grancypher：优先用 Fluent 图标字体。
        //
        // 颜色表达式与下面 ElaAwesome 分支完全一致——只换字体，不换配色，
        // 这样 Dawn/Dusk 和悬停高亮的行为保持原样。
        const bool rotated = !qFuzzyIsNull(_glyphRotation);
        if (rotated)
        {
            painter.save();
            painter.translate(rect().center());
            painter.rotate(_glyphRotation);
            painter.translate(-rect().center());
        }
        const char16_t fluentGlyph = _fluentGlyph != 0
            ? _fluentGlyph : ElaFluentIcon::GlyphFor(d->_pAwesome);
        int legacySize = font().pixelSize();
        if (legacySize <= 0) legacySize = qMax(8, static_cast<int>(qMin(width(), height()) * 0.58));
        const QColor ink = !isEnabled() ? ElaThemeColor(d->_themeMode, BasicTextDisable)
            : d->_themeMode == ElaThemeType::Light
                ? (underMouse() ? d->_pLightHoverIconColor : d->_pLightIconColor)
                : (underMouse() ? d->_pDarkHoverIconColor : d->_pDarkIconColor);
        const QRectF legacyBounds((width() - legacySize) / 2.0, (height() - legacySize) / 2.0,
                                  legacySize, legacySize);
        // Explicit alternate glyphs (e.g. unpin) retain their own semantics.
        const bool alternate = _fluentGlyph != 0 && _fluentGlyph != ElaFluentIcon::GlyphFor(d->_pAwesome);
        const bool unpinned = d->_pAwesome == ElaIconType::Thumbtack && fluentGlyph == ElaFluentIcon::Glyph::kUnpin;
        if ((!alternate || unpinned) && ElaFluentIcon::PaintLegacyTool(painter, d->_pAwesome, legacyBounds, ink, unpinned))
        {
            // Painted using the original filled contours, with no extra stroke.
        }
        else if (fluentGlyph != 0 && ElaFluentIcon::IsAvailable())
        {
            QFont iconFont(ElaFluentIcon::FontFamily());
            // 构造函数里把图标像素尺寸存进了 QWidget 的 font，直接读回来，
            // 这样「竖栏 15px / 关闭按钮 14px」这些既定尺寸全部保持原样。
            int pixel = font().pixelSize();
            if (pixel <= 0)
            {
                pixel = qMax(8, static_cast<int>(qMin(width(), height()) * 0.58));
            }
            iconFont.setWeight(QFont::Normal);
            iconFont.setPixelSize(pixel);
            painter.setFont(iconFont);
            painter.setPen(isEnabled() ? d->_themeMode == ElaThemeType::Light ? underMouse() ? d->_pLightHoverIconColor : d->_pLightIconColor : underMouse() ? d->_pDarkHoverIconColor
                                                                                                                                                             : d->_pDarkIconColor
                                       : ElaThemeColor(d->_themeMode, BasicTextDisable));
            painter.drawText(rect(), Qt::AlignCenter, QString(QChar(fluentGlyph)));
        }
        else
        {
            painter.setPen(isEnabled() ? d->_themeMode == ElaThemeType::Light ? underMouse() ? d->_pLightHoverIconColor : d->_pLightIconColor : underMouse() ? d->_pDarkHoverIconColor
                                                                                                                                                             : d->_pDarkIconColor
                                       : ElaThemeColor(d->_themeMode, BasicTextDisable));
            painter.drawText(rect(), Qt::AlignCenter, QChar(d->_pAwesome));
        }
        if (rotated)
        {
            painter.restore();
        }
    }
    painter.restore();
}
