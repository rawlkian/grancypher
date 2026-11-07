#pragma once
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>
#include <SkyboundUI/SkyboundUI.h>
using namespace Skybound;
inline QIcon demoWindowIcon() {
    QPixmap pixmap(60, 60);
    pixmap.setDevicePixelRatio(3);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(QColor("#346577"));
    painter.setPen(QPen(QColor("#adc8bb"), .7));
    painter.drawRoundedRect(QRectF(1, 1, 18, 18), 4, 4);
    paintIcon(painter, QRectF(3, 3, 14, 14), Icon::Star, QColor("#def3e5"));
    painter.end();
    return QIcon(pixmap);
}
inline QLabel *note(QString text, QWidget *parent = nullptr, bool light = false) {
    auto w = new QLabel(text, parent);
    w->setWordWrap(true);
    w->setStyleSheet(QString("background:transparent;color:%1;font-size:12px;")
                         .arg(light ? "#d4dfd3" : "#6c7b6e"));
    return w;
}
inline QVBoxLayout *inside(Panel *p) {
    auto l = new QVBoxLayout(p->contentWidget());
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(9);
    return l;
}
inline Panel *statsPanel(QWidget *parent = nullptr) {
    auto p = new Panel("Stats", PanelTone::Ivory, parent);
    p->setMinimumWidth(250);
    auto l = inside(p);
    auto title = new QLabel("Skyfarer", p);
    title->setStyleSheet("font-family:Georgia;font-size:19px;font-weight:bold;color:#4c605e;"
                         "background:transparent;");
    l->addWidget(title);
    l->addWidget(note("Class  ·  Chrysaor"));
    l->addWidget(new Separator);
    auto rank = new QHBoxLayout;
    rank->addWidget(new QLabel("Rank"));
    rank->addStretch();
    auto value = new QLabel("180");
    value->setStyleSheet("font-family:Georgia;font-size:23px;color:#9d7e38;font-weight:bold;");
    rank->addWidget(value);
    l->addLayout(rank);
    auto progress = new ProgressBar(Accent::Gold);
    progress->setValue(74);
    l->addWidget(progress);
    auto classTitle = new QHBoxLayout;
    classTitle->addWidget(new QLabel("Class level"));
    classTitle->addStretch();
    auto complete = new Badge("MASTERED", Accent::Gold);
    complete->setFixedSize(91, 23);
    classTitle->addWidget(complete);
    l->addLayout(classTitle);
    auto classBar = new ProgressBar(Accent::Crimson);
    classBar->setValue(100);
    l->addWidget(classBar);
    l->addSpacing(7);
    for (auto row : QList<QPair<QString, QString>>{{"Rupies", "1,280,400"},
                                                   {"Crystals", "11,700"},
                                                   {"AP", "7,801 / 20,000"},
                                                   {"EP", "1,000 / 1,000"},
                                                   {"Tickets", "19 / 90"},
                                                   {"Treasures", "32,400"},
                                                   {"Badges", "50 / 500"},
                                                   {"Renown", "8,080"}})
        l->addWidget(new StatRow(row.first, row.second,
                                 row.first == "Crystals" ? Accent::Azure : Accent::Gold));
    l->addStretch();
    l->addWidget(new Separator);
    l->addWidget(note("A silver frame, warm parchment and carefully placed jewel accents."));
    return p;
}
inline Toolbar *navigationBar() {
    auto bar = new Toolbar;
    auto l = new QHBoxLayout(bar);
    l->setContentsMargins(14, 4, 14, 4);
    l->setSpacing(7);
    l->addStretch();
    for (auto entry : QList<QPair<QString, Icon>>{{"Back", Icon::Back}, {"Reload", Icon::Reload}}) {
        auto b = new Button(entry.first);
        b->setVariant(ButtonVariant::Navigation);
        b->setGlyph(entry.second);
        b->setFixedSize(76, 60);
        l->addWidget(b);
    }
    auto box = new ComboBox;
    box->addItems({"The Edgelands", "Port Breeze", "Auguste Isles"});
    box->setFixedWidth(270);
    l->addWidget(box);
    auto home = new Button("Home");
    home->setVariant(ButtonVariant::Navigation);
    home->setGlyph(Icon::Home);
    home->setFixedSize(76, 60);
    l->addWidget(home);
    l->addStretch();
    return bar;
}
inline void screenshotArguments(QApplication &app, QWidget &w) {
    auto args = app.arguments();
    int i = args.indexOf("--screenshot");
    if (i >= 0 && i + 1 < args.size()) {
        QString path = args[i + 1];
        QTimer::singleShot(200, &w, [&app, &w, path] {
            QWidget *target = (app.arguments().contains("--popup") && app.activePopupWidget())
                                  ? app.activePopupWidget()
                                  : &w;
            if (app.arguments().contains("--titlebar"))
                if (auto bar = w.findChild<TitleBar *>())
                    target = bar;
            bool ok = target->grab().save(path);
            app.exit(ok ? 0 : 2);
        });
    }
}
class SkyCanvas : public QWidget {
  public:
    explicit SkyCanvas(QWidget *parent = nullptr) : QWidget(parent) { setMinimumSize(300, 250); }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        paintCanvas(p, rect());
        QFont f;
        f.setFamilies({"Georgia", "DejaVu Serif"});
        f.setPixelSize(39);
        p.setFont(f);
        p.setPen(QColor("#efebd8"));
        p.drawText(QRect(20, height() / 2 - 75, width() - 40, 65), Qt::AlignCenter,
                   "Into the Blue");
        f.setPixelSize(14);
        p.setFont(f);
        p.setPen(QColor("#bfd7d3"));
        p.drawText(QRect(20, height() / 2 - 12, width() - 40, 30), Qt::AlignCenter,
                   "A new horizon for your desktop.");
        paintGem(p, QPointF(width() / 2., height() / 2. + 55), 17);
    }
};
