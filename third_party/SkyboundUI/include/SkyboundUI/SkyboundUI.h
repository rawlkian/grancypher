#pragma once
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QFrame>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QProgressBar>
#include <QRadioButton>
#include <QScrollBar>
#include <QTabBar>
#include <QVariantAnimation>

namespace Skybound {
// Independent, GBF Steam-inspired theme. No official game files are required.
enum class Icon {
    None,
    Back,
    Forward,
    Reload,
    Home,
    Star,
    Menu,
    Search,
    Close,
    Minimize,
    Maximize,
    Restore,
    Mail,
    Settings,
    Chevron,
    Plus,
    Check,
    Clock,
    Folder,
    Bell
};
enum class VisualState { Automatic, Rest, Hover, Pressed, Selected, Disabled };
enum class ButtonVariant { Gem, Metal, Danger, Navigation };
enum class PanelTone { Ivory, Dark };
enum class Accent { Azure, Gold, Crimson, Success };
void install(QApplication &app);
QColor accentColor(Accent accent);
void paintIcon(QPainter &painter, QRectF rect, Icon icon, QColor color);
void paintGem(QPainter &painter, QPointF center, qreal size, Accent accent = Accent::Azure);
void paintPanel(QPainter &painter, QRectF rect, PanelTone tone, const QString &title = {},
                bool titleGems = false);
void paintCanvas(QPainter &painter, QRectF rect);

class Panel : public QWidget {
    Q_OBJECT
  public:
    explicit Panel(const QString &title = {}, PanelTone tone = PanelTone::Ivory,
                   QWidget *parent = nullptr);
    QWidget *contentWidget() const;
    void setTitle(const QString &title);
    void setTone(PanelTone tone);
    void setTitleGemsVisible(bool visible);
    bool titleGemsVisible() const;
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;

  private:
    QString title_;
    PanelTone tone_;
    bool titleGems_ = false;
    QWidget *content_;
    void positionContent();
};
class Button : public QAbstractButton {
    Q_OBJECT
  public:
    explicit Button(const QString &text = {}, QWidget *parent = nullptr);
    void setGlyph(Icon icon);
    void setVariant(ButtonVariant variant);
    void setPreviewState(VisualState state);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *) override;

  private:
    Icon icon_ = Icon::None;
    ButtonVariant variant_ = ButtonVariant::Gem;
    VisualState preview_ = VisualState::Automatic;
    QVariantAnimation hoverAnimation_;
    qreal hover_ = 0;
    // 只在键盘导航（Tab / 快捷键）时画焦点框。鼠标点一下按钮也会让它拿到
    // 焦点，那种情况下再画一圈金色虚线纯属干扰。
    bool focusRing_ = false;
};
class LineEdit : public QLineEdit {
    Q_OBJECT
  public:
    explicit LineEdit(QWidget *parent = nullptr);
    void setSearchVisible(bool visible);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *) override;

  private:
    bool search_ = false;
};
class ComboBox : public QComboBox {
    Q_OBJECT
  public:
    explicit ComboBox(QWidget *parent = nullptr);

  protected:
    void paintEvent(QPaintEvent *) override;
};
class Toggle : public QAbstractButton {
    Q_OBJECT
  public:
    explicit Toggle(QWidget *parent = nullptr);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *) override;
};
class CheckBox : public QCheckBox {
    Q_OBJECT
  public:
    explicit CheckBox(const QString &text = {}, QWidget *parent = nullptr);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
};
class RadioButton : public QRadioButton {
    Q_OBJECT
  public:
    explicit RadioButton(const QString &text = {}, QWidget *parent = nullptr);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
};
class ProgressBar : public QProgressBar {
    Q_OBJECT
  public:
    explicit ProgressBar(Accent accent = Accent::Azure, QWidget *parent = nullptr);
    void setAccent(Accent accent);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    Accent accent_;
};
class StatRow : public QWidget {
    Q_OBJECT
  public:
    explicit StatRow(const QString &label, const QString &value, Accent accent = Accent::Gold,
                     QWidget *parent = nullptr);
    void setValue(const QString &value);
    QString value() const;
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QString label_, value_;
    Accent accent_;
};
class Badge : public QWidget {
    Q_OBJECT
  public:
    explicit Badge(const QString &text, Accent accent = Accent::Azure, QWidget *parent = nullptr);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QString text_;
    Accent accent_;
};
class Separator : public QWidget {
    Q_OBJECT
  public:
    explicit Separator(Qt::Orientation orientation = Qt::Horizontal, QWidget *parent = nullptr);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    Qt::Orientation orientation_;
};
class ScrollBar : public QScrollBar {
    Q_OBJECT
  public:
    explicit ScrollBar(Qt::Orientation orientation = Qt::Vertical, QWidget *parent = nullptr);
};
class TabBar : public QTabBar {
    Q_OBJECT
  public:
    explicit TabBar(QWidget *parent = nullptr);

  protected:
    void paintEvent(QPaintEvent *) override;
    QSize tabSizeHint(int index) const override;
    void tabInserted(int index) override;
};
class Toolbar : public QWidget {
    Q_OBJECT
  public:
    explicit Toolbar(QWidget *parent = nullptr);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
};
class Popover : public Panel {
    Q_OBJECT
  public:
    explicit Popover(const QString &title = {}, QWidget *parent = nullptr);
    void openAt(QPoint globalPosition);

  protected:
    void keyPressEvent(QKeyEvent *) override;
};
class Dialog : public QDialog {
    Q_OBJECT
  public:
    explicit Dialog(const QString &title = {}, QWidget *parent = nullptr);
    QWidget *contentWidget() const;

  protected:
    void mousePressEvent(QMouseEvent *) override;

  private:
    Panel *panel_;
};
class TitleBar : public QWidget {
    Q_OBJECT
  public:
    explicit TitleBar(QWidget *parent = nullptr);
    void setTargetWindow(QWidget *window);
    QWidget *targetWindow() const;
    void setTitle(const QString &title);
    QString title() const;
    void setTitleIcon(const QIcon &icon);
    QIcon titleIcon() const;
    void setIconVisible(bool visible);
    void setControlsVisible(bool visible);
    QSize sizeHint() const override;
  signals:
    void minimizeRequested();
    void maximizeRequested();
    void closeRequested();

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  private:
    QPointer<QWidget> target_;
    QMetaObject::Connection titleConnection_, iconConnection_;
    QLabel *iconLabel_, *titleLabel_;
    Button *minimize_, *maximize_, *close_;
    QIcon icon_;
    bool iconVisible_ = true;
    void syncWindowState();
    void toggleMaximize();
};
class Window : public QWidget {
    Q_OBJECT
  public:
    explicit Window(QWidget *parent = nullptr);
    QWidget *contentWidget() const;
    TitleBar *titleBar() const;

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

  private:
    QWidget *content_;
    TitleBar *titleBar_;
};
} // namespace Skybound
