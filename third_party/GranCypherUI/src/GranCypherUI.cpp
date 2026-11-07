#include <GranCypherUI/GranCypherUI.h>
#include <QCursor>
#include <QEvent>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainterPath>
#include <QPixmapCache>
#include <QResource>
#include <QStyle>
#include <QVBoxLayout>
#include <QWindow>
#include <algorithm>
#include <cmath>
static void initGranCypherResources() { Q_INIT_RESOURCE(resources); }
namespace GranCypher {
static const QColor Ink("#205b97"), Blue("#008af5");
static QString stateName(State s) {
    switch (s) {
    case State::Hover:
        return "hover";
    case State::Pressed:
        return "pressed";
    case State::Checked:
        return "checked";
    case State::Disabled:
        return "disabled";
    default:
        return "normal";
    }
}
static QPixmap texture(const QString &name, int density = 1) {
    QPixmap pix;
    QString key = "grancypher:" + name + QString::number(density);
    if (!QPixmapCache::find(key, &pix)) {
        const QString tag = density > 1 ? QString("@%1x").arg(density) : QString();
        if (!pix.load(":/grancypher/" + name + tag + ".png")) {
            pix.load(":/grancypher/" + name + ".png");
            density = 1;
        }
        pix.setDevicePixelRatio(density);
        QPixmapCache::insert(key, pix);
    }
    return pix;
}
static void drawNineSlice(QPainter &p, const QRect &r, const QString &name, const QPixmap &pix) {
    if (pix.isNull() || r.isEmpty())
        return;
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const qreal density = pix.devicePixelRatio();
    const int logicalWidth = qRound(pix.width() / density),
              logicalHeight = qRound(pix.height() / density);
    QMargins m(13, 13, 13, 13);
    if (name == "window")
        m = {22, 40, 22, 22};
    else if (name == "titlebar")
        m = {24, 12, 24, 12};
    else if (name.startsWith("bookmarkbar"))
        m = {20, 12, 20, 12};
    else if (name == "toolbar" || name == "popup" || name == "menu")
        m = {20, 20, 20, 20};
    else if (name.startsWith("address"))
        m = {26, 14, 16, 14};
    else if (name.startsWith("bookmark_"))
        m = {15, 14, 15, 14};
    else if (name.startsWith("close_"))
        m = {14, 13, 14, 13};
    else if (name == "tooltip")
        m = {23, 15, 23, 20};
    else if (name == "badge")
        m = {24, 14, 24, 14};
    else if (name.startsWith("tab_") && name != "tab_new")
        m = {24, 15, 24, 5};
    else if (name == "window_button")
        m = {6, 6, 6, 6};
    else if (name == "tab_new")
        m = {14, 13, 14, 13};
    // Source caps must remain fixed; reduce proportionally only below minimum.
    const int l = std::min(m.left(), r.width() / 2), rr = std::min(m.right(), r.width() / 2);
    const int t = std::min(m.top(), r.height() / 2), b = std::min(m.bottom(), r.height() / 2);
    int sx[] = {0, m.left(), logicalWidth - m.right(), logicalWidth};
    int sy[] = {0, m.top(), logicalHeight - m.bottom(), logicalHeight};
    int dx[] = {r.x(), r.x() + l, r.x() + r.width() - rr, r.x() + r.width()};
    int dy[] = {r.y(), r.y() + t, r.y() + r.height() - b, r.y() + r.height()};
    for (int y = 0; y < 3; y++)
        for (int x = 0; x < 3; x++)
            p.drawPixmap(QRect(dx[x], dy[y], dx[x + 1] - dx[x], dy[y + 1] - dy[y]), pix,
                         QRectF(sx[x] * density, sy[y] * density, (sx[x + 1] - sx[x]) * density,
                                (sy[y + 1] - sy[y]) * density));
    p.restore();
}
void drawSkinLayer(QPainter &p, const QRect &r, const QString &name, SkinLayer layer) {
    const QString suffix = layer == SkinLayer::Fill     ? "fill"
                           : layer == SkinLayer::Border ? "border"
                                                        : "shadow";
    const int density = std::clamp(int(std::ceil(p.device()->devicePixelRatioF())), 1, 3);
    drawNineSlice(p, r, name, texture("layers/" + name + "_" + suffix, density));
}
void drawSkin(QPainter &p, const QRect &r, const QString &name, SkinParts parts) {
    if (parts.shadow)
        drawSkinLayer(p, r, name, SkinLayer::Shadow);
    if (parts.fill)
        drawSkinLayer(p, r, name, SkinLayer::Fill);
    if (parts.border)
        drawSkinLayer(p, r, name, SkinLayer::Border);
}
void drawIcon(QPainter &p, const QRectF &r, Icon icon, QColor color, bool filled) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(r.center());
    p.scale(r.width() / 24., r.height() / 24.);
    p.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    QPainterPath path;
    switch (icon) {
    case Icon::StarOutline:
    case Icon::Star: {
        for (int i = 0; i < 10; i++) {
            double a = (-90 + i * 36) * 3.141592653589793 / 180;
            double rad = i % 2 ? 4.6 : 9.5;
            QPointF v(std::cos(a) * rad, std::sin(a) * rad);
            if (i == 0)
                path.moveTo(v);
            else
                path.lineTo(v);
        }
        path.closeSubpath();
        if (filled && icon != Icon::StarOutline)
            p.setBrush(color);
        p.drawPath(path);
        break;
    }
    case Icon::Back:
    case Icon::Forward: {
        double d = icon == Icon::Back ? 1 : -1;
        p.drawLine(QPointF(-8 * d, 0), QPointF(8 * d, 0));
        path.moveTo(-1 * d, -7);
        path.lineTo(-8 * d, 0);
        path.lineTo(-1 * d, 7);
        p.drawPath(path);
        break;
    }
    case Icon::Search:
        p.drawEllipse(QRectF(-8, -8, 11, 11));
        p.drawLine(QPointF(1, 1), QPointF(7, 7));
        break;
    case Icon::Close:
        p.drawLine(QPointF(-6, -6), QPointF(6, 6));
        p.drawLine(QPointF(6, -6), QPointF(-6, 6));
        break;
    case Icon::Plus:
        p.drawLine(QPointF(-7, 0), QPointF(7, 0));
        p.drawLine(QPointF(0, -7), QPointF(0, 7));
        break;
    case Icon::Minimize:
        p.drawLine(QPointF(-7, 0), QPointF(7, 0));
        break;
    case Icon::Stop:
    case Icon::Maximize:
        p.drawRoundedRect(QRectF(-6, -6, 12, 12), 1, 1);
        break;
    case Icon::Restore:
        p.drawRect(QRectF(-7, -4, 10, 10));
        path.moveTo(-3, -7);
        path.lineTo(7, -7);
        path.lineTo(7, 3);
        p.drawPath(path);
        break;
    case Icon::Home:
        path.moveTo(-8, 0);
        path.lineTo(-8, 8);
        path.lineTo(-2, 8);
        path.lineTo(-2, 2);
        path.lineTo(2, 2);
        path.lineTo(2, 8);
        path.lineTo(8, 8);
        path.lineTo(8, 0);
        path.moveTo(-10, -1);
        path.lineTo(0, -9);
        path.lineTo(10, -1);
        p.drawPath(path);
        break;
    case Icon::Refresh:
        p.drawArc(QRectF(-8, -8, 16, 16), 35 * 16, 300 * 16);
        path.moveTo(7, -8);
        path.lineTo(7, -2);
        path.lineTo(1, -2);
        p.drawPath(path);
        break;
    case Icon::History:
        p.drawEllipse(QRectF(-9, -9, 18, 18));
        path.moveTo(0, -5);
        path.lineTo(0, 0);
        path.lineTo(4, 2);
        p.drawPath(path);
        break;
    case Icon::Menu:
        for (int y : {-6, 0, 6})
            p.drawLine(QPointF(-8, y), QPointF(8, y));
        break;
    default:
        break;
    }
    p.restore();
}
// Configure actual popup windows before native platform windows are created.
class PopupTransparency : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject *object, QEvent *event) override {
        if (event->type() == QEvent::Polish) {
            if (auto widget = qobject_cast<QWidget *>(object)) {
                if (qobject_cast<QMenu *>(widget) || widget->windowType() == Qt::ToolTip) {
                    widget->setAttribute(Qt::WA_TranslucentBackground);
                    widget->setWindowFlag(Qt::FramelessWindowHint, true);
                }
            }
        }
        return false;
    }
};
void install(QApplication &app) {
    initGranCypherResources();
    app.installEventFilter(new PopupTransparency(&app));
    app.setFont(QFont("Microsoft YaHei", 9));
    QPalette pal = app.palette();
    pal.setColor(QPalette::Window, QColor("#f6fbfe"));
    pal.setColor(QPalette::Base, Qt::white);
    pal.setColor(QPalette::Text, Ink);
    pal.setColor(QPalette::WindowText, Ink);
    pal.setColor(QPalette::ButtonText, Ink);
    pal.setColor(QPalette::Highlight, Blue);
    pal.setColor(QPalette::HighlightedText, Qt::white);
    app.setPalette(pal);
    QFile qss(":/grancypher/theme.qss");
    if (qss.open(QIODevice::ReadOnly))
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
}
Surface::Surface(SurfaceKind k, QWidget *p) : QFrame(p), kind_(k) {
    if (k == SurfaceKind::TitleBar || k == SurfaceKind::BookmarkBar ||
        k == SurfaceKind::PlainBookmarkBar)
        setContentsMargins(3, 2, 3, 2);
    else
        setContentsMargins(18, 15, 18, 15);
}
void Surface::setSkinParts(SkinParts parts) {
    parts_ = parts;
    update();
}
void Surface::setKind(SurfaceKind k) {
    kind_ = k;
    update();
}
void Surface::paintEvent(QPaintEvent *) {
    static const char *names[] = {"titlebar", "bookmarkbar", "bookmarkbar_plain",
                                  "toolbar",  "popup",       "menu",
                                  "window",   "tooltip",     "badge"};
    QPainter p(this);
    drawSkin(p, rect(), names[int(kind_)], parts_);
}
Button::Button(Icon i, QWidget *p) : QAbstractButton(p), icon_(i) {
    setAttribute(Qt::WA_Hover);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setAccessibleName("Button");
}
void Button::setSkinParts(SkinParts parts) {
    parts_ = parts;
    update();
}
void Button::setKind(ButtonKind k) {
    kind_ = k;
    updateGeometry();
    update();
}
void Button::setIconType(Icon i) {
    icon_ = i;
    update();
}
void Button::setPreviewState(State s) {
    preview_ = s;
    update();
}
QSize Button::sizeHint() const {
    return kind_ == ButtonKind::Bookmark ? QSize(180, 51) : QSize(58, 55);
}
bool Button::event(QEvent *e) {
    if (e->type() == QEvent::Enter || e->type() == QEvent::Leave || e->type() == QEvent::FocusIn ||
        e->type() == QEvent::FocusOut)
        update();
    return QAbstractButton::event(e);
}
void Button::paintEvent(QPaintEvent *) {
    State s = preview_;
    if (s == State::Automatic)
        s = !isEnabled()   ? State::Disabled
            : isDown()     ? State::Pressed
            : isChecked()  ? State::Checked
            : underMouse() ? State::Hover
                           : State::Normal;
    QString sn = stateName(s), skin = "button_" + sn;
    if (kind_ == ButtonKind::Bookmark)
        skin = "bookmark_" + (s == State::Pressed || s == State::Checked ? QString("checked")
                              : s == State::Hover                        ? QString("hover")
                                                                         : QString("normal"));
    if (kind_ == ButtonKind::Close)
        skin = "close_" + (s == State::Hover     ? QString("hover")
                           : s == State::Pressed ? QString("pressed")
                                                 : QString("normal"));
    if (kind_ == ButtonKind::NewTab)
        skin = "tab_new";
    if (width() <= 36 && height() <= 32)
        skin = "window_button";
    QPainter p(this);
    drawSkin(p, rect(), skin, parts_);
    QColor c = s == State::Disabled                         ? QColor("#bdcdda")
               : (s == State::Hover || s == State::Checked) ? Blue
                                                            : Ink;
    if (kind_ == ButtonKind::Close && (s == State::Hover || s == State::Pressed))
        c = QColor("#dc454d");
    if (icon_ == Icon::Star && s == State::Normal)
        c = QColor("#a5c4db");
    if (icon_ == Icon::Star && s == State::Pressed)
        c = QColor("#6f96b2");
    double iconSize = width() <= 36 ? 16 : 22;
    QRectF ir(width() / 2. - iconSize / 2, height() / 2. - iconSize / 2 - 1, iconSize, iconSize);
    if (kind_ == ButtonKind::Bookmark) {
        ir = QRectF(24, height() / 2. - 11, 20, 20);
        p.setPen(s == State::Disabled                         ? QColor("#bdcdda")
                 : (s == State::Hover || s == State::Checked) ? Blue
                                                              : Ink);
        p.drawText(QRect(56, 0, width() - 65, height() - 3), Qt::AlignVCenter | Qt::AlignLeft,
                   text());
    }
    if (kind_ == ButtonKind::Social) {
        QString ss = s == State::Pressed    ? "pressed"
                     : s == State::Hover    ? "hover"
                     : s == State::Disabled ? "disabled"
                                            : "normal";
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawPixmap(ir.toRect(),
                     texture("social_" + ss,
                             std::clamp(int(std::ceil(p.device()->devicePixelRatioF())), 1, 3)));
    } else
        drawIcon(p, ir, icon_, c,
                 s == State::Checked ||
                     (icon_ == Icon::Star && (s == State::Normal || s == State::Pressed)));
    if (hasFocus() && preview_ == State::Automatic) {
        p.setPen(QPen(Blue, 1, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(rect().adjusted(6, 6, -6, -8), 5, 5);
    }
}
LineEdit::LineEdit(QWidget *p) : QLineEdit(p) {
    setFrame(false);
    setAttribute(Qt::WA_Hover);
    setTextMargins(35, 3, 13, 5);
    setStyleSheet("QLineEdit { background: transparent; border: 0; color: #205b97; "
                  "selection-background-color:#69bdff; }");
}
void LineEdit::setSkinParts(SkinParts parts) {
    parts_ = parts;
    update();
}
void LineEdit::setCompact(bool compact) {
    compact_ = compact;
    setTextMargins(search_ ? (compact ? 25 : 35) : 10, 0, 10, 0);
    update();
}
void LineEdit::setSearchIconVisible(bool v) {
    search_ = v;
    setTextMargins(v ? 35 : 14, 3, 13, 5);
    update();
}
void LineEdit::setPreviewState(State s) {
    preview_ = s;
    update();
}
QSize LineEdit::sizeHint() const { return {350, 41}; }
bool LineEdit::event(QEvent *e) {
    if (e->type() == QEvent::Enter || e->type() == QEvent::Leave || e->type() == QEvent::FocusIn ||
        e->type() == QEvent::FocusOut)
        update();
    return QLineEdit::event(e);
}
void LineEdit::paintEvent(QPaintEvent *e) {
    {
        QPainter p(this);
        QString s = (preview_ == State::Checked)                 ? "editing"
                    : (preview_ == State::Hover)                 ? "hover"
                    : (preview_ == State::Pressed || hasFocus()) ? "focus"
                    : underMouse()                               ? "hover"
                                                                 : "normal";
        if (compact_) {
            p.setRenderHint(QPainter::Antialiasing);
            QLinearGradient g(0, 0, 0, height());
            g.setColorAt(0, Qt::white);
            g.setColorAt(1, QColor("#f3faff"));
            if (parts_.fill)
                p.setBrush(g);
            else
                p.setBrush(Qt::NoBrush);
            p.setPen(parts_.border ? QPen((s == "focus") ? Blue : QColor("#8db0cc"))
                                   : QPen(Qt::NoPen));
            p.drawRoundedRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5), 4, 4);
        } else
            drawSkin(p, rect(), "address_" + s, parts_);
        if (search_)
            drawIcon(p,
                     QRectF(compact_ ? 10 : 15, height() / 2. - (compact_ ? 6 : 8),
                            compact_ ? 13 : 16, compact_ ? 13 : 16),
                     Icon::Search, Ink);
    }
    QLineEdit::paintEvent(e);
}
Switch::Switch(QWidget *p) : QAbstractButton(p) {
    setCheckable(true);
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_Hover);
    setAccessibleName("Switch");
}
QSize Switch::sizeHint() const { return {36, 22}; }
bool Switch::event(QEvent *e) {
    if (e->type() == QEvent::Enter || e->type() == QEvent::Leave)
        update();
    return QAbstractButton::event(e);
}
void Switch::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled())
        p.setOpacity(.4);
    QRectF track(2, (height() - 16) / 2., width() - 4, 16);
    p.setPen(hasFocus() ? Blue : QColor("#87adc9"));
    p.setBrush(isChecked() ? QColor("#80ceff") : QColor("#deebf3"));
    p.drawRoundedRect(track, 8, 8);
    p.setBrush(Qt::white);
    double x = isChecked() ? track.right() - 14 : track.left() + 1;
    p.drawEllipse(QRectF(x, track.top() + 1, 14, 14));
}
TabBar::TabBar(QWidget *p) : QTabBar(p) {
    setMouseTracking(true);
    setDrawBase(false);
    setExpanding(false);
    setTabsClosable(true);
    setUsesScrollButtons(true);
}
QSize TabBar::tabSizeHint(int) const { return {180, 40}; }
void TabBar::paintEvent(QPaintEvent *) {
    QPainter p(this);
    for (int i = 0; i < count(); ++i) {
        QRect r = tabRect(i);
        QString s = i == currentIndex()                         ? "checked"
                    : r.contains(mapFromGlobal(QCursor::pos())) ? "hover"
                                                                : "normal";
        drawSkin(p, r, "tab_" + s);
        p.setPen(isTabEnabled(i) ? Ink : QColor("#bdcdda"));
        p.drawText(r.adjusted(25, 0, -28, -3), Qt::AlignVCenter | Qt::AlignLeft,
                   p.fontMetrics().elidedText(tabText(i), Qt::ElideRight, r.width() - 55));
    }
}
class TitleBar : public Surface {
  public:
    TitleBar(QWidget *p) : Surface(SurfaceKind::TitleBar, p) {}

  protected:
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton && window()->windowHandle())
            window()->windowHandle()->startSystemMove();
    }
    void mouseDoubleClickEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) {
            if (window()->isMaximized())
                window()->showNormal();
            else
                window()->showMaximized();
        }
    }
};
Window::Window(QWidget *parent) : QWidget(parent) {
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setMinimumSize(420, 300);
    setMouseTracking(true);
    auto outer = new QVBoxLayout(this);
    outer->setContentsMargins(6, 5, 6, 6);
    outer->setSpacing(0);
    auto title = new TitleBar(this);
    title->setFixedHeight(38);
    auto row = new QHBoxLayout(title);
    row->setContentsMargins(18, 0, 5, 0);
    auto label = new QLabel(this);
    label->setText(windowTitle());
    connect(this, &QWidget::windowTitleChanged, label, &QLabel::setText);
    row->addWidget(label);
    row->addStretch();
    for (auto i : {Icon::Minimize, Icon::Maximize, Icon::Close}) {
        auto b = new Button(i, title);
        b->setFixedSize(31, 29);
        if (i == Icon::Close)
            b->setKind(ButtonKind::Close);
        row->addWidget(b);
        connect(b, &QAbstractButton::clicked, this, [this, i] {
            if (i == Icon::Minimize)
                showMinimized();
            else if (i == Icon::Close)
                close();
            else if (isMaximized())
                showNormal();
            else
                showMaximized();
        });
    }
    outer->addWidget(title);
    auto frame = new Surface(SurfaceKind::Popup, this);
    auto inner = new QVBoxLayout(frame);
    inner->setContentsMargins(10, 10, 10, 10);
    content_ = new QWidget(frame);
    new QVBoxLayout(content_);
    inner->addWidget(content_);
    outer->addWidget(frame, 1);
}
static Qt::Edges windowEdges(const QWidget *w, QPoint pos) {
    Qt::Edges e;
    if (pos.x() < 7)
        e |= Qt::LeftEdge;
    if (pos.x() >= w->width() - 7)
        e |= Qt::RightEdge;
    if (pos.y() < 5)
        e |= Qt::TopEdge;
    if (pos.y() >= w->height() - 7)
        e |= Qt::BottomEdge;
    return e;
}
void Window::mousePressEvent(QMouseEvent *e) {
    auto edges = windowEdges(this, e->position().toPoint());
    if (e->button() == Qt::LeftButton && edges && !isMaximized() && windowHandle())
        windowHandle()->startSystemResize(edges);
    else
        QWidget::mousePressEvent(e);
}
void Window::mouseMoveEvent(QMouseEvent *e) {
    auto edges = windowEdges(this, e->position().toPoint());
    bool h = edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge),
         v = edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge);
    setCursor(h && v ? ((edges.testFlag(Qt::LeftEdge) == edges.testFlag(Qt::TopEdge))
                            ? Qt::SizeFDiagCursor
                            : Qt::SizeBDiagCursor)
              : h    ? Qt::SizeHorCursor
              : v    ? Qt::SizeVerCursor
                     : Qt::ArrowCursor);
    QWidget::mouseMoveEvent(e);
}
QWidget *Window::contentWidget() const { return content_; }
} // namespace GranCypher
