#include "ElaActionCommander.h"
#include "ElaCheckBox.h"
#include "ElaComboBox.h"
#include "ElaContentDialog.h"
#include "ElaIconButton.h"
#include "ElaLineEdit.h"
#include "ElaMenu.h"
#include "ElaProgressBar.h"
#include "ElaPushButton.h"
#include "ElaRadioButton.h"
#include "ElaScrollArea.h"
#include "ElaScrollBar.h"
#include "ElaSkybound.h"
#include "ElaSlider.h"
#include "ElaTabBar.h"
#include "ElaText.h"
#include "ElaTheme.h"
#include "ElaToggleSwitch.h"
#include "ElaToolButton.h"
#include "ElaWindow.h"
#include <QApplication>
#include <QButtonGroup>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QPainter>
#include <QPainterPath>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>
using ElaSkybound::Panel;
static ElaText *text(const QString &s, int size = 13, bool bold = false) {
    auto *t = new ElaText(s, size);
    t->setIsBold(bold);
    return t;
}
static ElaPushButton *button(const QString &s, bool primary = false) {
    auto *b = new ElaPushButton(s);
    b->setFixedHeight(36);
    b->setMinimumWidth(94);
    b->setProperty("skyboundPrimary", primary);
    return b;
}
static QVBoxLayout *column(QWidget *w) {
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(12);
    return l;
}
static Panel *card(const QString &name) {
    auto *p = new Panel(name);
    auto *l = new QVBoxLayout(p);
    l->setContentsMargins(0, 0, 0, 0);
    l->setSpacing(14);
    return p;
}
static void field(QBoxLayout *l, const QString &label, QWidget *w) {
    l->addWidget(text(label, 12));
    l->addWidget(w);
}
static QIcon appIcon() {
    QPixmap pix(64, 64);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);
    QPainterPath path;
    path.moveTo(32, 4);
    path.lineTo(40, 24);
    path.lineTo(60, 32);
    path.lineTo(40, 40);
    path.lineTo(32, 60);
    path.lineTo(24, 40);
    path.lineTo(4, 32);
    path.lineTo(24, 24);
    path.closeSubpath();
    QLinearGradient g(10, 4, 52, 60);
    g.setColorAt(0, QColor("#b2e6e7"));
    g.setColorAt(1, QColor("#287d97"));
    p.setBrush(g);
    p.setPen(QPen(QColor("#567d8a"), 2));
    p.drawPath(path);
    p.setPen(QPen(QColor("#f2dfaa"), 2));
    p.setBrush(QColor("#fbfaf0"));
    p.drawEllipse(QPointF(32, 32), 7, 7);
    return QIcon(pix);
}
static QWidget *gallery(ElaWindow *window) {
    auto *root = new QWidget;
    auto *layout = column(root);
    layout->setContentsMargins(24, 16, 24, 20);
    layout->setSpacing(16);
    auto *heading = new QHBoxLayout;
    auto *titles = new QVBoxLayout;
    titles->setSpacing(4);
    titles->addWidget(text("Skybound · 向天空启航", 28, true));
    titles->addWidget(text("ElaWidgetTools · C++17 · Qt Widgets · Dawn & Dusk", 12));
    heading->addLayout(titles, 1);
    auto *mode = button("切换明暗");
    QObject::connect(mode, &QPushButton::clicked, root, [] {
        ElaSkybound::setMode(ElaSkybound::mode() == ElaSkybound::Mode::Dawn
                                 ? ElaSkybound::Mode::Dusk
                                 : ElaSkybound::Mode::Dawn);
    });
    heading->addWidget(mode);
    layout->addLayout(heading);
    auto *tabs = new ElaTabBar;
    tabs->setTabSize({210, 38});
    tabs->setExpanding(false);
    tabs->setTabsClosable(true);
    tabs->setMovable(true);
    tabs->addTab("组件总览");
    tabs->addTab("书签与收藏");
    tabs->addTab("浏览器设置");
    tabs->setCurrentIndex(0);
    QObject::connect(tabs, &QTabBar::tabCloseRequested, tabs, &QTabBar::removeTab);
    layout->addWidget(tabs);
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(18);
    grid->setVerticalSpacing(18);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(2, 1);
    layout->addLayout(grid, 1);
    auto *actions = card("01  按钮与操作");
    auto *a = qobject_cast<QVBoxLayout *>(actions->layout());
    auto *row = new QHBoxLayout;
    row->setSpacing(10);
    row->addWidget(button("开始冒险", true));
    row->addWidget(button("普通按钮"));
    a->addLayout(row);
    row = new QHBoxLayout;
    auto *selected = button("已选中");
    selected->setCheckable(true);
    selected->setChecked(true);
    row->addWidget(selected);
    auto *disabled = button("暂不可用");
    disabled->setEnabled(false);
    row->addWidget(disabled);
    a->addLayout(row);
    row = new QHBoxLayout;
    const ElaIconType::IconName icons[] = {ElaIconType::ArrowLeft, ElaIconType::ArrowRotateRight,
                                           ElaIconType::House, ElaIconType::Star,
                                           ElaIconType::Gear};
    const QStringList names = {"后退", "刷新", "主页", "收藏", "设置"};
    for (int i = 0; i < 5; ++i) {
        auto *icon = new ElaToolButton;
        icon->setElaIcon(icons[i]);
        icon->setFixedSize(38, 36);
        icon->setBorderRadius(6);
        icon->setIsTransparent(false);
        icon->setToolTip(names[i]);
        row->addWidget(icon);
    }
    row->addStretch();
    a->addLayout(row);
    a->addStretch();
    a->addWidget(text("正常 / 悬停 / 按下 / 选中 / 禁用 / 键盘焦点", 11));
    grid->addWidget(actions, 0, 0);
    auto *inputs = card("02  输入与选择");
    a = qobject_cast<QVBoxLayout *>(inputs->layout());
    auto *edit = new ElaLineEdit;
    edit->setPlaceholderText("搜索书签、功能或插件…");
    edit->setFixedHeight(34);
    edit->setIsClearButtonEnable(true);
    field(a, "搜索", edit);
    auto *combo = new ElaComboBox;
    combo->addItems({"天空蓝 · Skybound", "象牙白 · Ivory", "深海蓝 · Dusk"});
    combo->setFixedHeight(34);
    field(a, "外观预设", combo);
    a->addStretch();
    grid->addWidget(inputs, 0, 1);
    auto *choices = card("03  选项与开关");
    a = qobject_cast<QVBoxLayout *>(choices->layout());
    auto *check = new ElaCheckBox("启动时恢复上次会话");
    check->setChecked(true);
    a->addWidget(check);
    a->addWidget(new ElaCheckBox("隐藏不常用的工具按钮"));
    row = new QHBoxLayout;
    row->addWidget(text("显示书签栏"));
    row->addStretch();
    auto *toggle = new ElaToggleSwitch;
    toggle->setIsToggled(true);
    toggle->setAccessibleName("显示书签栏");
    row->addWidget(toggle);
    a->addLayout(row);
    row = new QHBoxLayout;
    auto *rb1 = new ElaRadioButton("浅色");
    auto *rb2 = new ElaRadioButton("深色");
    auto *group = new QButtonGroup(choices);
    group->addButton(rb1);
    group->addButton(rb2);
    rb1->setChecked(true);
    row->addWidget(rb1);
    row->addWidget(rb2);
    row->addStretch();
    a->addLayout(row);
    a->addStretch();
    grid->addWidget(choices, 0, 2);
    auto *stats = card("04  航行信息");
    a = qobject_cast<QVBoxLayout *>(stats->layout());
    row = new QHBoxLayout;
    row->addWidget(text("Grancypher", 20, true));
    row->addStretch();
    row->addWidget(text("Rank 180", 14, true));
    a->addLayout(row);
    const QStringList statNames = {"Rank 经验", "职业等级", "行动点数"};
    int values[] = {68, 84, 42};
    for (int i = 0; i < 3; ++i) {
        row = new QHBoxLayout;
        row->addWidget(text(statNames[i], 12));
        row->addStretch();
        row->addWidget(text(QString::number(values[i]) + " / 100", 12));
        a->addLayout(row);
        auto *progress = new ElaProgressBar;
        progress->setTextVisible(false);
        progress->setRange(0, 100);
        progress->setValue(values[i]);
        progress->setFixedHeight(12);
        a->addWidget(progress);
    }
    a->addStretch();
    grid->addWidget(stats, 1, 0);
    auto *adjustment = card("05  滑块与状态");
    a = qobject_cast<QVBoxLayout *>(adjustment->layout());
    row = new QHBoxLayout;
    row->addWidget(text("页面缩放"));
    row->addStretch();
    auto *percent = text("100%", 15, true);
    row->addWidget(percent);
    a->addLayout(row);
    auto *slider = new ElaSlider(Qt::Horizontal);
    slider->setRange(50, 150);
    slider->setValue(100);
    QObject::connect(slider, &QSlider::valueChanged, percent,
                     [percent](int v) { percent->setText(QString::number(v) + "%"); });
    a->addWidget(slider);
    a->addWidget(text("资源同步", 12));
    auto *p = new ElaProgressBar;
    p->setRange(0, 100);
    p->setValue(76);
    p->setFixedHeight(28);
    a->addWidget(p);
    row = new QHBoxLayout;
    for (const auto &state : QStringList{"<font color=\"#3b9778\">●</font> 已连接",
                                         "<font color=\"#348cac\">●</font> 同步中",
                                         "<font color=\"#bd914c\">●</font> 待处理"})
        row->addWidget(new QLabel(state));
    a->addLayout(row);
    a->addStretch();
    grid->addWidget(adjustment, 1, 1);
    auto *scrolling = card("06  列表与滚动条");
    a = qobject_cast<QVBoxLayout *>(scrolling->layout());
    auto *scroll = new ElaScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumHeight(158);
    auto *items = new QWidget;
    auto *list = column(items);
    list->setContentsMargins(8, 3, 14, 4);
    list->setSpacing(18);
    for (int i = 0; i < 12; ++i) {
        row = new QHBoxLayout;
        row->addWidget(text(
            QString("%1  航海日志 / 第 %2 次冒险").arg(i + 1, 2, 10, QChar('0')).arg(i + 1), 12));
        row->addStretch();
        list->addLayout(row);
    }
    scroll->setWidget(items);
    a->addWidget(scroll);
    grid->addWidget(scrolling, 1, 2);
    auto *menus = card("07  菜单与对话框");
    a = qobject_cast<QVBoxLayout *>(menus->layout());
    a->addWidget(text("沿用 Ela 的弹出层与原生信号接口", 12));
    row = new QHBoxLayout;
    auto *menuButton = button("打开菜单");
    auto *dialogButton = button("打开对话框", true);
    row->addWidget(menuButton);
    row->addWidget(dialogButton);
    a->addLayout(row);
    a->addStretch();
    auto *menu = new ElaMenu(root);
    menu->addElaIconAction(ElaIconType::Star, "收藏当前页面");
    menu->addElaIconAction(ElaIconType::Gear, "浏览器设置");
    menu->addSeparator();
    menu->addAction("关于 Skybound");
    QObject::connect(menuButton, &QPushButton::clicked, menu, [menu, menuButton] {
        menu->popup(menuButton->mapToGlobal(QPoint(0, menuButton->height() + 5)));
    });
    QObject::connect(dialogButton, &QPushButton::clicked, root, [window] {
        auto *d = new ElaContentDialog(window);
        d->setAttribute(Qt::WA_DeleteOnClose);
        d->setWindowTitle("保存外观设置");
        auto *body = new QWidget;
        auto *l = column(body);
        l->setContentsMargins(24, 20, 24, 20);
        l->addWidget(text("准备启航", 23, true));
        l->addWidget(text("将 Skybound 主题应用到当前浏览器。", 14));
        d->setCentralWidget(body);
        d->setLeftButtonText("取消");
        d->setMiddleButtonText("稍后");
        d->setRightButtonText("应用");
        d->show();
    });
    grid->addWidget(menus, 2, 0);
    auto *note = card("08  统一的桌面语言");
    a = qobject_cast<QVBoxLayout *>(note->layout());
    a->addWidget(text("保留 Fluent 的秩序，加入天空与航海的气息。", 17, true));
    a->addWidget(text("细金属边框、轻渐变与天青色强调，统一覆盖标题栏、标签页和常用控件。", 12));
    a->addWidget(text("所有边框实时矢量绘制；支持系统缩放，无截图抠图和硬边透明蒙版。", 12));
    a->addStretch();
    grid->addWidget(note, 2, 1, 1, 2);
    row = new QHBoxLayout;
    row->addWidget(text("ELASKYBOUND  /  C++17 · Qt Widgets", 11));
    row->addStretch();
    row->addWidget(text("DAWN & DUSK     ·     1.2.0", 11));
    layout->addLayout(row);
    return root;
}
static QWidget *browser() {
    auto *root = new QWidget;
    auto *l = column(root);
    l->setContentsMargins(12, 8, 12, 12);
    l->setSpacing(8);
    auto *tabs = new ElaTabBar;
    tabs->setExpanding(false);
    tabs->setTabSize({210, 36});
    tabs->setMovable(true);
    tabs->setTabsClosable(true);
    tabs->addTab("碧蓝幻想");
    tabs->addTab("骑空团 Wiki");
    tabs->addTab("书签");
    QObject::connect(tabs, &QTabBar::tabCloseRequested, tabs, &QTabBar::removeTab);
    l->addWidget(tabs);
    auto *row = new QHBoxLayout;
    row->setSpacing(7);
    for (const auto &title : QStringList{"后退", "刷新", "主页", "书签", "插件"}) {
        auto *b = button(title);
        b->setMinimumWidth(64);
        b->setFixedHeight(32);
        row->addWidget(b);
    }
    row->addStretch();
    auto *theme = button("明暗主题");
    QObject::connect(theme, &QPushButton::clicked, root, [] {
        ElaSkybound::setMode(ElaSkybound::mode() == ElaSkybound::Mode::Dawn
                                 ? ElaSkybound::Mode::Dusk
                                 : ElaSkybound::Mode::Dawn);
    });
    row->addWidget(theme);
    l->addLayout(row);
    auto *body = new QHBoxLayout;
    body->setSpacing(12);
    auto *side = card("航行面板");
    side->setFixedWidth(224);
    auto *sl = qobject_cast<QVBoxLayout *>(side->layout());
    sl->addWidget(text("Grancypher", 21, true));
    sl->addWidget(text("Rank 180  ·  Djeeta", 13));
    auto *progress = new ElaProgressBar;
    progress->setRange(0, 100);
    progress->setValue(68);
    sl->addWidget(progress);
    for (const auto &title :
         QStringList{"碧蓝幻想", "任务与活动", "书签与收藏", "插件管理", "浏览器设置"})
        sl->addWidget(button(title));
    sl->addStretch();
    sl->addWidget(text("Ready to sail", 12));
    body->addWidget(side);
    auto *content = new Panel;
    auto *cl = column(content);
    cl->setAlignment(Qt::AlignCenter);
    auto *title = text("翱翔天际的幻想浏览器", 32, true);
    title->setAlignment(Qt::AlignCenter);
    cl->addWidget(title);
    auto *caption = text("游戏视图接入区域", 15);
    caption->setAlignment(Qt::AlignCenter);
    cl->addWidget(caption);
    auto *hint = text("在此嵌入你的 CEF / WebView 控件", 12);
    hint->setAlignment(Qt::AlignCenter);
    cl->addWidget(hint);
    body->addWidget(content, 1);
    l->addLayout(body, 1);
    return root;
}
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QCoreApplication::setApplicationName("ElaSkybound");
    QCommandLineParser args;
    args.addHelpOption();
    args.addOption({"dark", "Dusk theme"});
    args.addOption({"browser", "Browser shell example"});
    args.addOption({"screenshot", "Save rendered example and quit", "path"});
    args.addOption({"menu", "Show menu in capture"});
    args.addOption({"titlebar", "Capture only the title bar"});
    args.process(app);
    ElaSkybound::install(app,
                         args.isSet("dark") ? ElaSkybound::Mode::Dusk : ElaSkybound::Mode::Dawn);
    ElaWindow window;
    window.setWindowTitle("Grancypher");
    window.setWindowIcon(appIcon());
    window.setAppBarHeight(44);
    window.setIsNavigationBarEnable(false);
    window.setIsCentralStackedWidgetTransparent(true);
    window.setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                                ElaAppBarType::MaximizeButtonHint | ElaAppBarType::CloseButtonHint |
                                ElaAppBarType::StayTopButtonHint);
    window.addCentralWidget(args.isSet("browser") ? browser() : gallery(&window));
    ElaActionCommander::getInstance()->setIsMessageDisplayEnable(false);
    window.setStackSwitchMode(ElaWindowType::None);
    window.setCurrentStackIndex(1);
    window.resize(args.isSet("browser") ? 1200 : 1260, args.isSet("browser") ? 780 : 990);
    window.show();
    if (args.isSet("screenshot"))
        QTimer::singleShot(900, &window, [&] {
            if (args.isSet("menu")) {
                auto *m = window.findChild<ElaMenu *>();
                if (m)
                    m->popup(window.mapToGlobal(QPoint(66, window.height() - 220)));
            }
            QTimer::singleShot(550, &window, [&] {
                QWidget *target = args.isSet("menu") ? QApplication::activePopupWidget() : &window;
                if (args.isSet("titlebar")) target = window.findChild<ElaAppBar*>();
                const bool ok = target && target->grab().save(args.value("screenshot"));
                app.exit(ok ? 0 : 2);
            });
        });
    return app.exec();
}
