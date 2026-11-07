#include <GranCypherUI/GranCypherUI.h>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QProgressBar>
#include <QRadioButton>
#include <QSlider>
#include <QTimer>
using namespace GranCypher;
class Gallery : public QWidget {
  public:
    Gallery() {
        setWindowTitle("GranCypher • live C++ component gallery");
        resize(1448, 1086);
        panel({15, 85, 702, 404}, "浏览器窗口预览");
        panel({726, 84, 708, 406}, "基础框架（九宫格素材）");
        panel({15, 496, 770, 175}, "地址栏");
        panel({792, 496, 642, 175}, "书签按钮（紧凑）");
        panel({15, 678, 415, 120}, "图标按钮（仅图标）");
        panel({438, 678, 584, 120}, "窗口控制按钮");
        panel({1030, 678, 404, 120}, "社交媒体按钮（示例）");
        panel({15, 805, 704, 120}, "功能按钮");
        panel({726, 805, 708, 120}, "标签页样式（示例）");
        panel({15, 932, 939, 76}, "小型控件");
        panel({960, 932, 226, 76}, "分隔线与装饰");
        panel({1192, 932, 242, 146}, "小徽章 / 提示");
        panel({15, 1013, 649, 65}, "进度与滑块");
        panel({671, 1013, 516, 65}, "状态指示");
        surf(SurfaceKind::Window, {26, 124, 679, 346});
        int x = 604;
        for (auto i : {Icon::Minimize, Icon::Maximize, Icon::Close}) {
            auto b = button(i, {x, 129, 30, 26});
            if (i == Icon::Close)
                b->setKind(ButtonKind::Close);
            x += 30;
        }
        label("标题栏背景", 746, 121);
        surf(SurfaceKind::TitleBar, {741, 142, 681, 46});
        label("书签栏背景（分段）", 746, 195);
        surf(SurfaceKind::BookmarkBar, {741, 217, 681, 46});
        label("书签栏背景（纯色）", 746, 271);
        surf(SurfaceKind::PlainBookmarkBar, {741, 293, 681, 45});
        label("工具栏背景", 746, 354);
        surf(SurfaceKind::Toolbar, {740, 378, 247, 82});
        label("弹出框背景", 1008, 354);
        surf(SurfaceKind::Popup, {1005, 378, 213, 82});
        label("菜单背景", 1240, 354);
        surf(SurfaceKind::Menu, {1238, 378, 182, 82});
        int n = 0;
        for (auto s : {State::Normal, State::Pressed, State::Hover, State::Checked}) {
            int xx = n % 2 ? 405 : 31, yy = n / 2 ? 623 : 554;
            label(QStringList{"默认状态", "聚焦状态", "悬停状态", "输入中"}[n], xx, yy - 21);
            auto e = new LineEdit(this);
            e->setGeometry(xx, yy, 360, 41);
            e->setPreviewState(s);
            if (n == 3)
                e->setText("GranCypher");
            ++n;
        }
        n = 0;
        for (auto s : {State::Normal, State::Hover, State::Checked}) {
            int xx = 813 + n * 207;
            label(QStringList{"默认", "悬停", "选中"}[n], xx, 548);
            auto b = button(Icon::Star, {xx, 569, 180, 51}, s);
            b->setKind(ButtonKind::Bookmark);
            b->setText("Grancypher");
            b->setCheckable(true);
            ++n;
        }
        n = 0;
        for (auto s :
             {State::Normal, State::Hover, State::Pressed, State::Checked, State::Disabled}) {
            int xx = 44 + n * 75;
            label(QStringList{"默认", "悬停", "按下", "选中", "禁用"}[n], xx + 12, 715, 55);
            button(Icon::Star, {xx, 735, 58, 55}, s);
            ++n;
        }
        QList<Icon> controls{Icon::Minimize, Icon::Maximize, Icon::Restore,
                             Icon::Close,    Icon::Close,    Icon::Close};
        n = 0;
        for (auto i : controls) {
            int xx = 460 + n * 91;
            label(QStringList{"最小化", "最大化", "还原", "关闭·默认", "关闭·悬停", "关闭·按下"}[n],
                  xx, 715, 90);
            auto b = button(i, {xx, 735, 64, 54},
                            n == 4   ? State::Hover
                            : n == 5 ? State::Pressed
                                     : State::Normal);
            if (n >= 3)
                b->setKind(ButtonKind::Close);
            ++n;
        }
        n = 0;
        for (auto s : {State::Normal, State::Hover, State::Pressed, State::Disabled}) {
            auto b = button(Icon::Social, {1064 + n * 92, 735, 58, 55}, s);
            b->setKind(ButtonKind::Social);
            ++n;
        }
        n = 0;
        for (auto i : {Icon::Back, Icon::Forward, Icon::Refresh, Icon::Stop, Icon::Home,
                       Icon::StarOutline, Icon::History, Icon::Menu}) {
            int xx = 40 + n * 84;
            label(QStringList{"后退", "前进", "刷新", "停止", "主页", "书签", "历史", "菜单"}[n],
                  xx + 13, 842, 60);
            auto b = button(i, {xx, 859, 58, 56});
            b->setToolTip(
                QStringList{"后退", "前进", "刷新", "停止", "主页", "书签", "历史", "菜单"}[n]);
            if (i == Icon::Forward)
                b->setEnabled(false);
            ++n;
        }
        auto tabs = new TabBar(this);
        tabs->setGeometry(740, 879, 540, 42);
        tabs->addTab("普通标签");
        tabs->addTab("选中标签");
        tabs->addTab("悬停标签");
        tabs->setCurrentIndex(1);
        QObject::connect(tabs, &QTabBar::tabCloseRequested, tabs,
                         [tabs](int i) { tabs->removeTab(i); });
        auto add = button(Icon::Plus, {1273, 878, 105, 45});
        add->setKind(ButtonKind::NewTab);
        QObject::connect(add, &QAbstractButton::clicked, tabs,
                         [tabs] { tabs->setCurrentIndex(tabs->addTab("新标签")); });
        auto combo = new QComboBox(this);
        combo->addItems({"下拉框", "选项一", "选项二"});
        combo->setGeometry(38, 977, 92, 25);
        auto input = new LineEdit(this);
        input->setSearchIconVisible(false);
        input->setGeometry(145, 977, 130, 25);
        input->setCompact(true);
        auto search = new LineEdit(this);
        search->setGeometry(438, 977, 132, 25);
        search->setCompact(true);
        auto focus = new LineEdit(this);
        focus->setGeometry(285, 977, 142, 25);
        focus->setCompact(true);
        focus->setSearchIconVisible(false);
        focus->setPreviewState(State::Pressed);
        auto cb = new QCheckBox(this);
        cb->setGeometry(600, 979, 22, 22);
        auto cb2 = new QCheckBox(this);
        cb2->setGeometry(674, 979, 22, 22);
        cb2->setChecked(true);
        auto r1 = new QRadioButton(this);
        r1->setGeometry(748, 979, 22, 22);
        auto r2 = new QRadioButton(this);
        r2->setGeometry(820, 979, 22, 22);
        r2->setChecked(true);
        auto sw = new Switch(this);
        sw->setGeometry(890, 979, 38, 22);
        label("输入框", 150, 957, 100);
        label("输入框（聚焦）", 290, 957, 130);
        label("搜索框", 444, 957, 100);
        label("复选框（关/开）", 584, 957, 120);
        label("单选框（关/开）", 730, 957, 130);
        label("开关", 884, 957, 55);
        auto h = new QFrame(this);
        h->setGeometry(978, 982, 108, 1);
        h->setStyleSheet("background:#b6d0e4");
        auto v = new QFrame(this);
        v->setGeometry(1130, 978, 1, 22);
        v->setStyleSheet("background:#a0bdd4");
        auto badge = surf(SurfaceKind::Badge, {1214, 1008, 71, 39});
        auto bl = new QLabel("NEW", badge);
        bl->setGeometry(0, 0, 71, 36);
        bl->setAlignment(Qt::AlignCenter);
        bl->setStyleSheet("color:#008af5");
        surf(SurfaceKind::Tooltip, {1318, 1002, 105, 58});
        auto progress = new QProgressBar(this);
        progress->setRange(0, 100);
        progress->setValue(64);
        progress->setTextVisible(false);
        progress->setGeometry(200, 1061, 140, 8);
        auto empty = new QProgressBar(this);
        empty->setValue(0);
        empty->setTextVisible(false);
        empty->setGeometry(34, 1061, 124, 8);
        auto sl = new QSlider(Qt::Horizontal, this);
        sl->setGeometry(380, 1053, 180, 23);
        sl->setValue(20);
        label("进度轨道                       进度填充                         滑块轨道 / 拖动滑块",
              32, 1037, 600);
        int idx = 0;
        for (auto c : {"#29adf1", "#4cbb6d", "#ffae37", "#f16874"}) {
            auto dot = new QLabel(this);
            dot->setGeometry(725 + idx * 98, 1051, 10, 10);
            dot->setStyleSheet(QString("background:%1;border-radius:5px;").arg(c));
            label(QStringList{"信息", "成功", "警告", "错误"}[idx], 741 + idx * 98, 1045, 55);
            idx++;
        }
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(), QColor("#f8fcff"));
        p.drawPixmap(QRect(0, 0, 1448, 82), QPixmap(":/grancypher/atlas_header.png"));
    }

  private:
    void label(const QString &s, int x, int y, int w = 260) {
        auto l = new QLabel(s, this);
        l->setGeometry(x, y, w, 22);
        l->setFont(QFont("Microsoft YaHei", 9));
    }
    void panel(QRect r, const QString &title) {
        auto f = new QFrame(this);
        f->setGeometry(r);
        f->setStyleSheet(
            "QFrame {background:transparent;border:1px solid #b6dbf1;border-radius:6px;}");
        auto l = new QLabel("✧  " + title, this);
        l->setGeometry(r.x() + 16, r.y() + 3, r.width() - 32, 28);
        l->setStyleSheet("font-weight:600;font-size:15px;letter-spacing:1px;color:#215589;");
        auto line = new QFrame(this);
        line->setGeometry(r.x() + 1, r.y() + 30, r.width() - 2, 1);
        line->setStyleSheet("background:#cee3f0;");
    }
    Surface *surf(SurfaceKind k, QRect r) {
        auto s = new Surface(k, this);
        s->setGeometry(r);
        return s;
    }
    Button *button(Icon i, QRect r, State s = State::Automatic) {
        auto b = new Button(i, this);
        b->setGeometry(r);
        b->setPreviewState(s);
        return b;
    }
};
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);
    Gallery g;
    g.setFocusPolicy(Qt::StrongFocus);
    g.show();
    g.setFocus();
    QStringList a = app.arguments();
    int p = a.indexOf("--screenshot");
    if (p >= 0 && p + 1 < a.size()) {
        QTimer::singleShot(150, &g, [&] {
            g.grab().save(a[p + 1]);
            app.quit();
        });
    }
    return app.exec();
}
