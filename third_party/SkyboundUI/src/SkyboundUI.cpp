#include <QCursor>
#include <QEvent>
#include <QFile>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLinearGradient>
#include <QMenu>
#include <QMouseEvent>
#include <QPainterPath>
#include <QRadialGradient>
#include <QResource>
#include <QStyleFactory>
#include <QVBoxLayout>
#include <QWindow>
#include <SkyboundUI/SkyboundUI.h>
#include <algorithm>
#include <cmath>
static void skyboundResources() { Q_INIT_RESOURCE(resources); }
namespace Skybound {
static QFont bodyFont(int px = 14, bool bold = false) {
    QFont f;
    f.setFamilies({"Microsoft YaHei UI", "Noto Sans CJK SC", "Segoe UI", "sans-serif"});
    f.setPixelSize(px);
    f.setBold(bold);
    return f;
}
static QFont displayFont(int px = 18, bool bold = true) {
    QFont f;
    f.setFamilies({"Georgia", "Noto Serif CJK SC", "DejaVu Serif"});
    f.setPixelSize(px);
    f.setBold(bold);
    return f;
}
static QLinearGradient vertical(QRectF r, QColor a, QColor b) {
    QLinearGradient g(r.topLeft(), r.bottomLeft());
    g.setColorAt(0, a);
    g.setColorAt(1, b);
    return g;
}
static void shadowText(QPainter &p, QRectF r, int flags, const QString &text, QColor color,
                       QColor shadow = QColor(9, 24, 30, 180)) {
    p.setPen(shadow);
    p.drawText(r.translated(0, 1), flags, text);
    p.setPen(color);
    p.drawText(r, flags, text);
}
QColor accentColor(Accent a) {
    switch (a) {
    case Accent::Gold:
        return QColor("#cfad57");
    case Accent::Crimson:
        return QColor("#c85b50");
    case Accent::Success:
        return QColor("#73a77b");
    default:
        return QColor("#50bbd3");
    }
}
void paintGem(QPainter &p, QPointF c, qreal size, Accent accent) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath gem;
    gem.moveTo(c.x(), c.y() - size);
    gem.lineTo(c.x() + size * .66, c.y());
    gem.lineTo(c.x(), c.y() + size);
    gem.lineTo(c.x() - size * .66, c.y());
    gem.closeSubpath();
    p.setPen(QPen(QColor("#5a554c"), 1));
    p.setBrush(vertical(gem.boundingRect(), QColor("#e3dbc5"), QColor("#786e5d")));
    p.drawPath(gem);
    p.translate(c);
    p.scale(.7, .7);
    p.translate(-c);
    QColor base = accentColor(accent);
    p.setPen(QPen(QColor("#e9f9f5"), .6));
    p.setBrush(vertical(gem.boundingRect(), base.lighter(165), base.darker(135)));
    p.drawPath(gem);
    QPainterPath facet;
    facet.moveTo(c.x(), c.y() - size);
    facet.lineTo(c.x(), c.y() + size * .15);
    facet.lineTo(c.x() - size * .66, c.y());
    facet.closeSubpath();
    p.fillPath(facet, QColor(255, 255, 255, 100));
    p.restore();
}
void paintPanel(QPainter &p, QRectF rect, PanelTone tone, const QString &title, bool titleGems) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = rect.adjusted(5, 4, -5, -6);
    bool dark = tone == PanelTone::Dark;
    p.setPen(QPen(QColor(5, 17, 20, 32), 6));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r.translated(0, 2), 8, 8);
    auto metal = vertical(r, QColor("#bcb39d"), QColor("#6f695e"));
    metal.setColorAt(.12, QColor("#eee6d4"));
    metal.setColorAt(.27, QColor("#7b776b"));
    metal.setColorAt(.78, QColor("#a39b88"));
    p.setPen(QPen(QColor("#444a46"), 1));
    p.setBrush(metal);
    p.drawRoundedRect(r, 7, 7);
    QRectF inner = r.adjusted(2.7, 2.7, -2.7, -2.7);
    p.setPen(QPen(dark ? QColor("#b3a68a") : QColor("#efeee4"), .9));
    p.setBrush(vertical(inner, dark ? QColor("#383735") : QColor("#eeede3"),
                        dark ? QColor("#1b3138") : QColor("#cfd9d4")));
    p.drawRoundedRect(inner, 4, 4);
    if (!title.isEmpty()) {
        p.save();
        QPainterPath clip;
        clip.addRoundedRect(inner, 4, 4);
        p.setClipPath(clip);
        QRectF header(inner.left(), inner.top(), inner.width(), 30);
        auto g = vertical(header, dark ? QColor("#6e6e65") : QColor("#f3efdf"),
                          dark ? QColor("#383e3c") : QColor("#d4d8cb"));
        g.setColorAt(.45, dark ? QColor("#555b57") : QColor("#faf7eb"));
        p.fillRect(header, g);
        p.restore();
        p.setPen(QPen(QColor(dark ? "#a69d87" : "#a6a38f"), .7));
        p.drawLine(QPointF(inner.left() + 12, inner.top() + 30),
                   QPointF(inner.right() - 12, inner.top() + 30));
        p.setFont(displayFont(14));
        shadowText(p, QRectF(inner.left() + 18, inner.top(), inner.width() - 36, 29),
                   Qt::AlignCenter, title, dark ? QColor("#eee8d5") : QColor("#535248"),
                   dark ? QColor(5, 15, 20, 150) : QColor(255, 255, 255, 190));
        if (titleGems) {
            paintGem(p, QPointF(inner.left() + 14, inner.top() + 15), 6);
            paintGem(p, QPointF(inner.right() - 14, inner.top() + 15), 6);
        }
    }
    p.restore();
}
void paintCanvas(QPainter &p, QRectF r) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    auto g = vertical(r, QColor("#334d57"), QColor("#17313a"));
    g.setColorAt(.48, QColor("#648187"));
    p.fillRect(r, g);
    QRadialGradient light(r.center() + QPointF(0, -r.height() * .25), r.width() * .65);
    light.setColorAt(0, QColor(237, 232, 207, 85));
    light.setColorAt(1, Qt::transparent);
    p.fillRect(r, light);
    p.setPen(QPen(QColor(210, 224, 215, 22), 1));
    QPointF c(r.center().x(), r.center().y());
    qreal radius = std::min(r.width(), r.height()) * .4;
    for (qreal f : {.65, .81, 1.0})
        p.drawEllipse(c, radius * f, radius * f);
    for (int i = 0; i < 16; i++) {
        qreal a = i * 3.141592653589793 / 8;
        p.drawLine(c + QPointF(std::cos(a), std::sin(a)) * radius * .82,
                   c + QPointF(std::cos(a), std::sin(a)) * radius);
    }
    QPainterPath compass;
    compass.moveTo(c + QPointF(0, -radius * .9));
    compass.lineTo(c + QPointF(radius * .12, 0));
    compass.lineTo(c + QPointF(0, radius * .9));
    compass.lineTo(c + QPointF(-radius * .12, 0));
    compass.closeSubpath();
    p.fillPath(compass, QColor(233, 238, 218, 10));
    p.drawPath(compass);
    p.restore();
}
void paintIcon(QPainter &p, QRectF r, Icon icon, QColor color) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(r.center());
    p.scale(r.width() / 24., r.height() / 24.);
    p.setPen(QPen(color, 1.7, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    QPainterPath a;
    switch (icon) {
    case Icon::Back:
    case Icon::Forward: {
        qreal s = icon == Icon::Back ? 1 : -1;
        a.moveTo(7 * s, 0);
        a.lineTo(-7 * s, 0);
        a.moveTo(0, -6);
        a.lineTo(-7 * s, 0);
        a.lineTo(0, 6);
        p.drawPath(a);
        break;
    }
    case Icon::Reload:
        p.drawArc(QRectF(-8, -8, 16, 16), 40 * 16, 295 * 16);
        a.moveTo(7, -8);
        a.lineTo(7, -2);
        a.lineTo(1, -2);
        p.drawPath(a);
        break;
    case Icon::Home:
        a.moveTo(-8, -1);
        a.lineTo(-8, 8);
        a.lineTo(-2, 8);
        a.lineTo(-2, 2);
        a.lineTo(3, 2);
        a.lineTo(3, 8);
        a.lineTo(8, 8);
        a.lineTo(8, -1);
        a.moveTo(-10, 0);
        a.lineTo(0, -9);
        a.lineTo(10, 0);
        p.drawPath(a);
        break;
    case Icon::Star:
        for (int i = 0; i < 10; i++) {
            qreal ang = (-90 + 36 * i) * 3.141592653589793 / 180, rad = i % 2 ? 4.5 : 9;
            QPointF pt(std::cos(ang) * rad, std::sin(ang) * rad);
            if (i == 0)
                a.moveTo(pt);
            else
                a.lineTo(pt);
        }
        a.closeSubpath();
        p.drawPath(a);
        break;
    case Icon::Search:
        p.drawEllipse(QRectF(-8, -8, 11, 11));
        p.drawLine(QPointF(1, 1), QPointF(7, 7));
        break;
    case Icon::Close:
        p.drawLine(QPointF(-6, -6), QPointF(6, 6));
        p.drawLine(QPointF(6, -6), QPointF(-6, 6));
        break;
    case Icon::Minimize:
        p.drawLine(QPointF(-6, 1), QPointF(6, 1));
        break;
    case Icon::Maximize:
        p.drawRoundedRect(QRectF(-6, -6, 12, 12), 1, 1);
        break;
    case Icon::Restore:
        p.drawRect(QRectF(-7, -4, 10, 10));
        a.moveTo(-3, -7);
        a.lineTo(7, -7);
        a.lineTo(7, 3);
        p.drawPath(a);
        break;
    case Icon::Menu:
        for (int y : {-6, 0, 6})
            p.drawLine(QPointF(-8, y), QPointF(8, y));
        break;
    case Icon::Plus:
        p.drawLine(QPointF(-7, 0), QPointF(7, 0));
        p.drawLine(QPointF(0, -7), QPointF(0, 7));
        break;
    case Icon::Chevron:
        a.moveTo(-5, -2);
        a.lineTo(0, 3);
        a.lineTo(5, -2);
        p.drawPath(a);
        break;
    case Icon::Check:
        a.moveTo(-7, 0);
        a.lineTo(-2, 5);
        a.lineTo(8, -6);
        p.drawPath(a);
        break;
    case Icon::Mail:
        p.drawRoundedRect(QRectF(-9, -6, 18, 13), 1, 1);
        a.moveTo(-8, -5);
        a.lineTo(0, 1);
        a.lineTo(8, -5);
        p.drawPath(a);
        break;
    case Icon::Settings:
        for (int i = 0; i < 8; i++) {
            p.save();
            p.rotate(i * 45);
            p.drawLine(QPointF(0, -7), QPointF(0, -10));
            p.restore();
        }
        p.drawEllipse(QRectF(-7, -7, 14, 14));
        p.drawEllipse(QRectF(-2.5, -2.5, 5, 5));
        break;
    case Icon::Clock:
        p.drawEllipse(QRectF(-9, -9, 18, 18));
        a.moveTo(0, -5);
        a.lineTo(0, 0);
        a.lineTo(4, 2);
        p.drawPath(a);
        break;
    case Icon::Folder:
        a.moveTo(-9, 7);
        a.lineTo(-9, -6);
        a.lineTo(-2, -6);
        a.lineTo(0, -3);
        a.lineTo(9, -3);
        a.lineTo(9, 7);
        a.closeSubpath();
        p.drawPath(a);
        break;
    case Icon::Bell:
        a.moveTo(-8, 6);
        a.cubicTo(-4, 3, -6, 0, -5, -4);
        a.cubicTo(-4, -10, 4, -10, 5, -4);
        a.cubicTo(6, 0, 4, 3, 8, 6);
        a.closeSubpath();
        p.drawPath(a);
        p.drawArc(QRectF(-2, 6, 4, 4), 180 * 16, 180 * 16);
        break;
    default:
        break;
    }
    p.restore();
}
Panel::Panel(const QString &title, PanelTone tone, QWidget *parent)
    : QWidget(parent), title_(title), tone_(tone), content_(new QWidget(this)) {
    content_->setAutoFillBackground(false);
    setMinimumSize(140, 100);
    setTone(tone);
}
QWidget *Panel::contentWidget() const { return content_; }
void Panel::setTitle(const QString &title) {
    title_ = title;
    positionContent();
    update();
}
void Panel::setTitleGemsVisible(bool visible) {
    titleGems_ = visible;
    update();
}
bool Panel::titleGemsVisible() const { return titleGems_; }
void Panel::setTone(PanelTone tone) {
    tone_ = tone;
    QPalette pal = content_->palette();
    pal.setColor(QPalette::WindowText,
                 tone == PanelTone::Dark ? QColor("#e5e5d0") : QColor("#3e514f"));
    content_->setPalette(pal);
    update();
}
QSize Panel::sizeHint() const { return {320, 220}; }
void Panel::positionContent() {
    content_->setGeometry(12, title_.isEmpty() ? 12 : 40, std::max(0, width() - 24),
                          std::max(0, height() - (title_.isEmpty() ? 24 : 59)));
}
void Panel::resizeEvent(QResizeEvent *e) {
    QWidget::resizeEvent(e);
    positionContent();
}
void Panel::paintEvent(QPaintEvent *) {
    QPainter p(this);
    paintPanel(p, rect(), tone_, title_, titleGems_);
}
Button::Button(const QString &text, QWidget *parent) : QAbstractButton(parent) {
    setText(text);
    setAttribute(Qt::WA_Hover);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    hoverAnimation_.setDuration(130);
    hoverAnimation_.setEasingCurve(QEasingCurve::OutCubic);
    connect(&hoverAnimation_, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
        hover_ = v.toReal();
        update();
    });
}
void Button::setGlyph(Icon i) {
    icon_ = i;
    update();
}
void Button::setVariant(ButtonVariant v) {
    variant_ = v;
    updateGeometry();
    update();
}
void Button::setPreviewState(VisualState s) {
    preview_ = s;
    update();
}
QSize Button::sizeHint() const {
    return variant_ == ButtonVariant::Navigation
               ? QSize(76, 62)
               : QSize(std::max(110, fontMetrics().horizontalAdvance(text()) +
                                         (icon_ == Icon::None ? 42 : 66)),
                       42);
}
bool Button::event(QEvent *e) {
    if (e->type() == QEvent::Enter || e->type() == QEvent::Leave) {
        hoverAnimation_.stop();
        hoverAnimation_.setStartValue(hover_);
        hoverAnimation_.setEndValue(e->type() == QEvent::Enter ? 1. : 0.);
        hoverAnimation_.start();
    }
    if (e->type() == QEvent::FocusIn) {
        // 焦点框只在键盘导航时画。鼠标点一下按钮同样会让它拿到焦点，
        // 那时画一圈金色虚线只是干扰——用户看到的就是「按完按钮留个虚线框」。
        const auto reason = static_cast<QFocusEvent *>(e)->reason();
        focusRing_ = reason == Qt::TabFocusReason ||
                     reason == Qt::BacktabFocusReason ||
                     reason == Qt::ShortcutFocusReason;
        update();
    }
    if (e->type() == QEvent::FocusOut) {
        focusRing_ = false;
        update();
    }
    return QAbstractButton::event(e);
}
static QPainterPath buttonPath(QRectF r, bool nav) {
    QPainterPath path;
    if (!nav) {
        path.addRoundedRect(r, 5, 5);
        return path;
    }
    path.moveTo(r.left() + 3, r.top());
    path.lineTo(r.right() - 3, r.top());
    path.quadTo(r.right(), r.top(), r.right(), r.top() + 3);
    path.lineTo(r.right(), r.bottom() - 17);
    path.cubicTo(r.right(), r.bottom() - 3, r.center().x() + 16, r.bottom(), r.center().x(),
                 r.bottom());
    path.cubicTo(r.center().x() - 16, r.bottom(), r.left(), r.bottom() - 3, r.left(),
                 r.bottom() - 17);
    path.lineTo(r.left(), r.top() + 3);
    path.quadTo(r.left(), r.top(), r.left() + 3, r.top());
    path.closeSubpath();
    return path;
}
void Button::paintEvent(QPaintEvent *) {
    VisualState s = preview_;
    if (s == VisualState::Automatic)
        s = !isEnabled()   ? VisualState::Disabled
            : isDown()     ? VisualState::Pressed
            : isChecked()  ? VisualState::Selected
            : underMouse() ? VisualState::Hover
                           : VisualState::Rest;
    bool nav = variant_ == ButtonVariant::Navigation, disabled = s == VisualState::Disabled,
         pressed = s == VisualState::Pressed;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (disabled)
        p.setOpacity(.52);
    QRectF r = QRectF(rect()).adjusted(3.5, 3.5, -3.5, -5.5);
    if (pressed)
        r.translate(0, 1);
    auto shape = buttonPath(r, nav);
    p.setPen(QPen(QColor(8, 26, 30, 70), 2.5));
    p.setBrush(Qt::NoBrush);
    p.drawPath(buttonPath(r.translated(0, 1.5), nav));
    auto metal = vertical(r, QColor("#e5dfcb"), QColor("#6d766e"));
    metal.setColorAt(.25, QColor("#8e9b95"));
    metal.setColorAt(.65, QColor("#c9d4c9"));
    p.setPen(QPen(QColor("#4e666b"), .85));
    p.setBrush(metal);
    p.drawPath(shape);
    auto inner = r.adjusted(2, 2, -2, -2);
    QColor top("#65bdd0"), bottom("#235362");
    if (variant_ == ButtonVariant::Metal) {
        top = QColor("#dcd9c9");
        bottom = QColor("#8c978e");
    }
    if (variant_ == ButtonVariant::Danger) {
        top = QColor("#ce8273");
        bottom = QColor("#783e3d");
    }
    if (s == VisualState::Hover || s == VisualState::Selected) {
        top = top.lighter(117);
        bottom = bottom.lighter(125);
    }
    if (pressed) {
        top = top.darker(115);
        bottom = bottom.darker(115);
    }
    auto g = vertical(inner, top, bottom);
    g.setColorAt(.48, top.darker(118));
    g.setColorAt(.51, bottom.lighter(108));
    p.setPen(QPen(QColor(235, 255, 249, 150), .75));
    p.setBrush(g);
    auto inside = buttonPath(inner, nav);
    p.drawPath(inside);
    p.save();
    p.setClipPath(inside);
    QPainterPath shine;
    shine.moveTo(inner.topLeft());
    shine.lineTo(inner.topRight());
    shine.cubicTo(inner.center().x() + 20, inner.center().y() - 3, inner.center().x() - 18,
                  inner.center().y() + 4, inner.left(), inner.top() + inner.height() * .3);
    shine.closeSubpath();
    p.fillPath(shine, QColor(255, 255, 255, pressed ? 10 : 42));
    p.restore();
    bool highlight = s == VisualState::Hover || s == VisualState::Selected;
    if (highlight) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(158, 241, 255, 180), 1));
        p.drawPath(shape);
    }
    if (preview_ == VisualState::Automatic && hover_ > .01 && !disabled && !highlight) {
        p.setOpacity(hover_ * .5);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor("#c1fbff"), 1));
        p.drawPath(shape);
        p.setOpacity(1);
    }
    QColor ink = variant_ == ButtonVariant::Metal ? QColor("#344f54") : QColor("#edfbf9");
    if (nav) {
        if (icon_ != Icon::None)
            paintIcon(p, QRectF(r.center().x() - 11, r.top() + 6, 22, 22), icon_, ink);
        p.setFont(displayFont(13));
        shadowText(p, QRectF(r.left() + 3, r.bottom() - 23, r.width() - 6, 19), Qt::AlignCenter,
                   text(), ink);
    } else if (text().isEmpty()) {
        qreal size = width() < 36 ? 13 : 20;
        paintIcon(p, QRectF(r.center().x() - size / 2, r.center().y() - size / 2, size, size),
                  icon_, ink);
    } else {
        int off = icon_ == Icon::None ? 0 : 24;
        p.setFont(bodyFont(height() < 32 ? 11 : 14, true));
        if (icon_ != Icon::None)
            paintIcon(p, QRectF(r.left() + 12, r.center().y() - 8, 16, 16), icon_, ink);
        shadowText(p, r.adjusted(9 + off, 0, -9, -1), Qt::AlignCenter, text(), ink,
                   variant_ == ButtonVariant::Metal ? QColor(255, 255, 255, 140)
                                                    : QColor(6, 34, 44, 190));
    }
    if (s == VisualState::Selected)
        paintGem(p, QPointF(r.right() - 7, r.top() + 7), 3.8, Accent::Gold);
    if (hasFocus() && focusRing_ && preview_ == VisualState::Automatic) {
        p.setPen(QPen(QColor("#f0d898"), 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawPath(buttonPath(r.adjusted(4, 4, -4, -4), nav));
    }
}
LineEdit::LineEdit(QWidget *parent) : QLineEdit(parent) {
    setFrame(false);
    setMinimumHeight(36);
    setTextMargins(12, 1, 12, 1);
    setAttribute(Qt::WA_Hover);
    setStyleSheet("QLineEdit{background:transparent;border:0;color:#384e52;selection-background-"
                  "color:#6fa9b8;selection-color:white;}");
}
void LineEdit::setSearchVisible(bool v) {
    search_ = v;
    setTextMargins(v ? 35 : 12, 1, 12, 1);
    update();
}
QSize LineEdit::sizeHint() const { return {240, 38}; }
bool LineEdit::event(QEvent *e) {
    if (e->type() == QEvent::Enter || e->type() == QEvent::Leave || e->type() == QEvent::FocusIn ||
        e->type() == QEvent::FocusOut)
        update();
    return QLineEdit::event(e);
}
void LineEdit::paintEvent(QPaintEvent *e) {
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF r = QRectF(rect()).adjusted(1.5, 2, -1.5, -2);
        p.setPen(QPen(hasFocus() ? QColor("#2d98b5") : QColor("#7e9fa4"), hasFocus() ? 1.6 : 1));
        p.setBrush(vertical(r, QColor("#d9e5df"), QColor("#faf9ee")));
        p.drawRoundedRect(r, 4, 4);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 190), .7));
        p.drawRoundedRect(r.adjusted(1.5, 1.5, -1.5, -1.5), 3, 3);
        if (search_)
            paintIcon(p, QRectF(12, height() / 2. - 8, 16, 16), Icon::Search, QColor("#55858f"));
    }
    QLineEdit::paintEvent(e);
}
ComboBox::ComboBox(QWidget *parent) : QComboBox(parent) { setMinimumHeight(34); }
void ComboBox::paintEvent(QPaintEvent *event) {
    QComboBox::paintEvent(event);
    QPainter p(this);
    paintIcon(p, QRectF(width() - 20, height() / 2. - 7, 14, 14), Icon::Chevron,
              isEnabled() ? QColor("#47717a") : QColor("#8e9b8d"));
}
Toggle::Toggle(QWidget *p) : QAbstractButton(p) {
    setCheckable(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover);
    setAccessibleName("Toggle");
    setCursor(Qt::PointingHandCursor);
}
QSize Toggle::sizeHint() const { return {48, 26}; }
bool Toggle::event(QEvent *e) {
    if (e->type() == QEvent::Enter || e->type() == QEvent::Leave)
        update();
    return QAbstractButton::event(e);
}
void Toggle::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled())
        p.setOpacity(.45);
    QRectF r = QRectF(rect()).adjusted(2, 3, -2, -3);
    p.setPen(QPen(hasFocus() ? QColor("#caad67") : QColor("#7b8478"), 1));
    p.setBrush(vertical(r, QColor("#4e625e"), QColor("#a2aaa0")));
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    if (isChecked()) {
        p.setBrush(vertical(r, QColor("#3b8998"), QColor("#173e48")));
        p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    }
    QRectF knob(isChecked() ? r.right() - r.height() + 1 : r.left() + 1, r.top() + 1,
                r.height() - 2, r.height() - 2);
    p.setPen(QPen(QColor("#817864"), .9));
    p.setBrush(vertical(knob, QColor("#f5f0dc"), QColor("#a5b7ad")));
    p.drawEllipse(knob);
    paintGem(p, knob.center(), 4.6, isChecked() ? Accent::Azure : Accent::Gold);
}
static void selectionPaint(QPainter &p, QAbstractButton *w, bool radio, int check) {
    p.setRenderHint(QPainter::Antialiasing);
    if (!w->isEnabled())
        p.setOpacity(.45);
    QRectF r(2, w->height() / 2. - 8, 16, 16);
    p.setPen(QPen(w->hasFocus() ? QColor("#bd9d54") : QColor("#7a8a80"), 1));
    p.setBrush(vertical(r, QColor("#faf6e6"), QColor("#d3dbcc")));
    if (radio)
        p.drawEllipse(r);
    else
        p.drawRoundedRect(r, 2.5, 2.5);
    if (check) {
        if (radio) {
            paintGem(p, r.center(), 5.5);
        } else if (check == 2)
            paintIcon(p, r.adjusted(2, 2, -2, -2), Icon::Check, QColor("#267f91"));
        else {
            p.setPen(QPen(QColor("#267f91"), 2));
            p.drawLine(r.center() + QPointF(-4, 0), r.center() + QPointF(4, 0));
        }
    }
    p.setFont(w->font());
    p.setPen(w->palette().color(QPalette::WindowText));
    p.drawText(QRectF(26, 0, w->width() - 28, w->height()), Qt::AlignVCenter | Qt::AlignLeft,
               w->text());
}
CheckBox::CheckBox(const QString &text, QWidget *p) : QCheckBox(text, p) {
    setMinimumHeight(26);
    setFocusPolicy(Qt::StrongFocus);
}
QSize CheckBox::sizeHint() const { return QCheckBox::sizeHint() + QSize(12, 4); }
void CheckBox::paintEvent(QPaintEvent *) {
    QPainter p(this);
    selectionPaint(p, this, false, int(checkState()));
}
RadioButton::RadioButton(const QString &text, QWidget *p) : QRadioButton(text, p) {
    setMinimumHeight(26);
    setFocusPolicy(Qt::StrongFocus);
}
QSize RadioButton::sizeHint() const { return QRadioButton::sizeHint() + QSize(12, 4); }
void RadioButton::paintEvent(QPaintEvent *) {
    QPainter p(this);
    selectionPaint(p, this, true, isChecked() ? 2 : 0);
}
ProgressBar::ProgressBar(Accent a, QWidget *p) : QProgressBar(p), accent_(a) {
    setTextVisible(false);
    setMinimumHeight(12);
}
void ProgressBar::setAccent(Accent a) {
    accent_ = a;
    update();
}
QSize ProgressBar::sizeHint() const { return {220, 14}; }
void ProgressBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = QRectF(rect()).adjusted(1.5, 2, -1.5, -2);
    p.setBrush(vertical(r, QColor("#343d3a"), QColor("#72776a")));
    p.setPen(QPen(QColor("#b5b09a"), .9));
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
    double f = maximum() == minimum()
                   ? 0
                   : std::clamp(double(value() - minimum()) / (maximum() - minimum()), 0., 1.);
    if (f > 0) {
        QRectF inner = r.adjusted(1.5, 1.5, -1.5, -1.5);
        QPainterPath clip;
        clip.addRoundedRect(inner, inner.height() / 2, inner.height() / 2);
        p.setClipPath(clip);
        QRectF fill = inner;
        fill.setWidth(inner.width() * f);
        QColor c = accentColor(accent_);
        auto g = vertical(inner, c.lighter(130), c.darker(145));
        g.setColorAt(.5, c);
        p.fillRect(fill, g);
        p.setPen(QPen(QColor(255, 255, 255, 140), .6));
        p.drawLine(fill.topLeft() + QPointF(2, .5), fill.topRight() + QPointF(-1, .5));
        p.setClipping(false);
    }
    if (isTextVisible()) {
        p.setFont(bodyFont(11));
        shadowText(p, r, Qt::AlignCenter, text(), QColor("#f2edd9"));
    }
}
StatRow::StatRow(const QString &label, const QString &value, Accent a, QWidget *p)
    : QWidget(p), label_(label), value_(value), accent_(a) {
    setMinimumHeight(32);
    setAccessibleName(label);
    setAccessibleDescription(value);
    setToolTip(label + ": " + value);
}
void StatRow::setValue(const QString &value) {
    value_ = value;
    setAccessibleDescription(value);
    setToolTip(label_ + ": " + value);
    update();
}
QString StatRow::value() const { return value_; }
QSize StatRow::sizeHint() const { return {220, 34}; }
void StatRow::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = QRectF(rect()).adjusted(0, 2, 0, -2);
    p.setPen(QPen(QColor("#b4b8a7"), .7));
    p.setBrush(vertical(r, QColor("#74776c"), QColor("#626e66")));
    p.drawRoundedRect(r, 1.5, 1.5);
    p.setPen(QPen(QColor(236, 234, 211, 70), .6));
    p.drawLine(r.bottomLeft(), r.bottomRight());
    paintGem(p, QPointF(15, height() / 2.), 7.5, accent_);
    p.setFont(bodyFont(12));
    p.setPen(QColor("#e2e3d4"));
    p.drawText(
        QRectF(31, 0, width() * .42 - 31, height()), Qt::AlignVCenter | Qt::AlignLeft,
        p.fontMetrics().elidedText(label_, Qt::ElideRight, qMax(0, int(width() * .42 - 31))));
    p.setFont(displayFont(14));
    shadowText(p, QRectF(width() * .42, 0, width() * .58 - 10, height()),
               Qt::AlignVCenter | Qt::AlignRight, value_, QColor("#f4f0dc"));
}
Badge::Badge(const QString &text, Accent a, QWidget *p) : QWidget(p), text_(text), accent_(a) {
    setMinimumHeight(23);
}
QSize Badge::sizeHint() const { return {fontMetrics().horizontalAdvance(text_) + 24, 25}; }
void Badge::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = QRectF(rect()).adjusted(1, 2, -1, -2);
    QColor c = accentColor(accent_);
    p.setPen(QPen(c.darker(120), .8));
    p.setBrush(vertical(r, c.darker(180), c.darker(260)));
    p.drawRoundedRect(r, 3, 3);
    p.setFont(bodyFont(11, true));
    shadowText(p, r, Qt::AlignCenter, text_, c.lighter(165));
}
Separator::Separator(Qt::Orientation o, QWidget *p) : QWidget(p), orientation_(o) {
    setMinimumSize(o == Qt::Horizontal ? QSize(30, 10) : QSize(10, 30));
}
QSize Separator::sizeHint() const {
    return orientation_ == Qt::Horizontal ? QSize(180, 10) : QSize(10, 80);
}
void Separator::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QPointF a, b, c = QRectF(rect()).center();
    if (orientation_ == Qt::Horizontal) {
        a = {0, c.y()};
        b = {qreal(width()), c.y()};
    } else {
        a = {c.x(), 0};
        b = {c.x(), qreal(height())};
    }
    p.setPen(QPen(QColor("#9c9d89"), .8));
    p.drawLine(a, b);
    paintGem(p, c, 3.5, Accent::Gold);
}
ScrollBar::ScrollBar(Qt::Orientation o, QWidget *p) : QScrollBar(o, p) {
    setFocusPolicy(Qt::StrongFocus);
}
TabBar::TabBar(QWidget *p) : QTabBar(p) {
    setDrawBase(false);
    setExpanding(false);
    setMovable(true);
    setTabsClosable(true);
    setMouseTracking(true);
}
QSize TabBar::tabSizeHint(int index) const {
    return {std::max(145, fontMetrics().horizontalAdvance(tabText(index)) + 70), 38};
}
void TabBar::tabInserted(int index) {
    QTabBar::tabInserted(index);
    auto close = new Button(QString(), this);
    close->setGlyph(Icon::Close);
    close->setVariant(ButtonVariant::Metal);
    close->setFixedSize(24, 25);
    close->setAccessibleName("Close tab");
    setTabButton(index, QTabBar::RightSide, close);
    connect(close, &QAbstractButton::clicked, this, [this, close] {
        for (int i = 0; i < count(); i++)
            if (tabButton(i, QTabBar::RightSide) == close) {
                emit tabCloseRequested(i);
                break;
            }
    });
}
void TabBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    for (int i = 0; i < count(); i++) {
        QRectF r = QRectF(tabRect(i)).adjusted(2, 3, -2, -1);
        bool active = i == currentIndex(), hover = r.contains(mapFromGlobal(QCursor::pos()));
        QPainterPath shape;
        shape.moveTo(r.left(), r.bottom());
        shape.lineTo(r.left() + 7, r.top() + 5);
        shape.quadTo(r.left() + 8, r.top(), r.left() + 14, r.top());
        shape.lineTo(r.right() - 14, r.top());
        shape.quadTo(r.right() - 8, r.top(), r.right() - 7, r.top() + 5);
        shape.lineTo(r.right(), r.bottom());
        shape.closeSubpath();
        p.setPen(QPen(active ? QColor("#74b8c7") : QColor("#8c9586"), 1));
        p.setBrush(vertical(r,
                            active  ? QColor("#f3efdf")
                            : hover ? QColor("#d6e5df")
                                    : QColor("#b2c2bb"),
                            active ? QColor("#d3e5de") : QColor("#8da7a5")));
        p.drawPath(shape);
        if (active) {
            p.setPen(QPen(QColor("#d8bf7b"), 1.4));
            p.drawLine(r.topLeft() + QPointF(15, 2), r.topRight() + QPointF(-15, 2));
        }
        paintGem(p, QPointF(r.left() + 18, r.center().y()), 5);
        p.setPen(isTabEnabled(i) ? QColor("#3b5559") : QColor("#87918a"));
        p.setFont(bodyFont(12, active));
        p.drawText(r.adjusted(31, 0, -32, 0), Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(tabText(i), Qt::ElideRight, int(r.width() - 66)));
    }
}
Toolbar::Toolbar(QWidget *p) : QWidget(p) { setMinimumHeight(58); }
QSize Toolbar::sizeHint() const { return {600, 66}; }
void Toolbar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
    auto g = vertical(r, QColor("#7b7164"), QColor("#302e2c"));
    g.setColorAt(.12, QColor("#514c47"));
    g.setColorAt(.68, QColor("#3e3a35"));
    p.setBrush(g);
    p.setPen(QPen(QColor("#aaa891"), 1));
    p.drawRoundedRect(r, 4, 4);
    p.setPen(QPen(QColor("#86b9bf"), .8));
    p.drawLine(r.topLeft() + QPointF(3, 2), r.topRight() + QPointF(-3, 2));
    p.setPen(QPen(QColor(199, 183, 145, 30), .6));
    for (int x = 20; x < width(); x += 78) {
        QPainterPath curl;
        curl.moveTo(x, height() - 5);
        curl.cubicTo(x + 12, height() * .6, x + 35, height() * .2, x + 58, 8);
        p.drawPath(curl);
    }
}
Popover::Popover(const QString &title, QWidget *parent) : Panel(title, PanelTone::Ivory, parent) {
    setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
}
void Popover::openAt(QPoint point) {
    move(point);
    show();
    setFocus();
}
void Popover::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        close();
        event->accept();
    } else
        Panel::keyPressEvent(event);
}
Dialog::Dialog(const QString &title, QWidget *parent) : QDialog(parent) {
    setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    panel_ = new Panel(title, PanelTone::Ivory, this);
    layout->addWidget(panel_);
    setWindowTitle(title);
    connect(this, &QWidget::windowTitleChanged, panel_, &Panel::setTitle);
    resize(420, 260);
}
QWidget *Dialog::contentWidget() const { return panel_->contentWidget(); }
void Dialog::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && event->position().y() < 45 && windowHandle())
        windowHandle()->startSystemMove();
    else
        QDialog::mousePressEvent(event);
}
class TitleText : public QLabel {
  public:
    using QLabel::QLabel;

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.setFont(font());
        painter.setPen(QColor("#eee9d5"));
        painter.drawText(rect(), Qt::AlignVCenter | Qt::AlignLeft,
                         fontMetrics().elidedText(text(), Qt::ElideRight, width()));
    }
};
TitleBar::TitleBar(QWidget *parent) : QWidget(parent) {
    // 44 → 28。原版 Grancypher 的标题栏只有 26 高，44 那一档是按
    // 「面板外面还要留一圈」的示例定的，放进真正的应用窗口就显得又高又空。
    setFixedHeight(28);
    setCursor(Qt::ArrowCursor);
    setAccessibleName("Window title bar");
    auto row = new QHBoxLayout(this);
    row->setContentsMargins(7, 1, 3, 1);
    row->setSpacing(4);
    iconLabel_ = new QLabel(this);
    iconLabel_->setFixedSize(14, 14);
    iconLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    iconLabel_->hide();
    row->addWidget(iconLabel_);
    titleLabel_ = new TitleText(this);
    titleLabel_->setMinimumWidth(0);
    titleLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    titleLabel_->setFont(displayFont(12));
    titleLabel_->setStyleSheet("color:#eee9d5;background:transparent;");
    titleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    row->addWidget(titleLabel_, 1);
    minimize_ = new Button({}, this);
    maximize_ = new Button({}, this);
    close_ = new Button({}, this);
    const QList<QPair<Button *, Icon>> controls = {
        {minimize_, Icon::Minimize}, {maximize_, Icon::Maximize}, {close_, Icon::Close}};
    for (const auto &pair : controls) {
        auto button = pair.first;
        button->setGlyph(pair.second);
        button->setFixedSize(26, 24);
        button->setVariant(button == close_ ? ButtonVariant::Danger : ButtonVariant::Metal);
        row->addWidget(button);
    }
    minimize_->setObjectName("skybound.minimize");
    maximize_->setObjectName("skybound.maximize");
    close_->setObjectName("skybound.close");
    minimize_->setToolTip("Minimize");
    minimize_->setAccessibleName("Minimize");
    close_->setToolTip("Close");
    close_->setAccessibleName("Close");
    connect(minimize_, &QAbstractButton::clicked, this, [this] {
        emit minimizeRequested();
        if (target_)
            target_->showMinimized();
    });
    connect(maximize_, &QAbstractButton::clicked, this, &TitleBar::toggleMaximize);
    connect(close_, &QAbstractButton::clicked, this, [this] {
        emit closeRequested();
        if (target_)
            target_->close();
    });
    syncWindowState();
}
void TitleBar::setTargetWindow(QWidget *target) {
    if (target_)
        target_->removeEventFilter(this);
    disconnect(titleConnection_);
    disconnect(iconConnection_);
    target_ = target;
    if (target_) {
        target_->installEventFilter(this);
        setTitle(target_->windowTitle());
        setTitleIcon(target_->windowIcon());
        titleConnection_ =
            connect(target_, &QWidget::windowTitleChanged, this, &TitleBar::setTitle);
        iconConnection_ =
            connect(target_, &QWidget::windowIconChanged, this, &TitleBar::setTitleIcon);
    }
    syncWindowState();
}
QWidget *TitleBar::targetWindow() const { return target_.data(); }
void TitleBar::setTitle(const QString &title) {
    titleLabel_->setText(title);
    titleLabel_->setToolTip(title);
}
QString TitleBar::title() const { return titleLabel_->text(); }
void TitleBar::setTitleIcon(const QIcon &icon) {
    icon_ = icon;
    iconLabel_->setPixmap(icon.pixmap(QSize(14, 14), devicePixelRatioF()));
    iconLabel_->setVisible(iconVisible_ && !icon_.isNull());
}
QIcon TitleBar::titleIcon() const { return icon_; }
void TitleBar::setIconVisible(bool visible) {
    iconVisible_ = visible;
    iconLabel_->setVisible(visible && !icon_.isNull());
}
void TitleBar::setControlsVisible(bool visible) {
    for (auto button : {minimize_, maximize_, close_})
        button->setVisible(visible);
}
QSize TitleBar::sizeHint() const { return {480, 28}; }
void TitleBar::syncWindowState() {
    bool maximized = target_ && target_->isMaximized();
    maximize_->setGlyph(maximized ? Icon::Restore : Icon::Maximize);
    maximize_->setToolTip(maximized ? "Restore" : "Maximize");
    maximize_->setAccessibleName(maximized ? "Restore" : "Maximize");
    update();
}
void TitleBar::toggleMaximize() {
    emit maximizeRequested();
    if (target_) {
        if (target_->isMaximized())
            target_->showNormal();
        else
            target_->showMaximized();
    }
    syncWindowState();
}
bool TitleBar::eventFilter(QObject *object, QEvent *event) {
    if (object == target_ &&
        (event->type() == QEvent::WindowStateChange || event->type() == QEvent::WindowActivate ||
         event->type() == QEvent::WindowDeactivate))
        syncWindowState();
    return QWidget::eventFilter(object, event);
}
void TitleBar::mousePressEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton && target_ && target_->windowHandle())
        target_->windowHandle()->startSystemMove();
    else
        QWidget::mousePressEvent(event);
}
void TitleBar::mouseDoubleClickEvent(QMouseEvent *event) {
    if (event->button() == Qt::LeftButton) {
        toggleMaximize();
        event->accept();
    } else
        QWidget::mouseDoubleClickEvent(event);
}
void TitleBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    QRectF r = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
    auto metal = vertical(r, QColor("#566760"), QColor("#2f4246"));
    metal.setColorAt(.45, QColor("#3e5153"));
    p.setBrush(metal);
    p.setPen(QPen(QColor("#939f8f"), .8));
    p.drawRoundedRect(r, 3, 3);
    p.setPen(QPen(QColor(224, 223, 196, 85), .7));
    p.drawLine(r.topLeft() + QPointF(5, 1.5), r.topRight() + QPointF(-5, 1.5));
}
Window::Window(QWidget *p) : QWidget(p) {
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    // **不要开透明背景。**
    //
    // WA_TranslucentBackground 会让 Qt 建出 WS_EX_LAYERED 窗口，而分层窗口
    // 不会绘制它的**原生子窗口**。CEF 内核正是挂在 WA_NativeWindow 控件上的
    // 原生子窗口——开着的后果就是游戏区一片空白：页面其实渲染得好好的
    // （CDP 的 Page.captureScreenshot 能截到完整画面），但屏幕上什么都不出。
    //
    // 代价是窗口四角不再是透明的圆角，会露出 paintPanel 那圈 5/4 内缩外的
    // 底色。要圆角得另想办法（SetWindowRgn 之类），不能靠分层。
    // setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setMinimumSize(480, 320);
    auto layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 5, 8, 8);
    layout->setSpacing(1);
    titleBar_ = new TitleBar(this);
    titleBar_->setTargetWindow(this);
    layout->addWidget(titleBar_);
    content_ = new QWidget(this);
    content_->setCursor(Qt::ArrowCursor);
    auto inner = new QVBoxLayout(content_);
    inner->setContentsMargins(8, 6, 8, 6);
    layout->addWidget(content_, 1);
}
QWidget *Window::contentWidget() const { return content_; }
TitleBar *Window::titleBar() const { return titleBar_; }
void Window::paintEvent(QPaintEvent *) {
    QPainter p(this);
    paintPanel(p, rect(), PanelTone::Dark);
}
static Qt::Edges edgesAt(QWidget *w, QPoint pt) {
    Qt::Edges e;
    if (pt.x() < 8)
        e |= Qt::LeftEdge;
    if (pt.x() >= w->width() - 8)
        e |= Qt::RightEdge;
    if (pt.y() < 5)
        e |= Qt::TopEdge;
    if (pt.y() >= w->height() - 8)
        e |= Qt::BottomEdge;
    return e;
}
void Window::mousePressEvent(QMouseEvent *e) {
    auto edges = edgesAt(this, e->position().toPoint());
    if (e->button() == Qt::LeftButton && edges && !isMaximized() && windowHandle())
        windowHandle()->startSystemResize(edges);
    else
        QWidget::mousePressEvent(e);
}
void Window::mouseMoveEvent(QMouseEvent *e) {
    auto edges = edgesAt(this, e->position().toPoint());
    bool h = edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge),
         v = edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge);
    setCursor(h && v ? (edges.testFlag(Qt::LeftEdge) == edges.testFlag(Qt::TopEdge)
                            ? Qt::SizeFDiagCursor
                            : Qt::SizeBDiagCursor)
              : h    ? Qt::SizeHorCursor
              : v    ? Qt::SizeVerCursor
                     : Qt::ArrowCursor);
}
void install(QApplication &app) {
    skyboundResources();
    app.setStyle(QStyleFactory::create("Fusion"));
    app.setFont(bodyFont());
    QPalette palette;
    palette.setColor(QPalette::Window, QColor("#e6e8da"));
    palette.setColor(QPalette::WindowText, QColor("#3e514f"));
    palette.setColor(QPalette::Base, QColor("#f4f2e7"));
    palette.setColor(QPalette::Text, QColor("#3e514f"));
    palette.setColor(QPalette::Button, QColor("#bbc9be"));
    palette.setColor(QPalette::ButtonText, QColor("#344c50"));
    palette.setColor(QPalette::Highlight, QColor("#4e9bac"));
    palette.setColor(QPalette::HighlightedText, QColor("#fff9e7"));
    palette.setColor(QPalette::Disabled, QPalette::Text, QColor("#8f988c"));
    palette.setColor(QPalette::Disabled, QPalette::WindowText, QColor("#8f988c"));
    app.setPalette(palette);
    QFile qss(":/skybound/theme.qss");
    if (qss.open(QIODevice::ReadOnly))
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
}
} // namespace Skybound
