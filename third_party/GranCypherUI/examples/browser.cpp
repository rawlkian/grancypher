#include <GranCypherUI/GranCypherUI.h>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QTimer>
#include <QVBoxLayout>
using namespace GranCypher;
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);
    Window w;
    w.resize(1120, 760);
    w.setWindowTitle("GranCypher");
    auto layout = qobject_cast<QVBoxLayout *>(w.contentWidget()->layout());
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    auto bar = new Surface(SurfaceKind::BookmarkBar);
    auto row = new QHBoxLayout(bar);
    row->setContentsMargins(12, 0, 12, 0);
    row->setSpacing(3);
    for (auto i : {Icon::Back, Icon::Forward, Icon::Refresh, Icon::Home}) {
        auto b = new Button(i);
        b->setFixedSize(38, 37);
        row->addWidget(b);
    }
    auto bookmark = new Button(Icon::Star);
    bookmark->setKind(ButtonKind::Bookmark);
    bookmark->setText("Granblue Fantasy");
    bookmark->setCheckable(true);
    bookmark->setFixedSize(190, 43);
    row->addWidget(bookmark);
    row->addStretch();
    auto menu = new Button(Icon::Menu);
    menu->setFixedSize(38, 37);
    row->addWidget(menu);
    auto popup = new QMenu(menu);
    popup->addAction("Settings");
    popup->addSeparator();
    popup->addAction("Close", &w, &QWidget::close);
    QObject::connect(menu, &QAbstractButton::clicked, menu,
                     [menu, popup] { popup->popup(menu->mapToGlobal(QPoint(0, menu->height()))); });
    layout->addWidget(bar);
    auto body = new QLabel(
        "将 CEF 浏览器视图添加到此区域\n\n此示例仅包含 C++ 窗口与组件，不包含浏览器引擎");
    body->setAlignment(Qt::AlignCenter);
    body->setStyleSheet("background:white;color:#769bb7;");
    layout->addWidget(body, 1);
    w.setFocusPolicy(Qt::StrongFocus);
    w.show();
    w.setFocus();
    const auto args = app.arguments();
    int index = args.indexOf("--screenshot");
    if (index >= 0 && index + 1 < args.size())
        QTimer::singleShot(150, &w, [&] {
            w.grab().save(args[index + 1]);
            app.quit();
        });
    return app.exec();
}
