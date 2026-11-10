// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/extension_view.h"

#include <algorithm>

#include <QtCore/QEvent>
#include <QtCore/QTimer>
#include <QtGui/QPainterPath>
#include <QtGui/QRegion>
#include <dwmapi.h>
#include <commctrl.h>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtGui/QFont>
#include <QtGui/QIcon>
#include <QtGui/QPainter>
#include <QtGui/QPaintEvent>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"
#include <ElaFluentIcon.h>
#include <ElaIconButton.h>
#include <ElaTheme.h>

#include "grancypher/host/host_log.h"

namespace grancypher {
namespace {

// Keep DWM's shadow/corners without exposing the system sizing frame.
LRESULT CALLBACK PopupFrameProc(HWND hwnd, UINT message, WPARAM wparam,
                                LPARAM lparam, UINT_PTR id, DWORD_PTR) {
  if (message == WM_NCCALCSIZE && wparam) return 0;
  if (message == WM_NCHITTEST) return HTCLIENT;
  if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, PopupFrameProc, id);
  return DefSubclassProc(hwnd, message, wparam, lparam);
}

// 物理像素矩形：CEF 的 SetAsChild 收的是父窗口客户区坐标，单位是物理像素。
// Qt 的几何全是逻辑像素，这里统一换算，避免 125% 缩放下差一截。
RECT PhysicalRect(QWidget* widget) {
  const qreal ratio = widget->devicePixelRatioF();
  RECT rect{};
  rect.left = 0;
  rect.top = 0;
  rect.right = static_cast<LONG>(widget->width() * ratio + 0.5);
  rect.bottom = static_cast<LONG>(widget->height() * ratio + 0.5);
  return rect;
}

// 侧栏标题栏里的扩展 tab。
//
// 不用 QToolButton 自带的 checked：Ela 的按钮样式会把 checked 的文字刷成
// 白字，白色底上看不见（实测截图里第二个 tab 直接消失）。改成自己画一条
// 2px 的下划线，颜色跟主题文字走，深浅色都不会丢。
class TabButton : public QToolButton {
 public:
  explicit TabButton(QWidget* parent) : QToolButton(parent) {}
  void SetActive(bool active) {
    if (active_ == active) {
      return;
    }
    active_ = active;
    update();
  }

 protected:
  void paintEvent(QPaintEvent* event) override {
    QToolButton::paintEvent(event);
    if (!active_) {
      return;
    }
    QPainter painter(this);
    const QColor color =
        ElaThemeColor(ElaTheme::getInstance()->getThemeMode(), BasicText);
    painter.fillRect(QRect(4, height() - 3, width() - 8, 2), color);
  }

 private:
  bool active_ = false;
};

}  // namespace

ExtensionView::ExtensionView(QWidget* parent, Kind kind)
    : QWidget(parent), kind_(kind) {
  if (kind_ == Kind::kPopup) {
    popup_owner_ = parent;
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
    setProperty("grancypherExtensionPopup", true);
    setWindowTitle(QStringLiteral("Grancypher Extension Popup"));
    parent->window()->installEventFilter(this);
    installEventFilter(this);
  }
  BuildUi();
}

ExtensionView::~ExtensionView() {
  // 析构时浏览器可能还活着（用户直接关窗口）。先请求关闭再放手：
  // CloseAuxBrowser 是异步的，但 on_closed 回调里只碰本对象成员，
  // 这里先把回调断掉、并把存活标志置 false，避免回调打到已析构的 this 上。
  on_closed_ = nullptr;
  *alive_ = false;
  if (browser_ != 0) {
    CloseAuxBrowser(browser_);
    browser_ = 0;
  }
}

void ExtensionView::BuildUi() {
  // 这个控件自己是普通 Qt 控件（不透明背景），只有 content_ 是原生窗口。
  setAttribute(Qt::WA_OpaquePaintEvent, true);
  setFocusPolicy(Qt::StrongFocus);

  auto* column = new QVBoxLayout(this);
  const int inset = kind_ == Kind::kPopup ? 0 : 1;
  column->setContentsMargins(inset, inset, inset, inset);
  column->setSpacing(0);

  // ---- 标题栏（Qt 绘制，CEF 盖不到这里）----
  header_ = new QWidget(this);
  auto* bar = header_;
  bar->setFixedHeight(kTitleHeight);
  // 底色由本控件的 paintEvent 统一画：标题栏自己不留底色，两段之间才没有
  // 一道深浅不一的接缝。
  bar->setAttribute(Qt::WA_NoSystemBackground, true);
  auto* row = new QHBoxLayout(bar);
  row->setContentsMargins(12, 0, 6, 0);
  row->setSpacing(6);

  // 多扩展侧栏时，左侧放一排扩展图标 tab；只有一个扩展时整排隐藏，
  // 标题栏保持原来的「标题 + ×」。
  tabs_host_ = new QWidget(bar);
  tabs_host_->setObjectName(QStringLiteral("ExtensionPanelTabs"));
  tabs_host_->setAttribute(Qt::WA_NoSystemBackground, true);
  tabs_row_ = new QHBoxLayout(tabs_host_);
  tabs_row_->setContentsMargins(0, 0, 0, 0);
  tabs_row_->setSpacing(2);
  tabs_host_->hide();
  row->addWidget(tabs_host_);

  title_label_ = new QLabel(bar);
  QFont title_font = title_label_->font();
  title_font.setPixelSize(12);
  // Fluent 的标题是 Semibold，不是 Regular——差这一档，观感就从「标签」
  // 变成了「标题」。
  title_font.setWeight(QFont::DemiBold);
  title_label_->setFont(title_font);
  title_label_->setText(QString());
  // 文字色跟着主题走，深色主题下不能还是黑的。
  title_label_->setStyleSheet(
      QStringLiteral("color:%1;")
          .arg(ElaThemeColor(ElaTheme::getInstance()->getThemeMode(), BasicText)
                   .name()));
  row->addWidget(title_label_, 1);

  close_ = new ElaIconButton(ElaIconType::Xmark, kTitleIcon, kTitleButton,
                             kTitleButton, bar);
  if (ElaFluentIcon::IsAvailable()) {
    close_->setFluentGlyph(ElaFluentIcon::Glyph::kChromeClose);
  }
  close_->setBorderRadius(3);
  close_->setToolTip(QString::fromUtf8("关闭"));
  close_->setCursor(Qt::ArrowCursor);
  QObject::connect(close_, &QAbstractButton::clicked, this,
                   [this] { CloseView(); });
  row->addWidget(close_);

  // 自绘的标题字色和下划线在明暗切换时不会自动更新。
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                   [this](ElaThemeType::ThemeMode) {
                     title_label_->setStyleSheet(
                         QStringLiteral("color:%1;")
                             .arg(ElaThemeColor(
                                      ElaTheme::getInstance()->getThemeMode(),
                                      BasicText)
                                      .name()));
                     for (QToolButton* tab : findChildren<QToolButton*>()) {
                       tab->update();
                     }
                     update();
                   });

  column->addWidget(bar);
  bar->setVisible(kind_ == Kind::kSidePanel);

  // ---- 内容区：原生子窗口，CEF 挂它下面 ----
  content_ = new QWidget(this);
  content_->setAttribute(Qt::WA_NativeWindow, true);
  content_->setAttribute(Qt::WA_OpaquePaintEvent, true);
  // 原生子窗口的底色由 CEF 自己画，这里只保证「还没加载完」那一瞬间不是
  // 一片花屏——用主题底色而不是白色，否则深色主题下会闪一下白。
  content_->setAutoFillBackground(true);
  QPalette palette = content_->palette();
  palette.setColor(QPalette::Window,
                   ElaThemeColor(ElaTheme::getInstance()->getThemeMode(),
                                 PopupBase));
  content_->setPalette(palette);
  const auto refresh_content = [this] {
    QPalette colors = content_->palette();
    colors.setColor(QPalette::Window, ui::Role(ElaThemeType::PopupBase));
    content_->setPalette(colors);
  };
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, content_, refresh_content);
  ui::AttachAccentChangedHook(content_, refresh_content);
  content_->installEventFilter(this);
  column->addWidget(content_, 1);

  hide();
}

QString ExtensionView::title() const {
  return title_label_ != nullptr ? title_label_->text() : QString();
}

void ExtensionView::SetTabs(const QList<TabItem>& tabs,
                            const QString& active_url) {
  bool same = tabs.size() == tabs_.size();
  if (same) {
    for (int i = 0; i < tabs.size(); ++i) {
      if (tabs[i].url != tabs_[i].url || tabs[i].title != tabs_[i].title ||
          tabs[i].icon_path != tabs_[i].icon_path) {
        same = false;
        break;
      }
    }
  }
  tabs_ = tabs;
  active_url_ = active_url;
  if (tabs_row_ == nullptr || tabs_host_ == nullptr) {
    return;
  }

  if (!same) {
    // deleteLater 而不是 delete：这个函数可能就在某个 tab 自己的 clicked
    // 回调里被调用（点 tab → 宿主 Open → 回来更新按下态），当场删会崩。
    while (QLayoutItem* item = tabs_row_->takeAt(0)) {
      if (QWidget* widget = item->widget()) {
        widget->deleteLater();
      }
      delete item;
    }
    for (const TabItem& tab : tabs_) {
      auto* button = new TabButton(tabs_host_);
      button->setFixedSize(kTitleButton, kTitleButton);
      button->setAutoRaise(true);
      button->setCursor(Qt::ArrowCursor);
      button->setIconSize(QSize(kTitleIcon + 4, kTitleIcon + 4));
      button->setToolTip(tab.title);
      const QIcon icon(tab.icon_path);
      if (!tab.icon_path.isEmpty() && !icon.isNull()) {
        button->setIcon(icon);
      } else {
        button->setText(tab.title.left(1));
      }
      const QString url = tab.url;
      QObject::connect(button, &QToolButton::clicked, this, [this, url] {
        if (on_tab_activated_) {
          on_tab_activated_(url);
        }
      });
      tabs_row_->addWidget(button);
    }
  }

  tabs_host_->setVisible(tabs_.size() > 1);
  // 按下态用自己画的下划线，不依赖 QToolButton 的 checked 样式（那个在
  // Ela 主题下会把文字刷白，白底上看不见）。
  for (int i = 0; i < tabs_row_->count(); ++i) {
    // 这一排只会放 TabButton（没混别的控件），不需要 qobject_cast；
    // TabButton 也没有 Q_OBJECT，qobject_cast 编不过。
    if (auto* button =
            static_cast<TabButton*>(tabs_row_->itemAt(i)->widget())) {
      button->SetActive(i < tabs_.size() && tabs_[i].url == active_url_);
    }
  }
  if (layout() != nullptr) {
    layout()->activate();
  }
}

void ExtensionView::SetTabActivatedHandler(
    std::function<void(const QString& url)> handler) {
  on_tab_activated_ = std::move(handler);
}

bool ExtensionView::Open(const QString& url, const QString& title,
                         const std::string& style_script) {
  if (url.isEmpty()) {
    return false;
  }
  // 已经开着同一个地址就只是重新显示，不重建浏览器——扩展 popup 里可能有
  // 用户正在填的表单，重建等于清空。
  if (browser_ != 0 && url_ == url) {
    if (popup_ready_) { show(); raise(); }
    SyncBounds();
    return true;
  }
  LogApp("ExtensionView::Open " + url.toStdString());
  CloseView();
  url_ = url;
  if (title_label_ != nullptr) {
    title_label_->setText(title);
    if (kind_ == Kind::kSidePanel) setWindowTitle(title);
  }

  // 先让 Qt 把原生窗口建出来，再把它交给内核。
  popup_ready_ = false;
  content_->winId();
  if (kind_ == Kind::kPopup) {
    // Initial geometry from the caller is local to the game page.
    move(popup_owner_->mapToGlobal(pos()));
    ApplyPopupFrame();
  }
  // 布局要跑一轮才知道 content_ 的真实尺寸，否则第一次打开会是 1x1。
  layout()->activate();

  // Hidden top-level panels defer resize events. Lay out against the requested
  // window rectangle before CEF reads the native content window's dimensions.
  layout()->setGeometry(contentsRect());

  const RECT bounds = PhysicalRect(content_);
  const int generation = ++generation_;
  browser_ = CreateAuxBrowser(reinterpret_cast<void*>(content_->winId()), bounds,
                              url.toStdString(), [this, generation,
                                                  alive = alive_] {
                                // 旧浏览器的销毁回调可能晚于「重新打开」到
                                // 达：只认当前这一代，否则会把新 popup 一起
                                // 隐藏掉。控件已经析构时更不能碰 this。
                                if (!*alive) {
                                  return;
                                }
                                closing_generations_.erase(generation);
                                if (generation != generation_) {
                                  LogApp("aux on_closed 回调（旧浏览器，忽略）");
                                  return;
                                }
                                LogApp("aux on_closed 回调");
                                browser_ = 0;
                                hide();
                                if (on_closed_) {
                                  on_closed_();
                                }
                              },
                              // 只有 action popup 抢焦点：它要模仿 Chrome
                              // 的「点别处收起」，而收起信号来自主浏览器重新
                              // 拿回焦点。侧边栏是常驻面板，抢焦点会让用户
                              // 每点一次竖栏就把游戏输入打断。
                              kind_ == Kind::kPopup,
                              [this, generation, alive = alive_](int w, int h) {
    if (!*alive || generation != generation_ || kind_ != Kind::kPopup) return;
    QMetaObject::invokeMethod(this, [this, generation, w, h] {
      if (generation != generation_) return;
      const QScreen* screen = QGuiApplication::screenAt(popup_anchor_);
      const QRect available = screen ? screen->availableGeometry()
                                     : popup_owner_->window()->frameGeometry();
      const int width = std::min(std::clamp(w, 25, 800), available.width());
      const int height = std::min(std::clamp(h, 25, 600), available.height());
      const QPoint anchor = popup_anchor_;
      const bool left = anchor.x() < popup_owner_->mapToGlobal(popup_owner_->rect().center()).x();
      const int x = std::clamp(left ? anchor.x() + 6 : anchor.x() - width - 32,
                               available.left(), available.right() - width + 1);
      const int y = std::clamp(anchor.y() - 28, available.top(), available.bottom() - height + 1);
      setGeometry(x, y, width, height);
      ApplyPopupFrame();
    }, Qt::QueuedConnection);
  }, [this, generation, alive = alive_] {
    if (!*alive) return;
    QMetaObject::invokeMethod(this, [this, generation] {
      QTimer::singleShot(80, this, [this, generation] {
        if (generation != generation_ || browser_ == 0) return;
        popup_ready_ = true;
        if (kind_ == Kind::kSidePanel && !isVisible() && before_reveal_)
          before_reveal_();
        show();
        raise();
        layout()->setGeometry(contentsRect());
        ApplyPopupFrame();
        SyncBounds();
        if (kind_ == Kind::kPopup) {
          activateWindow();
          FocusAuxBrowser(browser_);
        }
        LogApp("扩展 popup 内容就绪后显示");
      });
    }, Qt::QueuedConnection);
  }, /* 扩展界面不画内核的链接地址气泡：Chrome 的 action popup / side panel
        里也没有，它会压住面板最后一行。 */ false);
  if (browser_ == 0) {
    LogApp("扩展视图打开失败: " + url.toStdString());
    hide();
    return false;
  }
  if (!style_script.empty()) SetAuxBrowserStyleScript(browser_, style_script);
  LogApp("扩展视图已打开: " + url.toStdString());
  return true;
}

void ExtensionView::SetHeaderVisible(bool visible) {
  header_->setVisible(visible);
}

void ExtensionView::CloseView() {
  // 主窗口每次 resize 都会走到这里（事件过滤器盯着 owner 的 Move/Resize），
  // 但弹窗根本没开时没有任何东西可关——不要每次 resize 都写一行日志。
  if (browser_ == 0 && !isVisible()) {
    return;
  }
  const bool notify_side_panel_closed =
      kind_ == Kind::kSidePanel && !isHidden();
  const auto closing_browser = browser_;
  const int closing_generation = generation_++;
  browser_ = 0;
  if (closing_browser != 0) {
    LogApp(std::string("ExtensionView::CloseView browser=") +
           std::to_string(closing_browser));
    closing_generations_.insert(closing_generation);
    CloseAuxBrowser(closing_browser);
  }
  popup_ready_ = false;
  url_.clear();
  hide();
  if (notify_side_panel_closed && on_closed_) on_closed_();
}

void ExtensionView::SetClosedHandler(std::function<void()> handler) {
  on_closed_ = std::move(handler);
}

void ExtensionView::SetPopupAnchor(const QPoint& global_anchor) {
  popup_anchor_ = global_anchor;
}

void ExtensionView::SyncBounds() {
  if (browser_ == 0 || content_ == nullptr) {
    return;
  }
  // Keep browser geometry within the layout, below the embedded title strip.
  layout()->setGeometry(contentsRect());
  ResizeAuxBrowser(browser_, PhysicalRect(content_));
}

void ExtensionView::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  if (kind_ == Kind::kPopup) ApplyPopupFrame();
  SyncBounds();
}

void ExtensionView::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  SyncBounds();
}

bool ExtensionView::eventFilter(QObject* watched, QEvent* event) {
  if (kind_ == Kind::kPopup && popup_owner_ && browser_ != 0 &&
      watched == popup_owner_->window() &&
      (event->type() == QEvent::Move || event->type() == QEvent::Resize ||
       event->type() == QEvent::Hide)) CloseView();
  if (kind_ == Kind::kPopup && watched == this &&
      event->type() == QEvent::WindowDeactivate && popup_ready_) CloseView();
  // 父窗口移动 / 缩放时，原生子窗口不会自己跟着走（Qt 只管 Qt 控件），
  // 必须重新算一次。
  if (watched == content_ && event->type() == QEvent::ParentChange) {
    SyncBounds();
  }
  return QWidget::eventFilter(watched, event);
}

void ExtensionView::ApplyPopupFrame() {
  if (kind_ != Kind::kPopup || !content_) return;
  const HWND hwnd = reinterpret_cast<HWND>(winId());
  // The native frame supplies compositor shadow and antialiased outer corners.
  const LONG_PTR style = GetWindowLongPtr(hwnd, GWL_STYLE);
  SetWindowSubclass(hwnd, PopupFrameProc, 1, 0);
  if (!(style & WS_THICKFRAME)) {
    SetWindowLongPtr(hwnd, GWL_STYLE, style | WS_THICKFRAME);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  }
  const QColor line = ElaThemeColor(eTheme->getThemeMode(), PopupBorder);
  const COLORREF border = RGB(line.red(), line.green(), line.blue());
  DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(34),
                        &border, sizeof(border));
  const int round = 2;  // DWMWCP_ROUND
  DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(33), &round, sizeof(round));
  const MARGINS margins{1, 1, 1, 1};
  DwmExtendFrameIntoClientArea(hwnd, &margins);
  // DWM clips the entire composed window, including its native browser child.
  // QRegion masks are binary pixel staircases; layering one under the DWM curve
  // produced the jagged inner seam visible with dark extension backgrounds.
  content_->clearMask();

}

void ExtensionView::paintEvent(QPaintEvent* event) {
  Q_UNUSED(event);
  QPainter painter(this);
  ElaTheme* theme = ElaTheme::getInstance();
  const auto mode = theme->getThemeMode();
  if (kind_ == Kind::kPopup) {
    // One border and one antialiased contour, both owned by the compositor.
    painter.fillRect(rect(), ElaThemeColor(mode, PopupBase));
    return;
  }
  ui::PaintWindowBackdrop(painter, rect());
}

}  // namespace grancypher
