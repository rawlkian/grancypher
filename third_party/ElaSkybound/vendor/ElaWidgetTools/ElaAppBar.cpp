#include "ElaAppBar.h"

#include <cmath>

#include <QApplication>
#include <QDebug>

#include "ElaText.h"
#include "ElaToolButton.h"
#include "ElaWinShadowHelper.h"

#ifndef Q_OS_WIN
#include <QDateTime>
#include <QWindow>
#endif
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QFontMetricsF>
#include <QTextLayout>
#include <QGlyphRun>
#include <QRawFont>
#include <QFontDatabase>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QScreen>
#include <QTimer>
#include <QVariant>
#include <QVBoxLayout>

#include "ElaEventBus.h"
#include "ElaFluentIcon.h"
#include "ElaIconButton.h"
#include "ElaTheme.h"
#include "ElaSkyboundPaint.h"
#include "ElaWidgetToolsDef.h"
#include "private/ElaAppBarPrivate.h"
ELA_PROPERTY_Q_CPP(ElaAppBar, bool, IsStayTop)
ELA_PROPERTY_Q_CPP(ElaAppBar, bool, IsDefaultClosed)
ELA_PROPERTY_Q_CPP(ElaAppBar, bool, IsOnlyAllowMinAndClose)

namespace
{
QColor CaptionTextColor()
{
    // Neutral blue-grey harmonizes with the shell without inheriting its accent.
    return eTheme->getThemeMode() == ElaThemeType::Dark
        ? QColor(211, 220, 225) : QColor(52, 73, 84);
}
// A mouse-transparent overlay keeps the title centered on the complete window,
// independently of the caption controls. Text elides symmetrically around it.
class ShellTitleText : public ElaText
{
public:
    explicit ShellTitleText(QWidget* parent) : ElaText(parent)
    {
        setObjectName("GrancypherCenteredTitle");
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setFocusPolicy(Qt::NoFocus);
        parent->installEventFilter(this);
        setGeometry(parent->rect());
    }
protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (watched == parentWidget() && (event->type() == QEvent::Resize ||
            event->type() == QEvent::Show || event->type() == QEvent::LayoutRequest))
        {
            setGeometry(parentWidget()->rect());
            raise();
            update();
        }
        return ElaText::eventFilter(watched, event);
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::TextAntialiasing);
        painter.setFont(font());
        painter.setPen(CaptionTextColor());
        const qreal center = width() / 2.0;
        qreal margin = 8;
        for (auto* widget : parentWidget()->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly))
        {
            if (widget == this || !widget->isVisible() || widget->width() == 0) continue;
            const QRect geometry = widget->geometry();
            const qreal occupied = geometry.center().x() < center
                ? geometry.right() + 6.0 : width() - geometry.left() + 6.0;
            margin = qMax(margin, occupied);
        }
        const qreal available = qMax(0.0, width() - 2 * margin);
        const QFontMetricsF metrics(font());
        const QString left = QString::fromUtf8("✦ ");
        const QString right = QString::fromUtf8(" ✦");
        const qreal decoration = metrics.horizontalAdvance(left + right);
        if (available < decoration) return;
        const QString label = left + metrics.elidedText(text(), Qt::ElideRight, available - decoration) + right;
        // Resolve actual fallback glyphs before centering. Font-level metrics
        // misplace the ornaments/CJK relative to the Latin serif font.
        QTextLayout shaped(label, font());
        shaped.beginLayout();
        auto line = shaped.createLine();
        line.setLineWidth(width());
        shaped.endLayout();
        QRectF ink;
        QRectF bodyInk;
        const qreal baseline = line.y() + line.ascent();
        for (const auto& run : shaped.glyphRuns())
        {
            const auto glyphs = run.glyphIndexes();
            const auto positions = run.positions();
            const QRawFont raw = run.rawFont();
            for (int i = 0; i < glyphs.size(); ++i)
            {
                QRectF bounds = raw.pathForGlyph(glyphs[i]).boundingRect();
                if (bounds.isEmpty()) continue;
                bounds.translate(positions[i]);
                ink = ink.united(bounds);
                // 下伸部（p、y）视觉分量很轻，按完整墨迹框居中会把字母主体
                // 顶到标题栏中线以上；垂直居中只看基线以上的字面框。
                if (bounds.top() < baseline)
                {
                    bounds.setBottom(qMin(bounds.bottom(), baseline));
                    bodyInk = bodyInk.united(bounds);
                }
            }
        }
        if (!ink.isEmpty())
            shaped.draw(&painter, QPointF(center - ink.center().x(),
                height() / 2.0 - bodyInk.center().y()));
    }
};

}

ElaAppBar::ElaAppBar(QWidget* parent)
    : QWidget{parent}, d_ptr(new ElaAppBarPrivate())
{
    Q_D(ElaAppBar);
    d->_buttonFlags = ElaAppBarType::RouteBackButtonHint | ElaAppBarType::RouteForwardButtonHint | ElaAppBarType::StayTopButtonHint | ElaAppBarType::ThemeChangeButtonHint | ElaAppBarType::MinimizeButtonHint | ElaAppBarType::MaximizeButtonHint | ElaAppBarType::CloseButtonHint;
    window()->setAttribute(Qt::WA_Mapped);
    d->_pAppBarHeight = 45;
    d->_pRibbonHeight = 0;
    setFixedHeight(d->_pAppBarHeight);
    window()->setContentsMargins(0, this->height(), 0, 0);
    d->q_ptr = this;
    d->_pIsStayTop = false;
    d->_pIsFixedSize = false;
    d->_pIsDefaultClosed = true;
    d->_pIsOnlyAllowMinAndClose = false;
    d->_pCustomMenu = nullptr;
    window()->installEventFilter(this);
#ifdef Q_OS_WIN
    if (!eWinHelper->getIsWinVersionGreater10())
    {
        d->_win7Margins = 8;
    }
#if (QT_VERSION >= QT_VERSION_CHECK(6, 5, 3) && QT_VERSION <= QT_VERSION_CHECK(6, 6, 1))
    window()->setWindowFlags((window()->windowFlags()) | Qt::WindowMinimizeButtonHint | Qt::FramelessWindowHint);
#endif
#else
    window()->setWindowFlags(Qt::Window | Qt::WindowTitleHint | Qt::FramelessWindowHint | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint | Qt::WindowSystemMenuHint | Qt::WindowFullscreenButtonHint | Qt::WindowSystemMenuHint);
#endif
    setMouseTracking(true);
    setObjectName("ElaAppBar");
    setStyleSheet("#ElaAppBar{background-color:transparent;}");
    d->_routeBackButton = new ElaToolButton(this);
    d->_routeBackButton->setBorderRadius(0);
    d->_routeBackButton->setElaIcon(ElaIconType::ArrowLeft);
    d->_routeBackButton->setFixedSize(35, 30);
    d->_routeBackButton->setEnabled(false);
    // 路由跳转
    connect(d->_routeBackButton, &ElaIconButton::clicked, this, &ElaAppBar::routeBackButtonClicked);

    d->_routeForwardButton = new ElaToolButton(this);
    d->_routeForwardButton->setBorderRadius(0);
    d->_routeForwardButton->setElaIcon(ElaIconType::ArrowRight);
    d->_routeForwardButton->setFixedSize(35, 30);
    d->_routeForwardButton->setEnabled(false);
    connect(d->_routeForwardButton, &ElaToolButton::clicked, this, &ElaAppBar::routeForwardButtonClicked);

    // 导航栏展开按钮
    d->_navigationButton = new ElaToolButton(this);
    d->_navigationButton->setBorderRadius(0);
    d->_navigationButton->setElaIcon(ElaIconType::Bars);
    d->_navigationButton->setFixedSize(40, 30);
    d->_navigationButton->setObjectName("NavigationButton");
    d->_navigationButton->setVisible(false);
    // 展开导航栏
    connect(d->_navigationButton, &ElaToolButton::clicked, this, &ElaAppBar::navigationButtonClicked);

    // 设置置顶
    d->_stayTopButton = new ElaToolButton(this);
    d->_stayTopButton->setBorderRadius(0);
    d->_stayTopButton->setElaIcon(ElaIconType::Thumbtack);
    d->_stayTopButton->setIconSize(QSize(14, 14));
    d->_stayTopButton->setFixedSize(40, 30);
    connect(d->_stayTopButton, &ElaToolButton::clicked, this, [=]() {
        this->setIsStayTop(!this->getIsStayTop());
    });
    connect(this, &ElaAppBar::pIsStayTopChanged, d, &ElaAppBarPrivate::onStayTopButtonClicked);

    // Keep native window icons for taskbar/Alt+Tab, but never draw one in the title bar.
    d->_iconLabel = new QLabel(this);
    d->_iconLabel->hide();
    d->_iconLabelLayout = d->_createVLayout(d->_iconLabel);
    d->_titleLabel = new ShellTitleText(this);
    d->_titleLabel->setIsWrapAnywhere(false);
    QFont titleFont;
    titleFont.setFamilies({QStringLiteral("Baskerville Old Face"),
        QStringLiteral("Palatino Linotype"), QStringLiteral("Georgia"),
        QStringLiteral("Noto Serif CJK SC"), QStringLiteral("Source Han Serif SC"),
        QStringLiteral("STSong"), QStringLiteral("SimSun"), QStringLiteral("Segoe UI Symbol")});
    titleFont.setStyleHint(QFont::Serif);
    titleFont.setPixelSize(14);
    titleFont.setWeight(QFont::Bold);
    titleFont.setLetterSpacing(QFont::AbsoluteSpacing, 0.3);
    d->_titleLabel->setFont(titleFont);
    d->_titleLabelLayout = new QVBoxLayout(); // The centered title is outside the control layout.
    d->_titleLabelLayout->setContentsMargins(0, 0, 0, 0);
    d->_titleLabel->setText(parent->windowTitle());
    d->_titleLabel->setVisible(!parent->windowTitle().isEmpty());
    connect(parent, &QWidget::windowTitleChanged, this, [=](const QString& title) {
        d->_titleLabel->setText(title);
        d->_titleLabel->setVisible(!title.isEmpty());
        d->_titleLabel->update();
    });

    // 主题变更
    d->_themeChangeButton = new ElaToolButton(this);
    d->_themeChangeButton->setBorderRadius(0);
    d->_themeChangeButton->setElaIcon(ElaIconType::MoonStars);
    d->_themeChangeButton->setFixedSize(40, 30);
    connect(d->_themeChangeButton, &ElaToolButton::clicked, this, &ElaAppBar::themeChangeButtonClicked);
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_onThemeModeChange(themeMode);
        refreshGrancypherAccent();
    });

    d->_minButton = new ElaIconButton(ElaIconType::Dash, 10, 28, 22, this);
    connect(d->_minButton, &ElaIconButton::clicked, d, &ElaAppBarPrivate::onMinButtonClicked);
    d->_maxButton = new ElaIconButton(ElaIconType::Square, 10, 28, 22, this);
    connect(d->_maxButton, &ElaIconButton::clicked, d, &ElaAppBarPrivate::onMaxButtonClicked);
    d->_closeButton = new ElaIconButton(ElaIconType::Xmark, 10, 28, 22, this);
    // Grancypher：关闭图标换成 Fluent 的 ChromeClose，和最小化/最大化同一套。
    d->_closeButton->setFluentGlyph(ElaFluentIcon::GlyphFor(ElaIconType::Xmark));
    d->_closeButton->setLightHoverColor(QColor(204, 60, 74, 26));
    d->_closeButton->setDarkHoverColor(QColor(244, 120, 132, 40));
    d->_closeButton->setLightHoverIconColor(QColor(176, 38, 53));
    d->_closeButton->setDarkHoverIconColor(QColor(255, 158, 168));
    connect(d->_closeButton, &ElaIconButton::clicked, d, &ElaAppBarPrivate::onCloseButtonClicked);

    d->_minButton->setObjectName("SkyboundMinimize");
    d->_maxButton->setObjectName("SkyboundMaximize");
    d->_closeButton->setObjectName("SkyboundClose");
    d->_minButton->setAccessibleName(tr("Minimize"));
    d->_maxButton->setAccessibleName(tr("Maximize or restore"));
    d->_closeButton->setAccessibleName(tr("Close"));
    // Compact, aligned controls. Leave a visual gap after the pin action.
    //
    // Grancypher: 上游这套尺寸（38x32）是按 45 高的标题栏定的。这里的标题栏
    // 压到 30 高（旧版 Grancypher 是 26），按钮必须同步缩小，否则会被布局
    // 垂直居中后顶出标题栏上下边。
    d->_stayTopButton->setFixedSize(26, 24);
    d->_minButton->setFixedSize(28, 22);
    d->_maxButton->setFixedSize(28, 22);
    d->_closeButton->setFixedSize(28, 22);
    d->_minButton->setBorderRadius(4);
    d->_maxButton->setBorderRadius(4);
    d->_closeButton->setBorderRadius(4);
    d->_mainLayout = new QHBoxLayout(this);
    d->_mainLayout->setContentsMargins(0, 0, 2, 0);
    d->_mainLayout->setSpacing(0);
    QHBoxLayout* leftLayout = new QHBoxLayout();
    leftLayout->setSpacing(0);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setAlignment(Qt::AlignLeft);
    leftLayout->addLayout(d->_createVLayout(d->_routeBackButton));
    leftLayout->addLayout(d->_createVLayout(d->_routeForwardButton));
    leftLayout->addLayout(d->_createVLayout(d->_navigationButton));
    leftLayout->addLayout(d->_iconLabelLayout);
    leftLayout->addLayout(d->_titleLabelLayout);
    d->_mainLayout->addLayout(leftLayout);

    auto leftAreaWidget = new QWidget(this);
    leftAreaWidget->setVisible(false);
    auto middleAreaWidget = new QWidget(this);
    middleAreaWidget->setVisible(false);
    auto rightAreaWidget = new QWidget(this);
    rightAreaWidget->setVisible(false);
    d->_customAreaWidgetList[0] = leftAreaWidget;
    d->_customAreaWidgetList[1] = middleAreaWidget;
    d->_customAreaWidgetList[2] = rightAreaWidget;
    d->_mainLayout->addWidget(leftAreaWidget);
    d->_mainLayout->addStretch();
    d->_mainLayout->addWidget(middleAreaWidget);
    d->_mainLayout->addStretch();
    d->_mainLayout->addWidget(rightAreaWidget);

    QHBoxLayout* rightLayout = new QHBoxLayout();
    rightLayout->setSpacing(0);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setAlignment(Qt::AlignRight);
    rightLayout->addLayout(d->_createVLayout(d->_stayTopButton));
    rightLayout->addLayout(d->_createVLayout(d->_themeChangeButton));
    rightLayout->addSpacing(6);
    rightLayout->addLayout(d->_createVLayout(d->_minButton));
    rightLayout->addSpacing(1);
    rightLayout->addLayout(d->_createVLayout(d->_maxButton));
    rightLayout->addSpacing(1);
    rightLayout->addLayout(d->_createVLayout(d->_closeButton));
    d->_mainLayout->addLayout(rightLayout);

    d->_clientWidgetList.append(d->_routeBackButton);
    d->_clientWidgetList.append(d->_routeForwardButton);
    d->_clientWidgetList.append(d->_navigationButton);
    d->_clientWidgetList.append(d->_stayTopButton);
    d->_clientWidgetList.append(d->_themeChangeButton);
    d->_clientWidgetList.append(d->_minButton);
    d->_clientWidgetList.append(d->_maxButton);
    d->_clientWidgetList.append(d->_closeButton);

#ifdef Q_OS_WIN
    for (int i = 0; i < qApp->screens().count(); i++)
    {
        connect(qApp->screens().at(i), &QScreen::logicalDotsPerInchChanged, this, [=] {
            if (d->_pIsFixedSize)
            {
                HWND hwnd = (HWND)(d->_currentWinID);
                SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOMOVE | SWP_FRAMECHANGED);
            }
        });
    }
    //主屏幕变更处理
    connect(qApp, &QApplication::primaryScreenChanged, this, [=]() {
        HWND hwnd = (HWND)(d->_currentWinID);
        ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
        ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    });
    d->_lastScreen = qApp->screenAt(window()->geometry().center());
#endif

    d->_themeMode = eTheme->getThemeMode();
    connect(eTheme, &ElaTheme::themeModeChanged, this, [=](ElaThemeType::ThemeMode themeMode) {
        d->_themeMode = themeMode;
        update();
    });
    refreshGrancypherAccent();
}

ElaAppBar::~ElaAppBar()
{
}

void ElaAppBar::refreshGrancypherAccent()
{
    Q_D(ElaAppBar);
    if (d->_iconLabel == nullptr || d->_titleLabel == nullptr)
    {
        return;
    }
    // Caption color depends only on light/dark mode, never the accent palette.
    d->_titleLabel->setProperty("GrancypherTextColor", QVariant());
    QPalette palette = d->_titleLabel->palette();
    const QColor title = CaptionTextColor();
    palette.setColor(QPalette::WindowText, title);
    palette.setColor(QPalette::Text, title);
    d->_titleLabel->setPalette(palette);
    d->_titleLabel->update();
}

void ElaAppBar::setAppBarHeight(int height)
{
    Q_D(ElaAppBar);
    d->_pAppBarHeight = height;
    setFixedHeight(d->_pAppBarHeight);
    window()->setContentsMargins(0, d->_pAppBarHeight + d->_pRibbonHeight, 0, 0);
    Q_EMIT pAppBarHeightChanged();
}

int ElaAppBar::getAppBarHeight() const
{
    Q_D(const ElaAppBar);
    return d->_pAppBarHeight;
}

void ElaAppBar::setRibbonHeight(int height)
{
    Q_D(ElaAppBar);
    d->_pRibbonHeight = height;
    window()->setContentsMargins(0, d->_pAppBarHeight + d->_pRibbonHeight, 0, 0);
    Q_EMIT pAppBarHeightChanged();
}

int ElaAppBar::getRibbonHeight() const
{
    Q_D(const ElaAppBar);
    return d->_pRibbonHeight;
}

void ElaAppBar::setCustomWidget(ElaAppBarType::CustomArea customArea, QWidget* widget, QObject* hitTestObject, const QString& hitTestFunctionName)
{
    Q_D(ElaAppBar);
    if (!widget || widget == this)
    {
        return;
    }
    widget->setMinimumHeight(0);
    widget->setMaximumHeight(height());
    widget->setParent(this);
    int customAreaIndex = static_cast<int>(customArea);
    d->_mainLayout->removeWidget(d->_customAreaWidgetList[customAreaIndex]);
    d->_mainLayout->insertWidget(2 * customAreaIndex + 1, widget);
    d->_customAreaWidgetList[customAreaIndex] = widget;
    d->_customAreaHitTestObjectList[customAreaIndex] = hitTestObject;
    d->_customAreaHitTestFunctionNameList[customAreaIndex] = hitTestFunctionName;
    Q_EMIT customWidgetChanged();
}

QWidget* ElaAppBar::getCustomWidget(ElaAppBarType::CustomArea customArea) const
{
    Q_D(const ElaAppBar);
    int customAreaIndex = (int)customArea - 1;
    return d->_customAreaWidgetList[customAreaIndex];
}

void ElaAppBar::setCustomMenu(QMenu* customMenu)
{
    Q_D(ElaAppBar);
    d->_pCustomMenu = customMenu;
    Q_EMIT customMenuChanged();
}

QMenu* ElaAppBar::getCustomMenu() const
{
    Q_D(const ElaAppBar);
    return d->_pCustomMenu;
}

void ElaAppBar::setIsFixedSize(bool isFixedSize)
{
    Q_D(ElaAppBar);
    d->_pIsFixedSize = isFixedSize;
#ifdef Q_OS_WIN
    HWND hwnd = (HWND)d->_currentWinID;
    DWORD style = ::GetWindowLongPtr(hwnd, GWL_STYLE);
    if (d->_pIsFixedSize)
    {
        //切换DPI处理
        style &= ~WS_THICKFRAME;
        ::SetWindowLongPtr(hwnd, GWL_STYLE, style);
    }
    else
    {
        ::SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_MAXIMIZEBOX | WS_THICKFRAME);
    }
#else
    bool isVisible = window()->isVisible();
    window()->setWindowFlags((window()->windowFlags()) | Qt::FramelessWindowHint | Qt::WindowMinimizeButtonHint | Qt::WindowCloseButtonHint);
    if (!isFixedSize)
    {
        window()->setWindowFlag(Qt::WindowMaximizeButtonHint);
    }
    if (isVisible)
    {
        window()->show();
    }
#endif
    Q_EMIT pIsFixedSizeChanged();
}

bool ElaAppBar::getIsFixedSize() const
{
    Q_D(const ElaAppBar);
    return d->_pIsFixedSize;
}

void ElaAppBar::setWindowButtonFlag(ElaAppBarType::ButtonType buttonFlag, bool isEnable)
{
    Q_D(ElaAppBar);
    if (isEnable)
    {
        setWindowButtonFlags(d->_buttonFlags | buttonFlag);
    }
    else
    {
        setWindowButtonFlags(d->_buttonFlags & ~buttonFlag);
    }
}

void ElaAppBar::setWindowButtonFlags(ElaAppBarType::ButtonFlags buttonFlags)
{
    Q_D(ElaAppBar);
    d->_buttonFlags = buttonFlags;
    if (d->_buttonFlags.testFlag(ElaAppBarType::NoneButtonHint))
    {
        d->_routeBackButton->setVisible(false);
        d->_routeForwardButton->setVisible(false);
        d->_navigationButton->setVisible(false);
        d->_stayTopButton->setVisible(false);
        d->_themeChangeButton->setVisible(false);
        d->_minButton->setVisible(false);
        d->_maxButton->setVisible(false);
        d->_closeButton->setVisible(false);
    }
    else
    {
        d->_routeBackButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::RouteBackButtonHint));
        d->_routeForwardButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::RouteForwardButtonHint));
        d->_navigationButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::NavigationButtonHint));
        d->_stayTopButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::StayTopButtonHint));
        d->_themeChangeButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::ThemeChangeButtonHint));
        d->_minButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::MinimizeButtonHint));
        d->_maxButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::MaximizeButtonHint));
        d->_closeButton->setVisible(d->_buttonFlags.testFlag(ElaAppBarType::CloseButtonHint));
    }
}

ElaAppBarType::ButtonFlags ElaAppBar::getWindowButtonFlags() const
{
    return d_ptr->_buttonFlags;
}

void ElaAppBar::setRouteBackButtonEnable(bool isEnable)
{
    Q_D(ElaAppBar);
    d->_routeBackButton->setEnabled(isEnable);
}

void ElaAppBar::setRouteForwardButtonEnable(bool isEnable)
{
    Q_D(ElaAppBar);
    d->_routeForwardButton->setEnabled(isEnable);
}

#ifdef Q_OS_WIN
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
int ElaAppBar::takeOverNativeEvent(const QByteArray& eventType, void* message, qintptr* result)
#else
int ElaAppBar::takeOverNativeEvent(const QByteArray& eventType, void* message, long* result)
#endif
{
    Q_D(ElaAppBar);
    if ((eventType != "windows_generic_MSG") || !message)
    {
        return 0;
    }
    const auto msg = static_cast<const MSG*>(message);
    const HWND hwnd = msg->hwnd;
    if (!hwnd || !msg)
    {
        return 0;
    }
    d->_currentWinID = (qint64)hwnd;
    const UINT uMsg = msg->message;
    const WPARAM wParam = msg->wParam;
    const LPARAM lParam = msg->lParam;
    switch (uMsg)
    {
    case WM_WINDOWPOSCHANGING:
    {
        WINDOWPOS* wp = reinterpret_cast<WINDOWPOS*>(lParam);
        if (wp != nullptr && (wp->flags & SWP_NOSIZE) == 0)
        {
            wp->flags |= SWP_NOCOPYBITS;
            *result = ::DefWindowProcW(hwnd, uMsg, wParam, lParam);
            return 1;
        }
        return 0;
    }
    case WM_NCPAINT:
    {
        if (!eWinHelper->getIsCompositionEnabled())
        {
            *result = FALSE;
            return 1;
        }
        else
        {
            return -1;
        }
    }
    case WM_NCACTIVATE:
    {
        if (eWinHelper->getIsCompositionEnabled())
        {
            *result = ::DefWindowProcW(hwnd, WM_NCACTIVATE, wParam, -1);
        }
        else
        {
            *result = TRUE;
        }
        return 1;
    }
    case WM_SIZE:
    {
        if (wParam == SIZE_RESTORED)
        {
            d->_changeMaxButtonAwesome(false);
        }
        else if (wParam == SIZE_MAXIMIZED)
        {
            d->_changeMaxButtonAwesome(true);
        }
        return 0;
    }
#if QT_VERSION <= QT_VERSION_CHECK(6, 0, 0)
    case WM_SHOWWINDOW:
    {
        if (wParam == FALSE)
        {
            return 0;
        }
        RECT windowRect{};
        ::GetWindowRect(hwnd, &windowRect);
        int windowWidth = windowRect.right - windowRect.left;
        int windowHeight = windowRect.bottom - windowRect.top;
        static UINT swpFlags = SWP_NOMOVE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED | SWP_NOACTIVATE;
        ::SetWindowPos(hwnd, nullptr, 0, 0, windowWidth + 1, windowHeight, swpFlags);
        ::SetWindowPos(hwnd, nullptr, 0, 0, windowWidth, windowHeight, swpFlags);
        return -1;
    }
#endif
    case WM_NCCALCSIZE:
    {
        // Grancypher keeps WS_CAPTION/WS_THICKFRAME for Qt's alpha BitBlt
        // path, but draws the entire frame itself. Calling DefWindowProc here
        // would leave native resize strips along the sides and bottom.
        if (window()->property("GrancypherCustomFrame").toBool())
        {
            if (wParam && ::IsZoomed(hwnd))
            {
                MONITORINFO monitor{sizeof(MONITORINFO)};
                if (::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor))
                    reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0] = monitor.rcWork;
            }
            *result = 0;
            return 1;
        }
        if (wParam == FALSE)
        {
            return 0;
        }
#if (QT_VERSION >= QT_VERSION_CHECK(6, 5, 3) && QT_VERSION <= QT_VERSION_CHECK(6, 6, 1))
        if (::IsZoomed(hwnd))
        {
            this->move(7, 7);
            window()->setContentsMargins(8, 8 + height() + d->_pRibbonHeight, 8, 8);
        }
        else
        {
            this->move(0, 0);
            window()->setContentsMargins(0, height() + d->_pRibbonHeight, 0, 0);
        }
        *result = 0;
        return 1;
#else
        RECT* clientRect = &((NCCALCSIZE_PARAMS*)(lParam))->rgrc[0];
        if (eWinHelper->getIsWinVersionGreater10())
        {
            const LONG originTop = clientRect->top;
            const LRESULT hitTestResult = ::DefWindowProcW(hwnd, WM_NCCALCSIZE, wParam, lParam);
            if ((hitTestResult != HTERROR) && (hitTestResult != HTNOWHERE))
            {
                *result = static_cast<long>(hitTestResult);
                return 1;
            }
            clientRect->top = originTop;
        }
        if (::IsZoomed(hwnd))
        {
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
            auto geometry = window()->screen()->geometry();
#else
            QScreen* screen = qApp->screenAt(window()->geometry().center());
            QRect geometry;
            if (!screen)
            {
                screen = qApp->screenAt(QCursor::pos());
            }
            geometry = screen->geometry();
#endif
            clientRect->top = geometry.top();
            if (!eWinHelper->getIsWinVersionGreater10())
            {
                quint32 borderThickness = eWinHelper->getResizeBorderThickness(hwnd);
                clientRect->left = geometry.left();
                clientRect->bottom -= borderThickness;
                clientRect->right -= borderThickness;
            }
        }
        *result = WVR_REDRAW;
        return 1;
#endif
    }
    case WM_MOVE:
    {
        QScreen* currentScreen = qApp->screenAt(window()->geometry().center());
        if (currentScreen && currentScreen != d->_lastScreen)
        {
            if (d->_lastScreen)
            {
                ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOMOVE | SWP_NOSIZE | SWP_FRAMECHANGED);
                ::RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
            }
            d->_lastScreen = currentScreen;
        }
        break;
    }
    case WM_NCHITTEST:
    {
        if (d->_containsCursorToItem(d->_maxButton))
        {
            if (*result == HTNOWHERE)
            {
                if (!d->_isHoverMaxButton)
                {
                    d->_isHoverMaxButton = true;
                    d->_maxButton->setIsSelected(true);
                    d->_maxButton->update();
                }
                *result = HTZOOM;
            }
            return 1;
        }
        else
        {
            if (d->_isHoverMaxButton)
            {
                d->_isHoverMaxButton = false;
                d->_maxButton->setIsSelected(false);
                d->_maxButton->update();
            }
        }
        POINT nativeLocalPos{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        ::ScreenToClient(hwnd, &nativeLocalPos);
        RECT clientRect{0, 0, 0, 0};
        ::GetClientRect(hwnd, &clientRect);
        auto clientWidth = clientRect.right - clientRect.left;
        auto clientHeight = clientRect.bottom - clientRect.top;
        const bool customFrame = window()->property("GrancypherCustomFrame").toBool();
        const int resizeMargin = customFrame ? eWinHelper->getResizeBorderThickness(hwnd) : d->_win7Margins;
        int leftMargin = resizeMargin;
        int rightMargin = resizeMargin;
        const int sidebarEdge = window()->property("GrancypherSidebarResizeEdge").toInt();
        if (sidebarEdge != 0 && !::IsZoomed(hwnd))
        {
            const int dpi = eWinHelper->getDpiForWindow(hwnd);
            if (nativeLocalPos.y >= ::MulDiv(height(), dpi, 96))
            {
                // Widen the invisible grip beside the toolbar without moving its buttons.
                const int sidebarMargin = qMax(resizeMargin, ::MulDiv(14, dpi, 96));
                (sidebarEdge < 0 ? leftMargin : rightMargin) = sidebarMargin;
            }
        }
        bool left = nativeLocalPos.x < leftMargin;
        bool right = nativeLocalPos.x >= clientWidth - rightMargin;
        bool top = nativeLocalPos.y < (customFrame ? resizeMargin : d->_margins);
        bool bottom = nativeLocalPos.y >= clientHeight - resizeMargin;
        *result = HTNOWHERE;
        if (!d->_pIsOnlyAllowMinAndClose && !d->_pIsFixedSize && !window()->isFullScreen() && !window()->isMaximized())
        {
            if (left && top)
            {
                *result = HTTOPLEFT;
            }
            else if (left && bottom)
            {
                *result = HTBOTTOMLEFT;
            }
            else if (right && top)
            {
                *result = HTTOPRIGHT;
            }
            else if (right && bottom)
            {
                *result = HTBOTTOMRIGHT;
            }
            else if (left)
            {
                *result = HTLEFT;
            }
            else if (right)
            {
                *result = HTRIGHT;
            }
            else if (top)
            {
                *result = HTTOP;
            }
            else if (bottom)
            {
                *result = HTBOTTOM;
            }
        }
        if (0 != *result)
        {
            return 1;
        }
        if (d->_containsCursorToItem(this) && !window()->isFullScreen())
        {
            *result = HTCAPTION;
            return 1;
        }
        *result = HTCLIENT;
        return 1;
    }
    case WM_GETMINMAXINFO:
    {
        MINMAXINFO* minmaxInfo = reinterpret_cast<MINMAXINFO*>(lParam);
        RECT rect;
        SystemParametersInfo(SPI_GETWORKAREA, 0, &rect, 0);
        d->_lastMinTrackWidth = d->_calculateMinimumWidth();
        minmaxInfo->ptMinTrackSize.x = d->_lastMinTrackWidth * qApp->devicePixelRatio();
        minmaxInfo->ptMinTrackSize.y = parentWidget()->minimumHeight() * qApp->devicePixelRatio();
        minmaxInfo->ptMaxPosition.x = rect.left;
        minmaxInfo->ptMaxPosition.y = rect.top;
        return 1;
    }
    case WM_LBUTTONDBLCLK:
    {
        QVariantMap postData;
        postData.insert("WMClickType", ElaAppBarType::WMLBUTTONDBLCLK);
        ElaEventBus::getInstance()->post("WMWindowClicked", postData);
        return 0;
    }
    case WM_LBUTTONDOWN:
    {
        QVariantMap postData;
        postData.insert("WMClickType", ElaAppBarType::WMLBUTTONDOWN);
        ElaEventBus::getInstance()->post("WMWindowClicked", postData);
        return 0;
    }
    case WM_LBUTTONUP:
    {
        QVariantMap postData;
        postData.insert("WMClickType", ElaAppBarType::WMLBUTTONUP);
        ElaEventBus::getInstance()->post("WMWindowClicked", postData);
        return 0;
    }
    case WM_NCLBUTTONDOWN:
    {
        QVariantMap postData;
        postData.insert("WMClickType", ElaAppBarType::WMNCLBUTTONDOWN);
        ElaEventBus::getInstance()->post("WMWindowClicked", postData);
        if (d->_containsCursorToItem(d->_maxButton) || d->_pIsOnlyAllowMinAndClose)
        {
            return 1;
        }
        break;
    }
    case WM_NCLBUTTONUP:
    {
        QVariantMap postData;
        postData.insert("WMClickType", ElaAppBarType::WMNCLBUTTONDOWN);
        ElaEventBus::getInstance()->post("WMWindowClicked", postData);
        if (d->_containsCursorToItem(d->_maxButton) && !d->_pIsOnlyAllowMinAndClose)
        {
            d->onMaxButtonClicked();
            return 1;
        }
        break;
    }
    case WM_NCLBUTTONDBLCLK:
    {
        if (!d->_pIsOnlyAllowMinAndClose && !d->_pIsFixedSize)
        {
            return 0;
        }
        return 1;
    }
    case WM_NCRBUTTONDOWN:
    {
        if (wParam == HTCAPTION && !d->_pIsOnlyAllowMinAndClose)
        {
            d->_showAppBarMenu(QCursor::pos());
        }
        break;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
    {
        if ((GetAsyncKeyState(VK_MENU) & 0x8000) && (GetAsyncKeyState(VK_SPACE) & 0x8000) && !d->_pIsOnlyAllowMinAndClose)
        {
            auto pos = window()->geometry().topLeft();
            d->_showAppBarMenu(QPoint(pos.x(), pos.y() + this->height()));
        }
        break;
    }
    }
    return -1;
}
#endif

bool ElaAppBar::eventFilter(QObject* obj, QEvent* event)
{
    Q_D(ElaAppBar);
    switch (event->type())
    {
    case QEvent::Resize:
    {
        QSize size = parentWidget()->size();
#if (QT_VERSION >= QT_VERSION_CHECK(6, 5, 3) && QT_VERSION <= QT_VERSION_CHECK(6, 6, 1))
        if (::IsZoomed((HWND)d->_currentWinID))
        {
            this->resize(size.width() - 14, this->height());
        }
        else
        {
            this->resize(size.width(), this->height());
        }
#else
        this->resize(size.width(), this->height());
#endif
        break;
    }
#ifdef Q_OS_WIN
    case QEvent::Show:
    {
        if (!d->_pIsFixedSize && !d->_pIsOnlyAllowMinAndClose)
        {
            HWND hwnd = (HWND)d->_currentWinID;
            DWORD style = ::GetWindowLongPtr(hwnd, GWL_STYLE);
            style &= ~WS_SYSMENU;
            ::SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_MAXIMIZEBOX | WS_THICKFRAME);
            if (!eWinHelper->getIsWinVersionGreater10())
            {
                SetClassLong(hwnd, GCL_STYLE, GetClassLong(hwnd, GCL_STYLE) | CS_DROPSHADOW);
            }
        }
#if (QT_VERSION >= QT_VERSION_CHECK(6, 5, 3) && QT_VERSION <= QT_VERSION_CHECK(6, 6, 1))
        HWND hwnd = (HWND)d->_currentWinID;
        ElaWinShadowHelper::getInstance()->setWindowShadow(d->_currentWinID);
        DWORD style = ::GetWindowLongPtr(hwnd, GWL_STYLE);
        bool hasCaption = (style & WS_CAPTION) == WS_CAPTION;
        if (!hasCaption)
        {
            ::SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_CAPTION);
        }
#endif
        break;
    }
#endif
    case QEvent::Close:
    {
        QCloseEvent* closeEvent = dynamic_cast<QCloseEvent*>(event);
        if (!d->_pIsDefaultClosed && closeEvent->spontaneous())
        {
            event->ignore();
            if (window()->isMinimized())
            {
                window()->showNormal();
            }
            d->onCloseButtonClicked();
            return true;
        }
        else
        {
            break;
        }
    }
#ifndef Q_OS_WIN
    case QEvent::MouseButtonPress:
    {
        if (d->_edges != 0)
        {
            QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
            if (mouseEvent->button() == Qt::LeftButton)
            {
                d->_updateCursor(d->_edges);
                window()->windowHandle()->startSystemResize(Qt::Edges(d->_edges));
            }
        }
        else
        {
            if (d->_containsCursorToItem(this))
            {
                qint64 clickTimer = QDateTime::currentMSecsSinceEpoch();
                qint64 offset = clickTimer - d->_clickTimer;
                d->_clickTimer = clickTimer;
                if (offset > 300)
                {
                    window()->windowHandle()->startSystemMove();
                }
            }
        }
        break;
    }
    case QEvent::MouseButtonDblClick:
    {
        if (d->_containsCursorToItem(this))
        {
            if (window()->isMaximized())
            {
                window()->showNormal();
            }
            else
            {
                window()->showMaximized();
            }
        }
        break;
    }
    case QEvent::MouseButtonRelease:
    {
        d->_edges = 0;
        QMouseEvent* mouseEvent = static_cast<QMouseEvent*>(event);
        if (mouseEvent->button() == Qt::RightButton)
        {
            d->_showAppBarMenu(QCursor::pos());
        }
        break;
    }
    case QEvent::HoverMove:
    {
        if (window()->isMaximized() || window()->isFullScreen())
        {
            break;
        }
        if (d->_pIsFixedSize)
        {
            break;
        }
        QHoverEvent* mouseEvent = static_cast<QHoverEvent*>(event);
        QPoint p =
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
            mouseEvent->pos();
#else
            mouseEvent->position().toPoint();
#endif
        if (p.x() >= d->_margins && p.x() <= (window()->width() - d->_margins) && p.y() >= d->_margins && p.y() <= (window()->height() - d->_margins))
        {
            if (d->_edges != 0)
            {
                d->_edges = 0;
                d->_updateCursor(d->_edges);
            }
            break;
        }
        d->_edges = 0;
        if (p.x() < d->_margins)
        {
            d->_edges |= Qt::LeftEdge;
        }
        if (p.x() > (window()->width() - d->_margins))
        {
            d->_edges |= Qt::RightEdge;
        }
        if (p.y() < d->_margins)
        {
            d->_edges |= Qt::TopEdge;
        }
        if (p.y() > (window()->height() - d->_margins))
        {
            d->_edges |= Qt::BottomEdge;
        }
        d->_updateCursor(d->_edges);
        break;
    }
#endif
    default:
    {
        break;
    }
    }
    return QObject::eventFilter(obj, event);
}

void ElaAppBar::paintEvent(QPaintEvent* event)
{
    // Grancypher: 标题栏不自己铺底色。它和侧栏、书签栏、设置页一样都画在
    // 窗口表面上——纯色时露出 ElaWindow 的 WindowBase 渐变，材质生效时
    // 露出系统材质。以前这里写死一条独立渐变，标题栏和下面的侧栏之间
    // 会出现一条明显的色差。

#ifdef Q_OS_WIN
    if (eWinHelper->getIsWinVersionGreater10() && !eWinHelper->getIsWinVersionGreater11())
    {
        Q_D(ElaAppBar);
        QPainter painter(this);
        painter.save();
        painter.setRenderHints(QPainter::Antialiasing);
        auto borderWidth = eWinHelper->getSystemMetricsForDpi((HWND)d->_currentWinID, SM_CXBORDER);
        painter.setPen(QPen(window()->isActiveWindow() ? ElaThemeColor(d->_themeMode, Win10BorderActive) : ElaThemeColor(d->_themeMode, Win10BorderInactive), borderWidth));
        painter.drawLine(QPoint(0, 0), QPoint(window()->width(), 0));
        painter.restore();
    }
#endif
}
