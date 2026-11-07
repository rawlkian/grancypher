#include "demo_helpers.h"
class BrowserCanvas : public SkyCanvas {
  public:
    using SkyCanvas::SkyCanvas;

  protected:
    void paintEvent(QPaintEvent *e) override {
        SkyCanvas::paintEvent(e);
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QRectF bar(18, 16, width() - 36, 41);
        p.setBrush(QColor(19, 44, 50, 125));
        p.setPen(QPen(QColor(211, 206, 175, 120), 1));
        p.drawRoundedRect(bar, 4, 4);
        p.setPen(QColor("#e9e7cf"));
        QFont f;
        f.setFamilies({"Georgia", "DejaVu Serif"});
        f.setPixelSize(18);
        p.setFont(f);
        p.drawText(bar, Qt::AlignCenter, "The Edgelands");
        paintGem(p, QPointF(bar.left() + 18, bar.center().y()), 7);
        paintGem(p, QPointF(bar.right() - 18, bar.center().y()), 7);
    }
};
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);
    Window window;
    window.setWindowTitle("GranCypher  ·  Skybound Edition");
    window.setWindowIcon(demoWindowIcon());
    window.resize(1340, 940);
    auto root = static_cast<QVBoxLayout *>(window.contentWidget()->layout());
    root->setContentsMargins(5, 4, 5, 4);
    root->setSpacing(10);
    auto body = new QHBoxLayout;
    body->setSpacing(10);
    auto side = new QVBoxLayout;
    auto stats = statsPanel();
    stats->setFixedWidth(246);
    side->addWidget(stats, 1);
    auto wallet = new Panel;
    wallet->setFixedSize(246, 106);
    auto wl = inside(wallet);
    wl->addWidget(new StatRow("Prisms", "40,395", Accent::Azure));
    wl->addWidget(new StatRow("Stones", "128", Accent::Gold));
    side->addWidget(wallet);
    body->addLayout(side);
    auto canvas = new BrowserCanvas;
    body->addWidget(canvas, 1);
    auto news = new Panel("Journal");
    news->setFixedWidth(245);
    auto nl = inside(news);
    nl->addWidget(note("A place for your bookmarks, extensions and travel notes."));
    nl->addWidget(new Separator);
    for (auto item : QList<QPair<QString, Icon>>{{"News", Icon::Bell},
                                                 {"Bookmarks", Icon::Star},
                                                 {"Messages", Icon::Mail},
                                                 {"History", Icon::Clock},
                                                 {"Settings", Icon::Settings}}) {
        auto b = new Button(item.first);
        b->setGlyph(item.second);
        b->setVariant(ButtonVariant::Metal);
        nl->addWidget(b);
    }
    nl->addStretch();
    auto ready = new Badge("READY TO EXPLORE", Accent::Azure);
    ready->setFixedHeight(27);
    nl->addWidget(ready);
    body->addWidget(news);
    root->addLayout(body, 1);
    root->addWidget(navigationBar());
    window.setFocusPolicy(Qt::StrongFocus);
    window.show();
    window.setFocus();
    screenshotArguments(app, window);
    return app.exec();
}
