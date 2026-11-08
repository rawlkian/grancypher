#include "grancypher/host/welcome_window.h"
#include "grancypher/host/shell_dialog.h"
#include "grancypher/host/ui_localization.h"
#include "grancypher/host/host_log.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "grancypher/host/popup_combo_box.h"
#include <ElaLineEdit.h>
#include <ElaPushButton.h>
#include <ElaToggleSwitch.h>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QPropertyAnimation>
#include <QtCore/QTemporaryFile>
#include <QtCore/QTimer>
#include <QtCore/QProcess>
#include <QtGui/QPainterPath>
#include <QtGui/QScreen>
#include <QtGui/QShowEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QGraphicsOpacityEffect>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QVBoxLayout>
#include <cmath>

namespace grancypher {
namespace {
QString PathText(const base::FilePath& path) { return QDir::toNativeSeparators(QString::fromStdWString(path.value())); }
QString NormalPath(const QString& path) {
  const QString canonical = QFileInfo(path).canonicalFilePath();
  return QDir::cleanPath(canonical.isEmpty() ? QFileInfo(path).absoluteFilePath() : canonical);
}
bool SamePath(const QString& a, const QString& b) { return NormalPath(a).compare(NormalPath(b), Qt::CaseInsensitive) == 0; }
QString WrappablePath(const QString& path) {
  QString text;int segment=0;
  for(const auto ch:path){text+=ch;if(ch=='\\'||ch=='/'||++segment>=24){text+=QChar(0x200b);segment=0;}}
  return text;
}

class VoyageArt : public QWidget {
 public:
  explicit VoyageArt(QWidget* parent) : QWidget(parent), timer_(this) {
    setMinimumWidth(220); setMaximumWidth(320);
    image_.load(QCoreApplication::applicationDirPath()+"/assets/welcome_sidebar.png");
    clock_.start(); timer_.setInterval(40);
    connect(&timer_, &QTimer::timeout, this, [this] { update(); });
    timer_.start();
  }
  void SetStep(int step) { step_ = step; update(); }
  void SetMotion(bool enabled) { motion_ = enabled; SetActive(isVisible() && window()->isActiveWindow()); update(); }
  void SetActive(bool active) { if (active && isVisible() && motion_) timer_.start(); else timer_.stop(); }
 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter p(this); p.setRenderHint(QPainter::Antialiasing);
    QLinearGradient sky(0, 0, width(), height());
    sky.setColorAt(0, QColor("#102942")); sky.setColorAt(.58, QColor("#22566e")); sky.setColorAt(1, QColor("#3c8591"));
    p.fillRect(rect(), sky);
    const double t = motion_ ? clock_.elapsed() / 1000.0 : 0;
    for (int i = 0; i < 22; ++i) {
      const qreal x = 20 + (i * 71 % std::max(1, width()-40));
      const qreal y = 25 + (i * 113 % std::max(1, height()-50));
      QColor color("#b7e3ef"); color.setAlphaF(.13 + .12 * (.5 + .5 * std::sin(t*.6+i)));
      p.setPen(Qt::NoPen); p.setBrush(color); p.drawEllipse(QPointF(x,y), i%3==0?1.7:1., i%3==0?1.7:1.);
    }
    if (!image_.isNull()) {
      p.setRenderHint(QPainter::SmoothPixmapTransform);
      const qreal scale=std::max(width()/qreal(image_.width()),height()/qreal(image_.height()))*1.025;
      const QSizeF size(image_.width()*scale,image_.height()*scale);
      const QPointF drift(motion_?std::sin(t*.12)*2:0,motion_?std::cos(t*.1)*3:0);
      p.drawPixmap(QRectF(QPointF((width()-size.width())/2,(height()-size.height())/2)+drift,size),image_,QRectF(image_.rect()));
      QLinearGradient shade(0,height()*.54,0,height());
      shade.setColorAt(0,QColor(12,35,64,0));shade.setColorAt(.55,QColor(12,35,64,100));shade.setColorAt(1,QColor(12,35,64,160));
      p.fillRect(QRectF(0,height()*.54,width(),height()*.46),shade);
    } else {
    p.setPen(QPen(QColor(160,220,232,25), 1)); p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(width()*.95, height()*.3), width()*.95, width()*.95);
    p.drawEllipse(QPointF(width()*.95, height()*.3), width()*.7, width()*.7);
    const qreal bob = std::sin(t*.8)*6;
    p.save(); p.translate(width()*.5, height()*.40+bob);
    QRadialGradient halo(0,0,125); halo.setColorAt(0,QColor(123,211,224,50)); halo.setColorAt(1,Qt::transparent);
    p.setPen(Qt::NoPen); p.setBrush(halo); p.drawEllipse(QRectF(-125,-125,250,250));
    // A code-native airship silhouette: no bitmap blur or external asset dependency.
    QPainterPath hull; hull.moveTo(-92,20); hull.cubicTo(-62,66,54,63,96,13); hull.cubicTo(45,36,-35,42,-92,20);
    p.setBrush(QColor("#a8d1db")); p.drawPath(hull);
    p.setPen(QPen(QColor("#d8edf1"),1.8));
    p.drawLine(QPointF(-10,-70),QPointF(-10,33)); p.drawLine(QPointF(40,-45),QPointF(40,29));
    QPainterPath sail; sail.moveTo(-14,-73); sail.cubicTo(-58,-42,-58,-17,-14,1); sail.closeSubpath();
    p.fillPath(sail,QColor("#e3eff0"));
    QPainterPath aft; aft.moveTo(36,-45); aft.cubicTo(4,-23,9,-2,36,9); aft.closeSubpath();
    p.fillPath(aft,QColor("#7fb7c8"));
    p.setPen(QPen(QColor(225,244,248,65),1));
    for(int i=0;i<3;++i) p.drawLine(QPointF(-112-i*5,47+i*11),QPointF(-35-i*9,47+i*11));
    p.restore();
    }
    QFont f;f.setFamilies({"Baskerville Old Face","Palatino Linotype","Georgia",
      "Noto Serif CJK SC","Source Han Serif SC","STSong","SimSun","Segoe UI Symbol"});
    f.setStyleHint(QFont::Serif);f.setPixelSize(12);f.setLetterSpacing(QFont::AbsoluteSpacing,2);
    p.setFont(f);p.setPen(QColor("#d8edf5"));
    p.drawText(QRect(20,28,width()-40,25),Qt::AlignCenter,"WELCOME ABOARD");
    f.setPixelSize(25);f.setLetterSpacing(QFont::AbsoluteSpacing,.3);f.setWeight(QFont::Bold);
    p.setFont(f);p.setPen(QColor("#f1f8f8"));
    p.drawText(QRect(18,height()-158,width()-36,44),Qt::AlignCenter,"Grancypher");
    const qreal start=(width()-144)/2.0;
    for(int i=0;i<4;++i) {
      p.setPen(QPen(QColor(184,224,231,70),1));
      if(i<3)p.drawLine(QPointF(start+i*48,height()-57),QPointF(start+(i+1)*48,height()-57));
      p.setBrush(i<=step_?QColor("#b9e5e9"):QColor("#315d71"));p.drawEllipse(QPointF(start+i*48,height()-57),i==step_?5:3,i==step_?5:3);
    }
  }
 private:
  QTimer timer_; QElapsedTimer clock_; QPixmap image_; bool motion_=true; int step_=0;
};

class WelcomeWindow : public ShellDialog {
 public:
  WelcomeWindow(QWidget* parent, AppSettings& settings, ProfileManager& profiles,
      std::string identity, bool first)
      : ShellDialog(parent), settings_(settings), original_(settings), profiles_(profiles),
        identity_(std::move(identity)), first_(first) {
    setObjectName("welcomeWindow"); setWindowTitle(Tr("Grancypher · 欢迎"));setProperty("_grancypher_i18n_windowTitle",QString::fromUtf8("Grancypher · 欢迎"));
    setWindowModality(Qt::ApplicationModal);setWindowFlag(Qt::WindowStaysOnTopHint, settings.window_always_on_top);
    const auto screen=parent?parent->screen():QGuiApplication::primaryScreen();
    const QRect work=screen?screen->availableGeometry():QRect(0,0,1200,800);
    QFont body_font;body_font.setFamilies({"Segoe UI", "Microsoft YaHei UI"});
    body_font.setPixelSize(13);setFont(body_font);
    setMinimumSize(std::min(680,work.width()-24),std::min(500,work.height()-24));
    resize(std::min(920,work.width()-40),std::min(640,work.height()-40));
    move(work.center()-rect().center());
    // ElaAppBar already reserves the title bar; avoid a second empty top band.
    auto* root=new QVBoxLayout(this);root->setContentsMargins(1,0,1,1);root->setSpacing(0);
    auto* body=new QHBoxLayout;body->setContentsMargins(0,0,0,0);body->setSpacing(0);root->addLayout(body);
    art_=new VoyageArt(this);body->addWidget(art_);
    auto* right=new QWidget(this);auto* column=new QVBoxLayout(right);column->setContentsMargins(30,22,30,22);column->setSpacing(10);body->addWidget(right,1);
    auto* top=new QHBoxLayout;step_label_=new QLabel(right);step_label_->setObjectName("welcomeStep");top->addWidget(step_label_);top->addStretch();
    language_=new PopupComboBox(right);language_->setObjectName("welcomeLanguage");language_->setAccessibleName(Tr("界面语言"));language_->addItems({"简体中文","繁體中文","English","日本語"});language_->setCurrentIndex(static_cast<int>(settings.language));top->addWidget(language_);column->addLayout(top);
    language_->setFont(body_font);language_->setFixedHeight(32);language_->setFixedWidth(124);
    step_label_->setStyleSheet(QString("color:%1;").arg(ui::Role(ElaThemeType::BasicTextNoFocus).name()));
    title_=new QLabel(right);QFont heading=body_font;heading.setPixelSize(22);heading.setWeight(QFont::DemiBold);title_->setFont(heading);title_->setWordWrap(true);column->addWidget(title_);
    subtitle_=new QLabel(right);subtitle_->setWordWrap(true);column->addWidget(subtitle_);
    pages_=new QStackedWidget(right);pages_->setStyleSheet("QStackedWidget{background:transparent;}");column->addWidget(pages_,1);
    BuildIntro();BuildStorage();BuildOptions();BuildReview();
    status_=new QLabel(right);status_->setObjectName("welcomeStatus");status_->setWordWrap(true);column->addWidget(status_);
    const auto refresh_text = [this] {
      for (auto* label : {step_label_, subtitle_})
        label->setStyleSheet(QString("color:%1;background:transparent;").arg(ui::Role(ElaThemeType::BasicTextNoFocus).name()));
      status_->setStyleSheet(QString("color:%1;background:transparent;").arg(ui::Role(ElaThemeType::StatusDanger).name()));
    };
    refresh_text();
    ui::AttachAccentChangedHook(this, refresh_text);
    connect(eTheme, &ElaTheme::themeModeChanged, this, refresh_text);
    auto* footer=new QHBoxLayout;
    back_=new ElaPushButton(Tr("上一步"),right);back_->setObjectName("welcomeBack");back_->setProperty("_grancypher_i18n_text",QString::fromUtf8("上一步"));footer->addWidget(back_);
    footer->addStretch();next_=new ElaPushButton(right);next_->setObjectName("welcomeNext");next_->setProperty("skyboundPrimary",true);next_->setDefault(true);next_->setMinimumWidth(132);footer->addWidget(next_);column->addLayout(footer);
    for(auto* button:{back_,next_}){button->setFont(body_font);button->setFixedHeight(40);button->setBorderRadius(10);button->setMinimumWidth(112);}
    status_->hide();
    connect(back_,&QAbstractButton::clicked,this,[this]{ SetStep(step_-1); });
    connect(next_,&QAbstractButton::clicked,this,[this]{
      SetStatus({});
      if(step_==1 && !ValidateStorage())return;
      if(step_<3)SetStep(step_+1);else Commit();
    });
    connect(language_,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](int index){
      SetUiLanguage(static_cast<AppLanguage>(index));ApplyUiLocalization(this);SetStep(step_,false);
    });
    SetStep(0,false);
    art_->SetMotion(!settings.low_usage_mode);
  }
  WelcomeResult outcome() const {return outcome_;}
 protected:
  void resizeEvent(QResizeEvent* event) override {
    ShellDialog::resizeEvent(event);
    if (art_) {
      art_->setVisible(width() >= 800 && height() >= 560);
      // Match the portrait asset's aspect ratio so the airship stays in frame.
      art_->setFixedWidth(std::clamp(qRound((height()-31)*819.0/1920.0),220,320));
    }
  }
  void showEvent(QShowEvent* event) override {ShellDialog::showEvent(event);art_->SetActive(true);QTimer::singleShot(0,this,[this]{update();for(auto* child:findChildren<QWidget*>())if(child->isVisible())child->update();});}
  void hideEvent(QHideEvent* event) override {if(art_)art_->SetActive(false);ShellDialog::hideEvent(event);}
  bool event(QEvent* event) override {
    if(art_ && event->type()==QEvent::WindowDeactivate)art_->SetActive(false);
    if(art_ && event->type()==QEvent::WindowActivate)art_->SetActive(true);
    return ShellDialog::event(event);
  }
  void reject() override {SetUiLanguage(original_.language);ShellDialog::reject();}
 private:
  QVBoxLayout* Page() {
    auto* scroll=new QScrollArea(pages_);scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    ui::MakeScrollTransparent(scroll);
    auto* content=new QWidget(scroll);auto* layout=new QVBoxLayout(content);layout->setContentsMargins(0,8,4,4);layout->setSpacing(14);
    content->setAutoFillBackground(false);
    scroll->setWidget(content);pages_->addWidget(scroll);return layout;
  }
  QLabel* Label(QVBoxLayout* layout,const char* source,bool heading=false) {
    auto* label=new QLabel(Tr(source),this);label->setProperty("_grancypher_i18n_text",QString::fromUtf8(source));label->setWordWrap(true);
    const auto refresh = [label, heading] {
      label->setStyleSheet(QString("QLabel{color:%1;background:transparent;}").arg(ui::Role(heading?ElaThemeType::BasicText:ElaThemeType::BasicTextNoFocus).name()));
    };
    refresh();
    ui::AttachAccentChangedHook(label, refresh);
    connect(eTheme, &ElaTheme::themeModeChanged, label, refresh);
    QFont f=font();f.setPixelSize(heading?14:13);f.setWeight(heading?QFont::DemiBold:QFont::Normal);label->setFont(f);
    layout->addWidget(label);return label;
  }
  ElaPushButton* Button(QHBoxLayout* row,const char* text,const char* name,std::function<void()> fn) {
    auto* button=new ElaPushButton(Tr(text),this);button->setProperty("_grancypher_i18n_text",QString::fromUtf8(text));button->setObjectName(name);row->addWidget(button);
    button->setFont(font());button->setFixedHeight(32);button->setMinimumWidth(96);button->setBorderRadius(8);
    button->setProperty("_grancypher_i18n_autosize",true);
    button->setMinimumWidth(std::max(96,button->fontMetrics().horizontalAdvance(button->text())+36));
    connect(button,&QAbstractButton::clicked,this,[fn]{fn();});return button;
  }
  QVBoxLayout* Card(QVBoxLayout* page) {
    auto* card=new QWidget(this);card->setObjectName("welcomeCard");
    const auto refresh = [card] {
      QColor fill=ui::Role(ElaThemeType::BasicBase);fill.setAlpha(ui::Dark()?115:150);
      QColor line=ui::Role(ElaThemeType::BasicBorder);line.setAlpha(55);
      card->setStyleSheet(QString("QWidget#welcomeCard{background:%1;border:1px solid %2;border-radius:14px;}")
        .arg(fill.name(QColor::HexArgb),line.name(QColor::HexArgb)));
    };
    refresh();
    ui::AttachAccentChangedHook(card, refresh);
    connect(eTheme, &ElaTheme::themeModeChanged, card, refresh);
    auto* layout=new QVBoxLayout(card);layout->setContentsMargins(18,16,18,16);layout->setSpacing(10);page->addWidget(card);return layout;
  }
  void BuildIntro() {
    auto* page=Page();auto* intro=Card(page);Label(intro,"初始设置说明",true);
    Label(intro,"本向导将协助您设置数据存储位置和常用功能。完成后，您仍可在设置中修改这些选项。");
    Label(intro,"独立配置与共享缓存",true);
    Label(intro,"各账户的设置和登录数据独立保存。多个账户可共用游戏静态资源缓存，减少重复下载。");
    auto* choices=Card(page);Label(choices,"选择游戏服务器",true);
    server_=new PopupComboBox(this);server_->setObjectName("welcomeServer");server_->addItems({Tr("官服"),Tr("Steam服"),Tr("保留当前主页")});
    server_->setProperty("_grancypher_i18n_items",QStringList{QString::fromUtf8("官服"),QString::fromUtf8("Steam服"),QString::fromUtf8("保留当前主页")});
    server_->setCurrentIndex(settings_.home_url=="https://steam.granbluefantasy.com/#mypage"?1:settings_.home_url==kDefaultHomeUrl?0:2);choices->addWidget(server_);
    server_->setFont(font());server_->setFixedHeight(36);
    page->addStretch();
  }
  ElaLineEdit* Directory(QVBoxLayout* page,const char* title,const char* name,const QString& path) {
    Label(page,title,true);auto* edit=new ElaLineEdit(this);edit->setObjectName(name);edit->setReadOnly(true);edit->setText(path);edit->setCursorPosition(0);edit->setToolTip(path);edit->setFixedHeight(36);QFont path_font=font();path_font.setPixelSize(12);edit->setFont(path_font);connect(edit,&QLineEdit::textChanged,edit,[edit](const QString& text){edit->setToolTip(text);edit->setCursorPosition(0);});page->addWidget(edit);return edit;
  }
  void BuildStorage() {
    auto* page=Page();
    current_profile_=PathText(profiles_.ProfileDirectory(identity_));
    default_cache_=PathText(profiles_.data_directory().AppendASCII("Cache"));
    auto* profile_card=Card(page);
    profile_=Directory(profile_card,"用户配置目录","welcomeProfileDirectory",current_profile_);
    profile_hint_=Label(profile_card,"用于保存设置和登录数据。选择已有配置目录时，将保留原有数据。");
    auto* actions=new QHBoxLayout;profile_card->addLayout(actions);
    Button(actions,"选择位置…","welcomeChooseProfile",[this]{ChooseProfile();});
    Button(actions,"默认位置","welcomeDefaultProfile",[this]{profile_->setText(current_profile_);mode_=ProfileRelocationMode::kMove;PreviewExisting(std::nullopt);});actions->addStretch();
    auto* cache_card=Card(page);
    cache_=Directory(cache_card,"缓存目录","welcomeCacheDirectory",PathText(profiles_.CacheDirectory(identity_)));
    Label(cache_card,"缓存与用户配置分开存储。多个账户可共用同一缓存目录。");
    auto* cache_actions=new QHBoxLayout;cache_card->addLayout(cache_actions);
    cache_choose_=Button(cache_actions,"选择位置…","welcomeChooseCache",[this]{const auto path=QFileDialog::getExistingDirectory(this,Tr("选择缓存目录"),cache_->text());if(!path.isEmpty())cache_->setText(path);});
    cache_default_=Button(cache_actions,"默认位置","welcomeDefaultCache",[this]{cache_->setText(default_cache_);});cache_actions->addStretch();page->addStretch();
  }
  void BuildOptions() {
    auto* page=Page();auto* resources=Card(page);auto* cache_row=new QHBoxLayout;
    auto* cache_text=new QVBoxLayout;Label(cache_text,"本地资源缓存",true);Label(cache_text,"启用 GBF 静态资源缓存");cache_row->addLayout(cache_text,1);
    cache_switch_=new ElaToggleSwitch(this);cache_switch_->setObjectName("welcomeCacheEnabled");cache_switch_->setIsToggled(settings_.local_cache_enabled);cache_row->addWidget(cache_switch_);resources->addLayout(cache_row);
    Label(resources,"将游戏静态资源缓存到本地，减少重复下载。可在设置中更新或清理缓存。");
    auto* display=Card(page);auto* dpi_row=new QHBoxLayout;
    auto* dpi_text=new QVBoxLayout;Label(dpi_text,"窗口显示设置",true);Label(dpi_text,"高分辨率优化");dpi_row->addLayout(dpi_text,1);
    dpi_switch_=new ElaToggleSwitch(this);dpi_switch_->setObjectName("welcomeHighDpiEnabled");dpi_switch_->setIsToggled(settings_.high_dpi_optimization_enabled);dpi_row->addWidget(dpi_switch_);display->addLayout(dpi_row);
    Label(display,"根据屏幕缩放比例调整弹窗的初始大小。关闭后使用较紧凑的布局。");
    page->addStretch();
  }
  void BuildReview() {auto* page=Page();auto* card=Card(page);review_=new QLabel(this);review_->setObjectName("welcomeReview");review_->setWordWrap(true);review_->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);review_->setTextInteractionFlags(Qt::TextSelectableByMouse);card->addWidget(review_);page->addStretch();}
  void SetStep(int step,bool animate=true) {
    step_=std::clamp(step,0,3);pages_->setCurrentIndex(step_);art_->SetStep(step_);
    const char* titles[]={"欢迎使用 Grancypher","设置存储位置","设置常用功能","确认设置"};
    const char* subtitles[]={"请按照以下步骤完成初始设置。","指定用户配置和缓存的保存位置。","根据需要启用或关闭以下功能。","请确认以下设置。完成后，可在设置中重新打开本向导。"};
    title_->setProperty("_grancypher_i18n_text",QString::fromUtf8(titles[step_]));subtitle_->setProperty("_grancypher_i18n_text",QString::fromUtf8(subtitles[step_]));title_->setText(Tr(titles[step_]));subtitle_->setText(Tr(subtitles[step_]));
    step_label_->setText(QStringLiteral("%1 / 04").arg(step_+1,2,10,QChar('0')));
    back_->setVisible(step_>0);const char* next_text=step_==3?(first_?"开始使用":"保存并重新启动"):"下一步";next_->setProperty("_grancypher_i18n_text",QString::fromUtf8(next_text));next_->setText(Tr(next_text));
    next_->setMinimumWidth(std::max(112,next_->fontMetrics().horizontalAdvance(next_->text())+36));
    if(step_==3) {
      review_->setText(Tr("用户配置目录")+"\n"+WrappablePath(profile_->text())+"\n\n"+Tr("缓存目录")+"\n"+WrappablePath(cache_->text())+"\n\n"+
        Tr("GBF 静态资源缓存")+" · "+Tr(cache_switch_->getIsToggled()?"开启":"关闭")+"\n"+
        Tr("高分辨率优化")+" · "+Tr(dpi_switch_->getIsToggled()?"开启":"关闭")+"\n\n"+
        Tr(mode_==ProfileRelocationMode::kExisting?"将接管所选目录，不覆盖已有配置。":"设置将在完成引导后保存。"));
    }
    if(animate && !settings_.low_usage_mode) {
      auto* effect=qobject_cast<QGraphicsOpacityEffect*>(pages_->graphicsEffect());
      if(!effect){effect=new QGraphicsOpacityEffect(pages_);pages_->setGraphicsEffect(effect);}
      if(fade_){fade_->stop();fade_->deleteLater();}
      effect->setEnabled(true);
      auto* fade=new QPropertyAnimation(effect,"opacity",pages_);fade_=fade;
      connect(fade,&QPropertyAnimation::finished,effect,[effect]{effect->setEnabled(false);});
      fade->setStartValue(.25);fade->setEndValue(1.);fade->setDuration(180);fade->start(QAbstractAnimation::DeleteWhenStopped);
    }
  }
  void PreviewExisting(std::optional<AppSettings> existing) {
    existing_=std::move(existing);const auto& value=existing_?*existing_:original_;
    cache_->setText(value.cache_directory.empty()?default_cache_:QString::fromStdString(value.cache_directory));
    cache_switch_->setIsToggled(value.local_cache_enabled);dpi_switch_->setIsToggled(value.high_dpi_optimization_enabled);language_->setCurrentIndex(static_cast<int>(value.language));
    const bool editable=!existing_;language_->setEnabled(editable);cache_choose_->setEnabled(editable);cache_default_->setEnabled(editable);cache_switch_->setEnabled(editable);dpi_switch_->setEnabled(editable);server_->setEnabled(editable);
    profile_hint_->setProperty("_grancypher_i18n_text",QString::fromUtf8(existing_?"所选目录已有有效用户配置，将加载其中的设置和登录资料，不覆盖已有配置。":"用于保存设置和登录数据。选择已有配置目录时，将保留原有数据。"));
    profile_hint_->setText(Tr(existing_?"所选目录已有有效用户配置，将加载其中的设置和登录资料，不覆盖已有配置。":"用于保存设置和登录数据。选择已有配置目录时，将保留原有数据。"));
    SetStatus({});
  }
  void ChooseProfile() {
    const auto selected=QFileDialog::getExistingDirectory(this,Tr("选择配置目录"),profile_->text());if(selected.isEmpty())return;
    if(SamePath(selected,current_profile_)){profile_->setText(current_profile_);mode_=ProfileRelocationMode::kMove;PreviewExisting(std::nullopt);return;}
    const auto path=QDir(selected).filePath("settings.json");
    std::optional<AppSettings> existing;auto mode=ProfileRelocationMode::kMove;
    if(QFileInfo::exists(path)) {
      QFile file(path);file.open(QIODevice::ReadOnly);const auto bytes=file.readAll();
      const auto parsed=base::JSONReader::Read(bytes.toStdString());std::string error;
      if(!parsed || !parsed->is_dict() || !ValidateSettingsDocument(parsed->GetDict(),&error)) {SetStatus(Tr("所选目录的配置文件无效。")+" "+QString::fromStdString(error));return;}
      existing=LoadSettings(base::FilePath(path.toStdWString()),&error);
      if(!existing){SetStatus(QString::fromStdString(error));return;}
      mode=ProfileRelocationMode::kExisting;
    } else if(!first_) {
      QMessageBox choice(this);choice.setWindowTitle(Tr("选择配置方式"));choice.setText(Tr("将当前配置迁移到这里，还是新建一份空白配置？"));
      auto* move=choice.addButton(Tr("迁移当前配置"),QMessageBox::AcceptRole);auto* fresh=choice.addButton(Tr("新建配置"),QMessageBox::ActionRole);choice.addButton(QMessageBox::Cancel);choice.exec();
      if(choice.clickedButton()==move)mode=ProfileRelocationMode::kMove;else if(choice.clickedButton()==fresh)mode=ProfileRelocationMode::kNew;else return;
    }
    profile_->setText(QDir::toNativeSeparators(selected));mode_=mode;PreviewExisting(std::move(existing));
  }
  bool ValidateStorage() {QString error;if(ValidateWelcomeDirectories(profile_->text(),cache_->text(),&error))return true;SetStatus(error);return false;}
  void Commit() {
    if(!ValidateStorage())return;
    next_->setEnabled(false);SetStatus(Tr("正在保存设置…"));
    AppSettings candidate=existing_?*existing_:settings_;
    if(!existing_) {
      candidate.language=static_cast<AppLanguage>(language_->currentIndex());candidate.local_cache_enabled=cache_switch_->getIsToggled();candidate.high_dpi_optimization_enabled=dpi_switch_->getIsToggled();
      candidate.cache_directory=SamePath(cache_->text(),default_cache_)?"":NormalPath(cache_->text()).toStdString();
      if(server_->currentIndex()==0)candidate.home_url=kDefaultHomeUrl;else if(server_->currentIndex()==1)candidate.home_url="https://steam.granbluefantasy.com/#mypage";
    }
    const bool relocated=!SamePath(profile_->text(),current_profile_);
    std::string error;
    const auto previous_location=profiles_.ReadLocation(identity_);
    if(relocated && !profiles_.ScheduleRelocation(identity_,base::FilePath(NormalPath(profile_->text()).toStdWString()),mode_,&error)){Fail(error);return;}
    if(!existing_ && !SaveSettings(profiles_.SettingsPath(identity_),candidate,&error)) {
      if(relocated)profiles_.WriteLocation(identity_,previous_location);
      Fail(error);return;
    }
    if(relocated || !first_) {
      QStringList args={"--profile",QString::fromStdString(identity_)};
      if(relocated)args<<"--migrate-data"<<"--relaunch"<<"--welcome-complete"<<"--wait-for-pid"<<QString::number(QCoreApplication::applicationPid());
      else args<<"--restart";
      if(!QProcess::startDetached(QCoreApplication::applicationFilePath(),args,QCoreApplication::applicationDirPath())) {
        if(relocated)profiles_.WriteLocation(identity_,previous_location);
        if(!existing_)SaveSettings(profiles_.SettingsPath(identity_),original_,&error);
        Fail(Tr("无法启动重启进程，请重试。").toStdString());return;
      }
      outcome_=WelcomeResult::kRestartRequired;
    } else outcome_=WelcomeResult::kReady;
    if(!existing_)settings_=candidate;
    if(!relocated)QFile::remove(QDir(current_profile_).filePath("welcome-pending."+QString::fromStdString(identity_)+".flag"));
    SetUiLanguage(candidate.language);LogApp("欢迎引导：设置已保存");accept();
  }
  void SetStatus(const QString& text){status_->setText(text);status_->setVisible(!text.isEmpty());}
  void Fail(const std::string& error){SetStatus(QString::fromStdString(error));next_->setEnabled(true);}
  AppSettings& settings_;AppSettings original_;ProfileManager& profiles_;std::string identity_;bool first_;
  WelcomeResult outcome_=WelcomeResult::kCancelled;ProfileRelocationMode mode_=ProfileRelocationMode::kMove;std::optional<AppSettings> existing_;
  QString current_profile_,default_cache_;int step_=0;
  VoyageArt* art_=nullptr;QStackedWidget* pages_=nullptr;QLabel *title_=nullptr,*subtitle_=nullptr,*step_label_=nullptr,*status_=nullptr,*profile_hint_=nullptr,*review_=nullptr;
  QPointer<QPropertyAnimation> fade_;
  ElaComboBox *language_=nullptr,*server_=nullptr;ElaLineEdit *profile_=nullptr,*cache_=nullptr;
  ElaToggleSwitch *cache_switch_=nullptr,*dpi_switch_=nullptr;ElaPushButton *back_=nullptr,*next_=nullptr,*cache_choose_=nullptr,*cache_default_=nullptr;
};
}

bool ValidateWelcomeDirectories(const QString& profile,const QString& cache,QString* error) {
  error->clear();
  for(const auto& path:{profile,cache}) {
    if(path.trimmed().isEmpty() || !QDir::isAbsolutePath(path) || !QDir().mkpath(path)) {*error=Tr("请选择可写的绝对目录。");return false;}
    QTemporaryFile probe(QDir(path).filePath(".grancypher-write-XXXXXX"));if(!probe.open()){*error=Tr("无法写入所选目录，请选择其他位置。");return false;}
  }
  const auto a=NormalPath(profile),b=NormalPath(cache);
  const auto a_prefix=a.endsWith('/')?a:a+"/", b_prefix=b.endsWith('/')?b:b+"/";
  if(SamePath(a,b) || a.startsWith(b_prefix,Qt::CaseInsensitive) || b.startsWith(a_prefix,Qt::CaseInsensitive)) {
    *error=Tr("用户配置目录与缓存目录必须彼此独立，不能相同或互相包含。");return false;
  }
  return true;
}
WelcomeResult ShowWelcomeWindow(QWidget* parent,AppSettings& settings,ProfileManager& profiles,const std::string& identity,bool first_run) {
  const bool quit=qApp->quitOnLastWindowClosed();qApp->setQuitOnLastWindowClosed(false);
  WelcomeWindow dialog(parent,settings,profiles,identity,first_run);dialog.exec();
  const auto outcome=dialog.outcome();qApp->setQuitOnLastWindowClosed(quit);return outcome;
}
}
