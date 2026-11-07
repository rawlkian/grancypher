#include <QSignalSpy>
#include <QStyle>
#include <QStyleOptionSlider>
#include <QTest>
#include <QVBoxLayout>
#include <SkyboundUI/SkyboundUI.h>
#include <iostream>
using namespace Skybound;
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);
    int fail = 0;
    auto check = [&](bool pass, const char *name) {
        if (!pass) {
            std::cerr << name << '\n';
            fail++;
        }
    };
    Button button("Confirm");
    check(qobject_cast<Button *>(&button) != nullptr, "custom class Qt meta-object");
    button.setGlyph(Icon::Check);
    button.resize(button.sizeHint());
    button.show();
    QSignalSpy clicked(&button, &QAbstractButton::clicked);
    QTest::mouseClick(&button, Qt::LeftButton);
    check(clicked.count() == 1, "mouse click signal");
    button.setCheckable(true);
    button.setFocus();
    QTest::keyClick(&button, Qt::Key_Space);
    check(button.isChecked() && clicked.count() == 2, "keyboard activation");
    button.setEnabled(false);
    QTest::mouseClick(&button, Qt::LeftButton);
    check(clicked.count() == 2, "disabled button activation");
    button.setEnabled(true);
    LineEdit input;
    input.show();
    input.setFocus();
    QTest::keyClicks(&input, "Skybound");
    input.selectAll();
    QTest::keyClicks(&input, "GranCypher");
    check(input.text() == "GranCypher", "native text editing and selection");
    Toggle toggle;
    toggle.resize(toggle.sizeHint());
    toggle.show();
    QTest::mouseClick(&toggle, Qt::LeftButton);
    check(toggle.isChecked(), "toggle activation");
    CheckBox box("Option");
    box.show();
    box.resize(150, 30);
    QTest::mouseClick(&box, Qt::LeftButton, Qt::NoModifier, QPoint(8, 15));
    check(box.isChecked(), "checkbox hit region");
    QWidget group;
    auto layout = new QVBoxLayout(&group);
    auto a = new RadioButton("A");
    auto b = new RadioButton("B");
    layout->addWidget(a);
    layout->addWidget(b);
    group.show();
    a->click();
    b->click();
    check(!a->isChecked() && b->isChecked(), "radio exclusivity");
    TabBar tabs;
    tabs.resize(500, 40);
    tabs.addTab("One");
    tabs.addTab("Two");
    tabs.addTab("Three");
    tabs.show();
    tabs.setCurrentIndex(1);
    check(tabs.currentIndex() == 1, "tab selection");
    QSignalSpy closeRequest(&tabs, &QTabBar::tabCloseRequested);
    auto close = static_cast<QAbstractButton *>(tabs.tabButton(1, QTabBar::RightSide));
    close->click();
    check(closeRequest.count() == 1 && closeRequest[0][0].toInt() == 1, "tab close target");
    tabs.moveTab(1, 0);
    close->click();
    check(closeRequest[1][0].toInt() == 0, "tab close after reorder");
    ScrollBar scroll(Qt::Vertical);
    scroll.setRange(0, 100);
    scroll.setPageStep(25);
    scroll.resize(14, 220);
    scroll.show();
    scroll.setValue(25);
    scroll.setFocus();
    QTest::keyClick(&scroll, Qt::Key_Down);
    check(scroll.value() > 25, "scrollbar keyboard");
    QStyleOptionSlider opt;
    opt.initFrom(&scroll);
    opt.orientation = Qt::Vertical;
    opt.minimum = 0;
    opt.maximum = 100;
    opt.sliderPosition = scroll.value();
    opt.sliderValue = scroll.value();
    opt.pageStep = 25;
    auto handle = scroll.style()->subControlRect(QStyle::CC_ScrollBar, &opt,
                                                 QStyle::SC_ScrollBarSlider, &scroll);
    int before = scroll.value();
    QTest::mousePress(&scroll, Qt::LeftButton, Qt::NoModifier, handle.center());
    QTest::mouseMove(&scroll, handle.center() + QPoint(0, 50), 40);
    QTest::mouseRelease(&scroll, Qt::LeftButton, Qt::NoModifier, handle.center() + QPoint(0, 50));
    check(scroll.value() > before, "scrollbar drag");
    for (qreal dpi : {1., 1.5, 2., 3.})
        for (auto s : {VisualState::Rest, VisualState::Hover, VisualState::Pressed,
                       VisualState::Selected, VisualState::Disabled}) {
            button.setPreviewState(s);
            QImage image(QSize(160 * dpi, 50 * dpi), QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpi);
            image.fill(Qt::transparent);
            button.resize(160, 50);
            QPainter p(&image);
            button.render(&p, QPoint(), QRegion(), QWidget::DrawChildren);
            p.end();
            check(image.pixelColor(image.width() / 2, image.height() / 2).alpha() > 0,
                  "high dpi rendering");
            check(image.pixelColor(0, 0).alpha() == 0, "transparent exterior");
        }
    ComboBox combo;
    combo.addItems({"One", "Two"});
    combo.show();
    combo.setFocus();
    QTest::keyClick(&combo, Qt::Key_Down);
    check(combo.currentIndex() == 1, "combo keyboard selection");
    Popover popover("Popup");
    popover.openAt(QPoint(10, 10));
    QTest::keyClick(&popover, Qt::Key_Escape);
    check(!popover.isVisible(), "popup Escape dismissal");
    Dialog dialog("Confirm");
    QSignalSpy rejected(&dialog, &QDialog::rejected);
    dialog.open();
    QTest::keyClick(&dialog, Qt::Key_Escape);
    check(rejected.count() == 1 && !dialog.isVisible(), "dialog reject signal");
    Window window;
    window.resize(700, 450);
    window.setWindowTitle("Test");
    check(window.contentWidget()->layout() != nullptr, "browser content layout");
    check(window.titleBar() != nullptr && window.titleBar()->targetWindow() == &window,
          "owned title bar binding");
    window.setWindowTitle("Updated title");
    check(window.titleBar()->title() == "Updated title", "title bar title sync");
    QPixmap iconPixmap(20, 20);
    iconPixmap.fill(Qt::cyan);
    QIcon windowIcon(iconPixmap);
    window.setWindowIcon(windowIcon);
    check(window.titleBar()->titleIcon().cacheKey() == windowIcon.cacheKey(),
          "title bar icon sync");
    window.show();
    app.processEvents();
    auto titleBar = window.titleBar();
    QSignalSpy maxRequest(titleBar, &TitleBar::maximizeRequested),
        minRequest(titleBar, &TitleBar::minimizeRequested),
        closeRequested(titleBar, &TitleBar::closeRequested);
    auto maxButton = titleBar->findChild<Button *>("skybound.maximize");
    auto minButton = titleBar->findChild<Button *>("skybound.minimize");
    auto closeButton = titleBar->findChild<Button *>("skybound.close");
    QTest::mouseClick(maxButton, Qt::LeftButton);
    app.processEvents();
    check(window.isMaximized() && maxRequest.count() == 1, "title bar maximize");
    QTest::mouseClick(maxButton, Qt::LeftButton);
    app.processEvents();
    check(!window.isMaximized() && maxRequest.count() == 2, "title bar restore");
    QTest::mouseDClick(titleBar, Qt::LeftButton, Qt::NoModifier, QPoint(150, 20));
    app.processEvents();
    check(window.isMaximized(), "title bar double click");
    window.showNormal();
    QTest::mouseClick(minButton, Qt::LeftButton);
    app.processEvents();
    check(window.isMinimized() && minRequest.count() == 1, "title bar minimize");
    window.showNormal();
    QTest::mouseClick(closeButton, Qt::LeftButton);
    app.processEvents();
    check(!window.isVisible() && closeRequested.count() == 1, "title bar close");
    TitleBar unbound;
    QSignalSpy standalone(&unbound, &TitleBar::closeRequested);
    unbound.findChild<Button *>("skybound.close")->click();
    check(standalone.count() == 1, "standalone title bar signal");
    auto temporary = new QWidget;
    unbound.setTargetWindow(temporary);
    delete temporary;
    check(unbound.targetWindow() == nullptr, "destroyed title bar target safety");
    std::cout << (fail ? "FAIL" : "PASS")
              << ": native controls, tab reorder, scrollbar drag, keyboard and 4 DPI scales\n";
    return fail ? 1 : 0;
}
