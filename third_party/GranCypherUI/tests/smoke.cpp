#include <GranCypherUI/GranCypherUI.h>
#include <QImage>
#include <QTimer>
#include <QVBoxLayout>
#include <iostream>
using namespace GranCypher;
int main(int argc, char **argv) {
    QApplication a(argc, argv);
    install(a);
    int failures = 0;
    auto check = [&](bool ok, const char *msg) {
        if (!ok) {
            std::cerr << msg << '\n';
            failures++;
        }
    };
    Button b;
    int clicks = 0;
    QObject::connect(&b, &QAbstractButton::clicked, [&] { clicks++; });
    b.setCheckable(true);
    b.click();
    check(clicks == 1 && b.isChecked(), "button signal/check failed");
    b.setEnabled(false);
    b.click();
    check(clicks == 1, "disabled button emitted click");
    b.setEnabled(true);
    b.resize(b.sizeHint());
    b.show();
    a.processEvents();
    auto img = b.grab().toImage();
    check(!img.isNull(), "button rendering failed");
    check(img.pixelColor(10, 10) != img.pixelColor(29, 29), "button skin missing");
    for (auto s : {State::Normal, State::Hover, State::Pressed, State::Checked, State::Disabled}) {
        b.setPreviewState(s);
        check(!b.grab().isNull(), "state render failed");
    }
    LineEdit e;
    e.setText("CEF view 123");
    check(e.text() == "CEF view 123", "editable text failed");
    e.selectAll();
    e.insert("changed");
    check(e.text() == "changed", "selection editing failed");
    Switch sw;
    sw.click();
    check(sw.isChecked(), "switch did not toggle");
    sw.click();
    check(!sw.isChecked(), "switch did not reset");
    TabBar tabs;
    tabs.addTab("A");
    tabs.addTab("B");
    tabs.setCurrentIndex(1);
    check(tabs.currentIndex() == 1, "tab selection failed");
    tabs.removeTab(0);
    check(tabs.count() == 1 && tabs.tabText(0) == "B", "tab removal failed");
    Window w;
    w.setWindowTitle("Smoke");
    check(w.contentWidget()->layout() != nullptr, "content layout missing");
    w.resize(600, 400);
    w.show();
    a.processEvents();
    check(!w.grab().isNull(), "window rendering failed");
    for (int i = 0; i <= int(SurfaceKind::Badge); i++) {
        Surface s{SurfaceKind(i)};
        s.resize(200, 120);
        check(!s.grab().isNull(), "surface rendering failed");
    }
    std::cout << (failures ? "FAIL" : "PASS") << ": widget smoke\n";
    return failures ? 1 : 0;
}
