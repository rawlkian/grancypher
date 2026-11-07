#pragma once
#include <QAbstractButton>
#include <QApplication>
#include <QFrame>
#include <QLineEdit>
#include <QPainter>
#include <QTabBar>
#include <QWidget>

namespace GranCypher {
enum class Icon {
    None,
    Star,
    StarOutline,
    Back,
    Forward,
    Refresh,
    Stop,
    Home,
    History,
    Menu,
    Minimize,
    Maximize,
    Restore,
    Close,
    Plus,
    Search,
    Social
};
enum class State { Automatic, Normal, Hover, Pressed, Checked, Disabled };
enum class ButtonKind { Icon, Bookmark, Close, NewTab, Social };
enum class SurfaceKind {
    TitleBar,
    BookmarkBar,
    PlainBookmarkBar,
    Toolbar,
    Popup,
    Menu,
    Window,
    Tooltip,
    Badge
};
struct SkinParts {
    bool fill = true;
    bool border = true;
    bool shadow = true;
};
enum class SkinLayer { Fill, Border, Shadow };
void install(QApplication &app);
void drawSkin(QPainter &p, const QRect &rect, const QString &name, SkinParts parts = {});
void drawSkinLayer(QPainter &p, const QRect &rect, const QString &name, SkinLayer layer);
void drawIcon(QPainter &p, const QRectF &rect, Icon icon, QColor color, bool filled = false);

class Surface : public QFrame {
  public:
    explicit Surface(SurfaceKind kind = SurfaceKind::Toolbar, QWidget *parent = nullptr);
    void setKind(SurfaceKind kind);
    void setSkinParts(SkinParts parts);

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    SurfaceKind kind_;
    SkinParts parts_;
};
class Button : public QAbstractButton {
  public:
    explicit Button(Icon icon = Icon::Star, QWidget *parent = nullptr);
    void setKind(ButtonKind kind);
    void setSkinParts(SkinParts parts);
    void setIconType(Icon icon);
    void setPreviewState(State state); // gallery only; Automatic uses actual widget state
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *) override;

  private:
    Icon icon_;
    SkinParts parts_;
    ButtonKind kind_ = ButtonKind::Icon;
    State preview_ = State::Automatic;
};
class LineEdit : public QLineEdit {
  public:
    explicit LineEdit(QWidget *parent = nullptr);
    void setSearchIconVisible(bool visible);
    void setCompact(bool compact);
    void setSkinParts(SkinParts parts);
    void setPreviewState(State state);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *) override;

  private:
    bool search_ = true;
    bool compact_ = false;
    SkinParts parts_;
    State preview_ = State::Automatic;
};
class Switch : public QAbstractButton {
  public:
    explicit Switch(QWidget *parent = nullptr);
    QSize sizeHint() const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    bool event(QEvent *) override;
};
class TabBar : public QTabBar {
  public:
    explicit TabBar(QWidget *parent = nullptr);

  protected:
    void paintEvent(QPaintEvent *) override;
    QSize tabSizeHint(int index) const override;
};
// Frameless shell with dragging, native system move, minimize/maximize/close.
// Add your CEF/other browser view to contentWidget()->layout().
class Window : public QWidget {
  public:
    explicit Window(QWidget *parent = nullptr);
    QWidget *contentWidget() const;

  protected:
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

  private:
    QWidget *content_;
};
} // namespace GranCypher
