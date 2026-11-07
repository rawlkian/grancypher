#include "ElaAppBar.h"
#include "ElaCheckBox.h"
#include "ElaComboBox.h"
#include "ElaIconButton.h"
#include "ElaLineEdit.h"
#include "ElaMenu.h"
#include "ElaProgressBar.h"
#include "ElaPushButton.h"
#include "ElaRadioButton.h"
#include "ElaScrollBar.h"
#include "ElaSkybound.h"
#include "ElaTabBar.h"
#include "ElaTheme.h"
#include "ElaToggleSwitch.h"
#include "ElaToolButton.h"
#include "ElaWindow.h"
#include <QApplication>
#include <QLabel>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QStyleOptionSlider>
#include <QtTest>
class GuardedWindow : public ElaWindow {
  protected:
    void closeEvent(QCloseEvent *event) override { event->ignore(); }
};
class Controls : public QObject {
    Q_OBJECT
  private slots:
    void initTestCase() { ElaSkybound::install(*qobject_cast<QApplication *>(qApp)); }
    void buttonInput() {
        ElaPushButton b("Sail");
        b.resize(130, 36);
        b.setCheckable(true);
        b.show();
        QSignalSpy clicked(&b, &QPushButton::clicked);
        QTest::mouseClick(&b, Qt::LeftButton);
        QCOMPARE(clicked.count(), 1);
        QVERIFY(b.isChecked());
        b.setFocus();
        QTest::keyClick(&b, Qt::Key_Space);
        QCOMPARE(clicked.count(), 2);
        QVERIFY(!b.isChecked());
        b.setEnabled(false);
        QTest::mouseClick(&b, Qt::LeftButton);
        QCOMPARE(clicked.count(), 2);
    }
    void editAndSelection() {
        ElaLineEdit e;
        e.show();
        QTest::keyClicks(&e, "Skybound");
        QCOMPARE(e.text(), QString("Skybound"));
        e.selectAll();
        QTest::keyClicks(&e, "Grancypher");
        QCOMPARE(e.text(), QString("Grancypher"));
    }
    void choices() {
        ElaCheckBox c("Restore");
        c.show();
        QTest::mouseClick(&c, Qt::LeftButton, Qt::NoModifier, QPoint(8, c.height() / 2));
        QVERIFY(c.isChecked());
        ElaComboBox combo;
        combo.addItems({"Dawn", "Dusk"});
        combo.show();
        combo.setFocus();
        QTest::keyClick(&combo, Qt::Key_Down);
        QCOMPARE(combo.currentIndex(), 1);
    }
    void radioExclusion() {
        QWidget host;
        ElaRadioButton a("A", &host), b("B", &host);
        a.move(0, 0);
        b.move(0, 35);
        host.resize(160, 80);
        QButtonGroup group;
        group.addButton(&a);
        group.addButton(&b);
        host.show();
        a.click();
        b.click();
        QVERIFY(!a.isChecked());
        QVERIFY(b.isChecked());
    }
    void toggle() {
        ElaToggleSwitch s;
        s.show();
        QSignalSpy changed(&s, &ElaToggleSwitch::toggled);
        QTest::mouseClick(&s, Qt::LeftButton);
        QTRY_VERIFY(s.getIsToggled());
        QTRY_VERIFY(changed.count() > 0);
    }
    void scrollDrag() {
        ElaScrollBar s(Qt::Vertical);
        s.setIsAnimation(false);
        s.setRange(0, 1000);
        s.setPageStep(100);
        s.resize(12, 240);
        s.setValue(300);
        s.show();
        QStyleOptionSlider opt;
        opt.initFrom(&s);
        opt.orientation = Qt::Vertical;
        opt.minimum = 0;
        opt.maximum = 1000;
        opt.sliderPosition = 300;
        opt.sliderValue = 300;
        opt.pageStep = 100;
        auto thumb =
            s.style()->subControlRect(QStyle::CC_ScrollBar, &opt, QStyle::SC_ScrollBarSlider, &s);
        const int before = s.value();
        QTest::mousePress(&s, Qt::LeftButton, Qt::NoModifier, thumb.center());
        QTest::mouseMove(&s, thumb.center() + QPoint(0, 40), 30);
        QTest::mouseRelease(&s, Qt::LeftButton, Qt::NoModifier, thumb.center() + QPoint(0, 40));
        QVERIFY(s.value() > before);
    }
    void tabs() {
        ElaTabBar t;
        t.resize(600, 38);
        t.setTabSize({180, 38});
        t.addTab("First");
        t.addTab("Second");
        t.show();
        QSignalSpy changed(&t, &QTabBar::currentChanged);
        QTest::mouseClick(&t, Qt::LeftButton, Qt::NoModifier, t.tabRect(1).center());
        QCOMPARE(t.currentIndex(), 1);
        QVERIFY(changed.count() > 0);
        t.moveTab(1, 0);
        QCOMPARE(t.tabText(0), QString("Second"));
    }
    void titleBar() {
        ElaWindow w;
        w.setWindowTitle("Skybound title");
        w.setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                               ElaAppBarType::MaximizeButtonHint | ElaAppBarType::CloseButtonHint);
        w.show();
        auto *bar = w.findChild<ElaAppBar *>();
        QVERIFY(bar);
        auto *max = bar->findChild<ElaToolButton *>("SkyboundMaximize");
        auto *min = bar->findChild<ElaToolButton *>("SkyboundMinimize");
        auto *close = bar->findChild<ElaIconButton *>("SkyboundClose");
        QVERIFY(max && min && close);
        QTest::mouseClick(max, Qt::LeftButton);
        QTRY_VERIFY(w.isMaximized());
        QTest::mouseClick(max, Qt::LeftButton);
        QTRY_VERIFY(!w.isMaximized());
        QTest::mouseClick(min, Qt::LeftButton);
        QTRY_VERIFY(w.isMinimized());
        w.showNormal();
        QTest::mouseClick(close, Qt::LeftButton);
        QTRY_VERIFY(!w.isVisible());
    }
    void roundedFrameAndAlignment() {
        ElaWindow w;w.setWindowTitle("Aligned title");w.resize(640,480);w.show();
        QCoreApplication::processEvents();
        auto* bar=w.findChild<ElaAppBar*>();QVERIFY(bar);
        for (auto* label:bar->findChildren<QLabel*>()) {
            if (label->text()=="Aligned title") {
                int y=label->mapTo(bar,label->rect().center()).y();
                QVERIFY(qAbs(y-bar->rect().center().y())<=1);
            }
        }
        auto* max=bar->findChild<ElaToolButton*>("SkyboundMaximize");QVERIFY(max);
        QVERIFY(qAbs(max->mapTo(bar,max->rect().center()).y()-bar->rect().center().y())<=1);
        QImage image=w.grab().toImage();
        QCOMPARE(image.pixelColor(0,0).alpha(),0);
        QCOMPARE(image.pixelColor(image.width()-1,image.height()-1).alpha(),0);
        QVERIFY(image.pixelColor(0,image.height()/2).alpha()>200);
        QVERIFY(w.contentsMargins().left()>0);
        w.showMaximized();QCoreApplication::processEvents();
        QCOMPARE(w.contentsMargins().left(),0);QCOMPARE(w.contentsMargins().bottom(),0);
        w.showNormal();QCoreApplication::processEvents();QVERIFY(w.contentsMargins().bottom()>0);
    }
    void rejectClose() {
        GuardedWindow w;
        w.show();
        auto *b = w.findChild<ElaIconButton *>("SkyboundClose");
        QVERIFY(b);
        b->click();
        QVERIFY(w.isVisible());
        w.hide();
    }
    void popupShutdown() {
        auto *w = new ElaWindow;
        w->show();
        auto *button = w->findChild<ElaToolButton *>("SkyboundMaximize");
        QVERIFY(button);
        button->setFocus();
        auto *m = new ElaMenu(w);
        m->addAction("Sail");
        m->popup(QPoint(50, 50));
        QCoreApplication::processEvents();
        delete w;
        QCoreApplication::processEvents();
    }
    void focusedControlShutdown() {
        auto *parent = new QWidget;
        auto *e = new ElaLineEdit(parent);
        parent->show();
        e->setFocus();
        QCoreApplication::processEvents();
        delete parent;
        QCoreApplication::processEvents();
    }
    void progressRendering() {
        ElaProgressBar b;
        b.resize(200, 20);
        b.setTextVisible(false);
        b.setRange(50, 150);
        b.setValue(100);
        QImage im(b.size(), QImage::Format_ARGB32_Premultiplied);
        im.fill(Qt::transparent);
        QPainter p(&im);
        b.render(&p);
        p.end();
        QColor filled = im.pixelColor(40, 10), empty = im.pixelColor(160, 10);
        QVERIFY(filled != empty);
        QVERIFY(filled.blue() > filled.red() + 30);
        QVERIFY(empty.red() > filled.red() + 50);
        b.setInvertedAppearance(true);
        im.fill(Qt::transparent);
        p.begin(&im);
        b.render(&p);
        p.end();
        QVERIFY(im.pixelColor(160, 10).blue() > im.pixelColor(160, 10).red() + 30);
        b.setOrientation(Qt::Vertical);
        b.resize(20, 200);
        im = QImage(b.size(), QImage::Format_ARGB32_Premultiplied);
        im.fill(Qt::transparent);
        p.begin(&im);
        b.render(&p);
        p.end();
        QVERIFY(im.pixelColor(10, 40) != im.pixelColor(10, 160));
    }
    void renderAndTheme() {
        ElaPushButton b("Skybound");
        b.setProperty("skyboundPrimary", true);
        b.resize(140, 36);
        for (auto mode : {ElaSkybound::Mode::Dawn, ElaSkybound::Mode::Dusk}) {
            ElaSkybound::setMode(mode);
            for (qreal dpr : {1.0, 1.5, 2.0, 3.0}) {
                QImage im(QSize(140 * dpr, 36 * dpr), QImage::Format_ARGB32_Premultiplied);
                im.setDevicePixelRatio(dpr);
                im.fill(Qt::transparent);
                QPainter painter(&im);
                b.render(&painter, QPoint(), QRegion(), QWidget::DrawChildren);
                painter.end();
                QVERIFY(im.pixelColor(im.width() / 2, im.height() / 2).alpha() > 240);
                QVERIFY(im.pixelColor(0, 0).alpha() == 0);
            }
        }
        QCOMPARE(eTheme->getThemeColor(ElaThemeType::Light, ElaThemeType::PrimaryNormal),
                 QColor("#287d97"));
        ElaSkybound::setMode(ElaSkybound::Mode::Dawn);
    }
};
QTEST_MAIN(Controls)
#include "controls.moc"
