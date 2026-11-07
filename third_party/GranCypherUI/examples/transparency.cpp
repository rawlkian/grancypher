#include <GranCypherUI/GranCypherUI.h>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QTimer>
using namespace GranCypher;
class AlphaGallery : public QWidget {
    QComboBox *selector;
    QCheckBox *fill, *border, *shadow;

  public:
    AlphaGallery() {
        setWindowTitle("GranCypher UI • RGBA layer inspection");
        resize(1280, 820);
        selector = new QComboBox(this);
        selector->setGeometry(24, 50, 230, 28);
        selector->addItems({"toolbar",
                            "popup",
                            "menu",
                            "window",
                            "titlebar",
                            "bookmarkbar",
                            "bookmarkbar_plain",
                            "button_normal",
                            "button_hover",
                            "button_pressed",
                            "button_checked",
                            "button_disabled",
                            "close_normal",
                            "close_hover",
                            "close_pressed",
                            "bookmark_normal",
                            "bookmark_hover",
                            "bookmark_checked",
                            "address_normal",
                            "address_focus",
                            "address_hover",
                            "address_editing",
                            "tab_normal",
                            "tab_hover",
                            "tab_checked",
                            "tab_new",
                            "badge",
                            "tooltip",
                            "window_button"});
        fill = new QCheckBox("内部填充", this);
        fill->setGeometry(280, 50, 100, 28);
        fill->setChecked(true);
        border = new QCheckBox("边框 / 角饰", this);
        border->setGeometry(400, 50, 130, 28);
        border->setChecked(true);
        shadow = new QCheckBox("半透明阴影", this);
        shadow->setGeometry(550, 50, 130, 28);
        shadow->setChecked(true);
        connect(selector, &QComboBox::currentTextChanged, this, [this] { update(); });
        for (auto c : {fill, border, shadow})
            connect(c, &QCheckBox::toggled, this, [this] { update(); });
        for (int col = 0; col < 3; col++) {
            int x = 24 + col * 416;
            auto b = new Button(Icon::Star, this);
            b->setGeometry(x + 18, 648, 58, 55);
            b->setCheckable(true);
            b->setToolTip("真实控件：可点击切换");
            auto hover = new Button(Icon::Star, this);
            hover->setGeometry(x + 80, 648, 58, 55);
            hover->setPreviewState(State::Hover);
            auto e = new LineEdit(this);
            e->setGeometry(x + 144, 655, 242, 41);
            e->setText("可编辑 / Editable");
            auto sw = new Switch(this);
            sw->setGeometry(x + 18, 716, 42, 26);
            for (int i = 0; i < 4; i++) {
                auto s = new Button(Icon::Social, this);
                s->setKind(ButtonKind::Social);
                s->setGeometry(x + 92 + i * 67, 706, 58, 55);
                s->setPreviewState(i == 0   ? State::Normal
                                   : i == 1 ? State::Hover
                                   : i == 2 ? State::Pressed
                                            : State::Disabled);
            }
        }
    }
    void select(const QString &name) { selector->setCurrentText(name); }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), QColor("#edf4fa"));
        QFont title = p.font();
        title.setPixelSize(19);
        title.setBold(true);
        p.setFont(title);
        p.setPen(QColor("#205b97"));
        p.drawText(24, 31, "GranCypher UI  ·  真透明素材与分层验收");
        QFont label = p.font();
        label.setPixelSize(13);
        label.setBold(false);
        p.setFont(label);
        QString names[] = {"白色背景 / White", "深色背景 / Dark", "棋盘格背景 / Checker"};
        const QColor colors[] = {QColor("#ffffff"), QColor("#172b3a"), QColor("#eff1f4")};
        for (int col = 0; col < 3; col++) {
            int x = 24 + col * 416;
            QRect canvas(x, 112, 400, 665);
            p.fillRect(canvas, colors[col]);
            if (col == 2)
                for (int y = 112; y < 777; y += 16)
                    for (int xx = x; xx < x + 400; xx += 16)
                        if (((xx - x) / 16 + (y - 112) / 16) % 2)
                            p.fillRect(
                                QRect(xx, y, std::min(16, x + 400 - xx), std::min(16, 777 - y)),
                                QColor("#b8c2ce"));
            p.setPen(QColor("#205b97"));
            p.drawText(x, 103, names[col]);
            QString rows[] = {"合成控件（上方可切换图层）", "内部填充 · Fill",
                              "边框与金色角饰 · Border", "半透明阴影 · Shadow",
                              "真实 Qt 控件与透明图标"};
            for (int row = 0; row < 5; row++) {
                int y = 132 + row * 124;
                p.setPen(col == 1 ? QColor("#d9ebf9") : QColor("#205b97"));
                p.drawText(x + 14, y, rows[row]);
                if (row == 4)
                    continue;
                QRect target(x + 20, y + 15, 360, 82);
                QString name = selector->currentText();
                // The same layout is rendered on all three backgrounds.
                if (name.startsWith("button_") || name.startsWith("close_") ||
                    name == "window_button")
                    target = QRect(x + 154, y + 15, 80, 76);
                if (name == "badge")
                    target = QRect(x + 150, y + 27, 92, 48);
                if (name == "tooltip")
                    target = QRect(x + 127, y + 15, 140, 82);
                if (row == 0)
                    drawSkin(p, target, name,
                             {fill->isChecked(), border->isChecked(), shadow->isChecked()});
                else
                    drawSkinLayer(p, target, name,
                                  row == 1   ? SkinLayer::Fill
                                  : row == 2 ? SkinLayer::Border
                                             : SkinLayer::Shadow);
            }
        }
        p.setPen(QColor("#526d85"));
        p.drawText(24, 804,
                   "外部区域透明，白色内部填充保留；边框与阴影可独立使用。阴影根据截图轮廓重建。");
    }
};
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);
    AlphaGallery w;
    auto args = app.arguments();
    int skin = args.indexOf("--skin");
    if (skin >= 0 && skin + 1 < args.size())
        w.select(args[skin + 1]);
    w.setFocusPolicy(Qt::StrongFocus);
    w.show();
    w.setFocus();
    int i = args.indexOf("--screenshot");
    if (i >= 0 && i + 1 < args.size())
        QTimer::singleShot(150, &w, [&] {
            w.grab().save(args[i + 1]);
            app.quit();
        });
    return app.exec();
}
