#pragma once
#include <QColor>
#include <QFrame>
class QApplication;
namespace ElaSkybound {
enum class Mode { Dawn, Dusk };
// Call once, before creating Ela widgets. No global QSS is applied.
void install(QApplication &app, Mode mode = Mode::Dawn);
void setMode(Mode mode);
Mode mode();
// An ivory inset panel; optional title, no ornamental corners.
class Panel : public QFrame {
    Q_OBJECT
  public:
    explicit Panel(const QString &title = {}, QWidget *parent = nullptr);
    void setTitle(const QString &title);

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QString title_;
};
} // namespace ElaSkybound
