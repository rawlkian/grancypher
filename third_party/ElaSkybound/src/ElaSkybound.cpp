#include "ElaSkybound.h"
#include "ElaApplication.h"
#include "ElaSkyboundPaint.h"
#include "ElaTheme.h"
#include <QApplication>
#include <QFontDatabase>
#include <QPalette>
#include <QStyleFactory>
namespace ElaSkybound {
namespace {
void palette(ElaThemeType::ThemeMode mode, const char *const *hex) {
    const ElaThemeType::ThemeColor roles[] = {ElaThemeType::PrimaryNormal,
                                              ElaThemeType::PrimaryHover,
                                              ElaThemeType::PrimaryPress,
                                              ElaThemeType::WindowBase,
                                              ElaThemeType::WindowCentralStackBase,
                                              ElaThemeType::PopupBorder,
                                              ElaThemeType::PopupBorderHover,
                                              ElaThemeType::PopupBase,
                                              ElaThemeType::PopupHover,
                                              ElaThemeType::DialogBase,
                                              ElaThemeType::DialogLayoutArea,
                                              ElaThemeType::BasicText,
                                              ElaThemeType::BasicTextInvert,
                                              ElaThemeType::BasicDetailsText,
                                              ElaThemeType::BasicTextNoFocus,
                                              ElaThemeType::BasicTextDisable,
                                              ElaThemeType::BasicTextPress,
                                              ElaThemeType::BasicTextCategory,
                                              ElaThemeType::BasicBorder,
                                              ElaThemeType::BasicBorderDeep,
                                              ElaThemeType::BasicBorderHover,
                                              ElaThemeType::BasicBase,
                                              ElaThemeType::BasicBaseDeep,
                                              ElaThemeType::BasicDisable,
                                              ElaThemeType::BasicHover,
                                              ElaThemeType::BasicPress,
                                              ElaThemeType::BasicSelectedHover,
                                              ElaThemeType::BasicBaseLine,
                                              ElaThemeType::BasicHemline,
                                              ElaThemeType::BasicIndicator,
                                              ElaThemeType::BasicChute,
                                              ElaThemeType::BasicAlternating,
                                              ElaThemeType::BasicBaseAlpha,
                                              ElaThemeType::BasicBaseDeepAlpha,
                                              ElaThemeType::BasicHoverAlpha,
                                              ElaThemeType::BasicPressAlpha,
                                              ElaThemeType::BasicSelectedAlpha,
                                              ElaThemeType::BasicSelectedHoverAlpha,
                                              ElaThemeType::ScrollBarHandle,
                                              ElaThemeType::ToggleSwitchNoToggledCenter,
                                              ElaThemeType::StatusDanger,
                                              ElaThemeType::Win10BorderActive,
                                              ElaThemeType::Win10BorderInactive};
    for (unsigned i = 0; i < sizeof(roles) / sizeof(roles[0]); ++i)
        eTheme->setThemeColor(mode, roles[i], QColor(hex[i]));
}
void qtPalette() {
    auto c = [](ElaThemeType::ThemeColor role) {
        return eTheme->getThemeColor(eTheme->getThemeMode(), role);
    };
    QPalette p = qApp->palette();
    p.setColor(QPalette::Window, c(ElaThemeType::WindowBase));
    p.setColor(QPalette::Base, c(ElaThemeType::BasicBase));
    p.setColor(QPalette::WindowText, c(ElaThemeType::BasicText));
    p.setColor(QPalette::Text, c(ElaThemeType::BasicText));
    p.setColor(QPalette::Button, c(ElaThemeType::BasicBase));
    p.setColor(QPalette::ButtonText, c(ElaThemeType::BasicText));
    p.setColor(QPalette::Highlight, c(ElaThemeType::PrimaryNormal));
    p.setColor(QPalette::HighlightedText, c(ElaThemeType::BasicTextInvert));
    p.setColor(QPalette::Disabled, QPalette::Text, c(ElaThemeType::BasicTextDisable));
    p.setColor(QPalette::Disabled, QPalette::ButtonText, c(ElaThemeType::BasicTextDisable));
    p.setColor(QPalette::PlaceholderText, c(ElaThemeType::BasicDetailsText));
    qApp->setPalette(p);
}
} // namespace
void install(QApplication &app, Mode selected) {
    app.setProperty("elaSkybound", true);
    app.setStyle(QStyleFactory::create("Fusion"));
    eApp->init();
    eApp->setFontPixelSize(13);
    QFont font = app.font();
    for (const auto &family :
         {QStringLiteral("Microsoft YaHei UI"), QStringLiteral("Microsoft YaHei"),
          QStringLiteral("Noto Sans CJK SC"), QStringLiteral("Segoe UI")})
        if (QFontDatabase::families().contains(family)) {
            font.setFamily(family);
            break;
        }
    app.setFont(font);
    const char *dawn[] = {
        "#287d97", "#3799b3", "#226980", "#e7edef", "#f7f8f3", "#a5b9be", "#7f9fa9", "#fafaf5",
        "#e9f1ef", "#f9f9f2", "#edf1ed", "#2c4351", "#ffffff", "#637c86", "#728892", "#94a5aa",
        "#315968", "#486773", "#b6c5c5", "#7b9fa9", "#8cb0b9", "#fbfbf6", "#dce7e8", "#e9eeee",
        "#edf6f5", "#dbecef", "#e2f1f2", "#a9bfc3", "#7c9fa9", "#668d9b", "#ccdadd", "#edf2ef",
        "#f6f8f3", "#dce8e8", "#dbecee", "#cce1e6", "#deedf0", "#cce4e8", "#6b9eae", "#758e96",
        "#bf4c51", "#9bb2b9", "#c7d2d4"};
    const char *dusk[] = {
        "#70bfd0", "#8fd2dc", "#58a7bc", "#182b36", "#203641", "#46616d", "#688491", "#233c48",
        "#2e4b58", "#213943", "#1b303a", "#e1eceb", "#16323c", "#a2bac1", "#91aab4", "#68818b",
        "#bdd7dc", "#b8ced1", "#48616a", "#648590", "#638b98", "#29434f", "#365562", "#223943",
        "#355361", "#233d49", "#355360", "#496672", "#7097a4", "#95bcc6", "#36505c", "#213b47",
        "#294651", "#385561", "#365562", "#2c4b58", "#305260", "#3a6170", "#6897a6", "#99b7bf",
        "#df7279", "#50727e", "#314e5b"};
    palette(ElaThemeType::Light, dawn);
    palette(ElaThemeType::Dark, dusk);
    setMode(selected);
}
void setMode(Mode m) {
    eTheme->setThemeMode(m == Mode::Dawn ? ElaThemeType::Light : ElaThemeType::Dark);
    qtPalette();
    for (auto *widget : QApplication::allWidgets())
        widget->update();
}
Mode mode() { return eTheme->getThemeMode() == ElaThemeType::Light ? Mode::Dawn : Mode::Dusk; }
Panel::Panel(const QString &title, QWidget *parent) : QFrame(parent), title_(title) {
    setContentsMargins(18, title.isEmpty() ? 18 : 48, 18, 18);
    connect(eTheme, &ElaTheme::themeModeChanged, this, [this] { update(); });
}
void Panel::setTitle(const QString &s) {
    title_ = s;
    setContentsMargins(18, s.isEmpty() ? 18 : 48, 18, 18);
    update();
}
void Panel::paintEvent(QPaintEvent *) {
    QPainter p(this);
    QRectF box = QRectF(rect()).adjusted(.5, .5, -.5, -.5);
    ElaSkyboundPaint::surface(p, box, ElaSkyboundPaint::color(ElaThemeType::BasicBase),
                              ElaSkyboundPaint::color(ElaThemeType::BasicBorder), 8);
    if (!title_.isEmpty()) {
        p.setPen(ElaSkyboundPaint::color(ElaThemeType::BasicBaseLine));
        p.drawLine(18, 39, width() - 18, 39);
        QFont f = font();
        f.setPixelSize(14);
        f.setWeight(QFont::DemiBold);
        p.setFont(f);
        p.setPen(ElaSkyboundPaint::color(ElaThemeType::BasicText));
        p.drawText(QRect(18, 0, width() - 36, 39), Qt::AlignVCenter, title_);
    }
}
} // namespace ElaSkybound
