#include "demo_helpers.h"
#include <QButtonGroup>
#include <QMenu>
#include <QSlider>
#include <QSpinBox>
class Gallery : public QWidget {
  public:
    Button *showWindowButton = nullptr;
    Gallery() {
        setWindowTitle("Skybound UI • component atelier");
        resize(1420, 1166);
        setMinimumSize(1200, 1100);
        auto outer = new QVBoxLayout(this);
        outer->setContentsMargins(24, 18, 24, 20);
        outer->setSpacing(14);
        auto heading = new QHBoxLayout;
        auto words = new QVBoxLayout;
        auto title = new QLabel("Skybound Atelier");
        title->setStyleSheet(
            "font-family:Georgia;font-size:34px;color:#ece7d5;background:transparent;");
        words->addWidget(title);
        words->addWidget(
            note("GRANBLUE FANTASY STEAM–INSPIRED  /  NATIVE C++ COMPONENTS", nullptr, true));
        heading->addLayout(words, 1);
        heading->addStretch();
        auto badge = new Badge("VECTOR CRAFTED", Accent::Gold);
        badge->setFixedSize(151, 28);
        heading->addWidget(badge);
        outer->addLayout(heading);
        auto body = new QHBoxLayout;
        body->setSpacing(14);
        auto sidebar = new QVBoxLayout;
        sidebar->setSpacing(12);
        auto stats = statsPanel();
        stats->setFixedWidth(278);
        sidebar->addWidget(stats, 1);
        auto account = new Panel("Resources");
        account->setFixedSize(278, 143);
        auto al = inside(account);
        al->addWidget(new StatRow("Prisms", "40,395", Accent::Azure));
        al->addWidget(new StatRow("Cerulean stones", "128", Accent::Gold));
        sidebar->addWidget(account);
        body->addLayout(sidebar);
        auto main = new QVBoxLayout;
        main->setSpacing(12);
        auto tabsPanel = new Panel("Window title bar & tabs");
        tabsPanel->setFixedHeight(174);
        auto chrome = inside(tabsPanel);
        auto titleBar = new TitleBar;
        titleBar->setTitle("GranCypher  ·  The Edgelands");
        titleBar->setTitleIcon(demoWindowIcon());
        chrome->addWidget(titleBar);
        auto tabsRow = new QHBoxLayout;
        chrome->addLayout(tabsRow);
        connect(titleBar, &TitleBar::minimizeRequested, titleBar,
                [titleBar] { titleBar->setTitle("Preview  ·  minimize requested"); });
        connect(titleBar, &TitleBar::maximizeRequested, titleBar,
                [titleBar] { titleBar->setTitle("Preview  ·  maximize requested"); });
        connect(titleBar, &TitleBar::closeRequested, titleBar,
                [titleBar] { titleBar->setTitle("Preview  ·  close requested"); });
        tabsRow->setContentsMargins(0, 0, 0, 0);
        tabsRow->setSpacing(8);
        auto tabs = new TabBar;
        tabs->addTab("The Edgelands");
        tabs->addTab("Party");
        tabs->addTab("Journal");
        tabs->setCurrentIndex(0);
        connect(tabs, &QTabBar::tabCloseRequested, tabs, [tabs](int i) { tabs->removeTab(i); });
        tabsRow->addWidget(tabs, 1);
        auto add = new Button;
        add->setGlyph(Icon::Plus);
        add->setFixedSize(38, 38);
        tabsRow->addWidget(add);
        connect(add, &QAbstractButton::clicked, tabs,
                [tabs] { tabs->setCurrentIndex(tabs->addTab("New tab")); });
        main->addWidget(tabsPanel);
        auto states = new Panel("Command buttons");
        states->setFixedHeight(172);
        auto sl = inside(states);
        auto statesRow = new QHBoxLayout;
        statesRow->setSpacing(13);
        int index = 0;
        for (auto state : {VisualState::Rest, VisualState::Hover, VisualState::Pressed,
                           VisualState::Selected, VisualState::Disabled}) {
            auto col = new QVBoxLayout;
            col->setSpacing(3);
            auto label =
                note(QStringList{"DEFAULT", "HOVER", "PRESSED", "SELECTED", "DISABLED"}[index]);
            label->setAlignment(Qt::AlignCenter);
            col->addWidget(label);
            auto b = new Button("Confirm");
            b->setPreviewState(state);
            b->setGlyph(Icon::Check);
            b->setFixedHeight(43);
            col->addWidget(b);
            statesRow->addLayout(col);
            index++;
        }
        sl->addLayout(statesRow);
        sl->addWidget(
            note("Faceted blue glass, restrained highlights, silver bezels and warm lettering."));
        main->addWidget(states);
        auto form = new Panel("Inputs & selections");
        form->setFixedHeight(214);
        auto fl = inside(form);
        auto formRow = new QHBoxLayout;
        auto search = new LineEdit;
        search->setSearchVisible(true);
        search->setPlaceholderText("Search the skies…");
        search->setAccessibleName("Search");
        formRow->addWidget(search, 2);
        auto input = new LineEdit;
        input->setText("GranCypher");
        input->setAccessibleName("Name");
        formRow->addWidget(input, 1);
        auto combo = new ComboBox;
        combo->addItems({"Azure theme", "Silver theme", "Bronze accents"});
        formRow->addWidget(combo, 1);
        fl->addLayout(formRow);
        auto choices = new QHBoxLayout;
        auto check = new CheckBox("Remember selection");
        check->setChecked(true);
        choices->addWidget(check);
        auto blank = new CheckBox("Compact mode");
        choices->addWidget(blank);
        auto group = new QButtonGroup(form);
        auto radioA = new RadioButton("Classic");
        auto radioB = new RadioButton("Wide");
        group->addButton(radioA);
        group->addButton(radioB);
        radioA->setChecked(true);
        choices->addWidget(radioA);
        choices->addWidget(radioB);
        choices->addStretch();
        choices->addWidget(note("Sound"));
        auto toggle = new Toggle;
        toggle->setChecked(true);
        toggle->setFixedSize(toggle->sizeHint());
        choices->addWidget(toggle);
        fl->addLayout(choices);
        auto variants = new QHBoxLayout;
        auto metal = new Button("Settings");
        metal->setVariant(ButtonVariant::Metal);
        metal->setGlyph(Icon::Settings);
        variants->addWidget(metal);
        auto danger = new Button("Remove");
        danger->setVariant(ButtonVariant::Danger);
        danger->setGlyph(Icon::Close);
        variants->addWidget(danger);
        auto pop = new Button("Open window");
        showWindowButton = pop;
        pop->setGlyph(Icon::Folder);
        variants->addWidget(pop);
        auto status = new Badge("CONNECTED", Accent::Success);
        status->setFixedSize(112, 25);
        variants->addStretch();
        variants->addWidget(status);
        fl->addLayout(variants);
        main->addWidget(form);
        auto bottom = new QHBoxLayout;
        bottom->setSpacing(12);
        auto instruments = new Panel("Navigation & indicators");
        auto il = inside(instruments);
        auto nav = new QHBoxLayout;
        nav->setSpacing(10);
        for (auto item : QList<QPair<QString, Icon>>{{"Back", Icon::Back},
                                                     {"Reload", Icon::Reload},
                                                     {"Home", Icon::Home},
                                                     {"Menu", Icon::Menu}}) {
            auto b = new Button(item.first);
            b->setVariant(ButtonVariant::Navigation);
            b->setGlyph(item.second);
            b->setFixedSize(76, 62);
            nav->addWidget(b);
        }
        nav->addStretch();
        il->addLayout(nav);
        il->addWidget(new Separator);
        il->addWidget(note("RANK PROGRESS"));
        auto rank = new ProgressBar(Accent::Gold);
        rank->setValue(73);
        rank->setFixedHeight(15);
        il->addWidget(rank);
        il->addWidget(note("FOCUS & RESOURCES"));
        auto mana = new ProgressBar(Accent::Azure);
        mana->setValue(52);
        mana->setFixedHeight(15);
        il->addWidget(mana);
        auto slider = new QSlider(Qt::Horizontal);
        slider->setValue(62);
        slider->setAccessibleName("Volume");
        il->addSpacing(6);
        il->addWidget(slider);
        il->addStretch();
        bottom->addWidget(instruments, 3);
        auto scrollPanel = new Panel("Scrollbars");
        auto spl = inside(scrollPanel);
        auto scroll = new QScrollArea;
        scroll->setWidgetResizable(true);
        scroll->setVerticalScrollBar(new ScrollBar(Qt::Vertical));
        auto list = new QWidget;
        auto listLayout = new QVBoxLayout(list);
        listLayout->setContentsMargins(0, 0, 8, 0);
        listLayout->setSpacing(7);
        for (int i = 0; i < 16; i++)
            listLayout->addWidget(new StatRow(QString("Entry %1").arg(i + 1),
                                              QString::number((i + 1) * 240),
                                              i % 2 ? Accent::Azure : Accent::Gold));
        scroll->setWidget(list);
        spl->addWidget(scroll);
        auto horizontal = new ScrollBar(Qt::Horizontal);
        horizontal->setRange(0, 100);
        horizontal->setPageStep(32);
        horizontal->setValue(24);
        horizontal->setAccessibleName("Horizontal scrollbar");
        spl->addWidget(horizontal);
        spl->addWidget(note("Silver track · cyan hover · gold press"));
        bottom->addWidget(scrollPanel, 2);
        main->addLayout(bottom, 1);
        body->addLayout(main, 1);
        outer->addLayout(body, 1);
        outer->addWidget(navigationBar());
        auto footer = new QHBoxLayout;
        footer->addWidget(note("SKYBOUND UI  /  01", nullptr, true));
        footer->addStretch();
        auto footerNote = note(
            "Native interaction. Continuous vector edges. Calm visual hierarchy.", nullptr, true);
        footerNote->setWordWrap(false);
        footer->addWidget(footerNote);
        outer->addLayout(footer);
        auto popup = new Popover("A skyfarer’s window", this);
        popup->resize(400, 240);
        auto pl = inside(popup);
        pl->addWidget(note("Ivory parchment, silver corner work and a subtle blue gem. This is a "
                           "real Qt popup with working controls."));
        auto close = new Button("Close");
        close->setGlyph(Icon::Check);
        pl->addWidget(close);
        connect(close, &QAbstractButton::clicked, popup, &QWidget::close);
        connect(pop, &QAbstractButton::clicked, this, [this, popup] {
            popup->openAt(mapToGlobal(QPoint(width() / 2 - 200, height() / 2 - 120)));
        });
        connect(metal, &QAbstractButton::clicked, this, [metal] {
            auto menu = new QMenu(metal);
            menu->addAction("Appearance");
            menu->addAction("Sound");
            menu->addSeparator();
            menu->addAction("Close menu");
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(metal->mapToGlobal(QPoint(0, metal->height())));
        });
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        paintCanvas(p, rect());
    }
};
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    install(app);
    Gallery g;
    g.setFocusPolicy(Qt::StrongFocus);
    g.show();
    g.setFocus();
    if (app.arguments().contains("--popup"))
        QTimer::singleShot(50, &g, [&g] { g.showWindowButton->click(); });
    screenshotArguments(app, g);
    return app.exec();
}
