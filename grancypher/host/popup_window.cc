// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/popup_window.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <QtCore/QByteArray>
#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QSignalBlocker>
#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QDynamicPropertyChangeEvent>
#include <QtGui/private/qhighdpiscaling_p.h>
#include <QtGui/QCloseEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/QMoveEvent>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtGui/QPalette>
#include <QtGui/QResizeEvent>
#include <QtGui/QScreen>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QAbstractButton>
#include <commctrl.h>

#include <ElaAppBar.h>
#include <ElaIconButton.h>
#include <ElaFluentIcon.h>
#include <ElaTheme.h>

#include "grancypher/host/host_log.h"
#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_opacity.h"
#include "grancypher/host/ui_localization.h"
#include "grancypher/core/tarou_panel_policy.h"

namespace grancypher {
namespace {

constexpr int kTitleBarHeight = 30;
// Match the main shell's thin content inset. The resize hit target stays wider.
constexpr int kResizeGripWidth = 1;
constexpr int kMinWindowWidth = 320;
constexpr int kMinTarouWidth = 160;
constexpr int kMinWindowHeight = 300;
// 用户停手多久之后才把几何写盘：拖动过程中每一帧都存 settings.json 会把
// 磁盘刷爆，松手后写一次就够。
constexpr int kGeometrySaveDelayMs = 600;

bool HandlePopupZoomWheel(HWND root, WPARAM wheel);

constexpr UINT_PTR kPopupEdgeSubclass = 0x47435045;
LRESULT CALLBACK PopupEdgeHitTest(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                 UINT_PTR id, DWORD_PTR root_data);
BOOL CALLBACK InstallPopupEdgeHitTest(HWND child, LPARAM root) {
  SetWindowSubclass(child, PopupEdgeHitTest, kPopupEdgeSubclass, static_cast<DWORD_PTR>(root));
  return TRUE;
}
LRESULT CALLBACK PopupEdgeHitTest(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                 UINT_PTR id, DWORD_PTR root_data) {
  const HWND root = reinterpret_cast<HWND>(root_data);
  if (message == WM_MOUSEWHEEL && (GET_KEYSTATE_WPARAM(wp) & MK_CONTROL) &&
      HandlePopupZoomWheel(root, wp)) {
    return 0;
  }
  if (message == WM_NCHITTEST && IsWindow(root) && !IsZoomed(root)) {
    RECT bounds{};
    GetWindowRect(root, &bounds);
    const int px = static_cast<short>(LOWORD(lp));
    const int py = static_cast<short>(HIWORD(lp));
    const int margin = std::max(1, MulDiv(8, GetDpiForWindow(root), 96));
    if (px >= bounds.left && px < bounds.right && py >= bounds.top && py < bounds.bottom &&
        (px < bounds.left + margin || px >= bounds.right - margin || py >= bounds.bottom - margin))
      return HTTRANSPARENT;
  }
  if (message == WM_PARENTNOTIFY && LOWORD(wp) == WM_CREATE) {
    InstallPopupEdgeHitTest(reinterpret_cast<HWND>(lp), reinterpret_cast<LPARAM>(root));
    EnumChildWindows(reinterpret_cast<HWND>(lp), InstallPopupEdgeHitTest, reinterpret_cast<LPARAM>(root));
  }
  if (message == WM_NCDESTROY) RemoveWindowSubclass(window, PopupEdgeHitTest, id);
  return DefSubclassProc(window, message, wp, lp);
}

// 弹窗身份：「扩展 id + 页面路径 + 面板名」，用来查上次的大小和位置。
//
// 太郎一份 popup/main.html 服务窗口栏 / 导出记录 / 设置好几个面板，面板名在
// query 里，尾巴还挂着 tabId（WindowPanel687525262）。tabId 每次开都不一样，
// 不剥掉就等于每次都是「新窗口」，记了等于没记。
//
// 只认扩展页面。普通 window.open 的尺寸是页面按内容自己要求的（Mobage 登录
// 确认窗就固定一小条），套上用户随手拖过的大小反而把按钮挤出可视区。
std::string PopupGeometryKey(const std::string& url) {
  static constexpr std::string_view kScheme = "chrome-extension://";
  if (url.compare(0, kScheme.size(), kScheme) != 0) {
    return {};
  }
  const size_t path_start = url.find('/', kScheme.size());
  if (path_start == std::string::npos) {
    return {};
  }
  size_t path_end = url.find_first_of("?#", path_start);
  if (path_end == std::string::npos) {
    path_end = url.size();
  }
  std::string key = url.substr(kScheme.size(), path_end - kScheme.size());
  if (path_end < url.size() && url[path_end] == '?') {
    size_t query_end = url.find('#', path_end + 1);
    if (query_end == std::string::npos) {
      query_end = url.size();
    }
    std::string panel = url.substr(path_end + 1, query_end - path_end - 1);
    while (!panel.empty() &&
           std::isdigit(static_cast<unsigned char>(panel.back()))) {
      panel.pop_back();
    }
    if (!panel.empty()) {
      key += "?" + panel;
    }
  }
  return key;
}

// 上次记下来的矩形拉回屏幕之内。
//
// 坐标全用 Qt 的 DIP——move()/resize() 吃的就是这套，Win32 的工作区是物理
// 像素，150% 下发言「够得着」会判错。
//
// 只要求标题栏那条带子落在某个显示器的可用区里，那就还抓得到；完全够不着
// （副屏拔了、分辨率改了）就拉回主屏可用区居中。
QRect FitRememberedRect(int x, int y, int width, int height, int min_width) {
  const QRect grab_band(x, y, width, kTitleBarHeight + 10);
  QScreen* home = nullptr;
  for (QScreen* screen : QGuiApplication::screens()) {
    if (screen->availableGeometry().intersects(grab_band)) {
      home = screen;
      break;
    }
  }
  const bool reachable = home != nullptr;
  if (home == nullptr) {
    home = QGuiApplication::primaryScreen();
  }
  if (home == nullptr) {
    return QRect(x, y, width, height);
  }
  const QRect area = home->availableGeometry();
  const int clamped_width =
      std::clamp(width, min_width, std::max(min_width, area.width()));
  const int clamped_height =
      std::clamp(height, kMinWindowHeight,
                 std::max(kMinWindowHeight, area.height()));
  if (reachable) {
    return QRect(x, y, clamped_width, clamped_height);
  }
  QPoint centered = area.center() - QPoint(clamped_width / 2, clamped_height / 2);
  centered.setX(std::clamp(centered.x(), area.left(),
                           std::max(area.left(), area.right() - clamped_width + 1)));
  centered.setY(std::clamp(centered.y(), area.top(),
                          std::max(area.top(), area.bottom() - clamped_height + 1)));
  return QRect(centered, QSize(clamped_width, clamped_height));
}

class PopupWindow;

std::map<HWND, QPointer<PopupWindow>>& PopupWindows();

// CEF 弹窗 browser 的原生子窗口就挂在它上面。和游戏视口一样按物理像素对齐，
// 窗口拖动时不需要重算，只有尺寸变化才通知 CEF。
class PopupBrowserView : public QWidget {
 public:
  explicit PopupBrowserView(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAutoFillBackground(true);
    const auto apply = [this] {
      QPalette palette = this->palette();
      palette.setColor(QPalette::Window,
                       ui::Role(ElaThemeType::WindowBase));
      setPalette(palette);
    };
    apply();
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [apply](ElaThemeType::ThemeMode) { apply(); });
  }

  HWND native_handle() { return reinterpret_cast<HWND>(winId()); }

  RECT pixel_bounds() const {
    const qreal ratio = devicePixelRatioF();
    RECT rect = {};
    rect.right = static_cast<LONG>(std::lround(width() * ratio));
    rect.bottom = static_cast<LONG>(std::lround(height() * ratio));
    return rect;
  }

  void SyncBrowserBounds() {
    ResizePopupBrowser(native_handle(), pixel_bounds());
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    SyncBrowserBounds();
  }
};

// 网页弹窗的顶层窗口。标题栏、表面、不透明度都走外壳同一套画法，
// 和关于 / 设置窗口放一起看不出是两套程序。
class PopupWindow : public QWidget, public QAbstractNativeEventFilter {
 public:
  PopupWindow(QWidget* owner,
              const PopupWindowRequest& request,
              bool always_on_top, PopupWindowOptions options);
  ~PopupWindow() override;

  HWND host_handle() const { return host_handle_; }
  void ShowForBrowser();
  void CloseFromBrowser();
  bool IsTarouFor(QWidget* owner) const { return options_.tarou_panel && dock_owner_ == owner; }
  bool FollowsOwner() const {
    return options_.tarou_panel && options_.tarou_group_with_main_window;
  }
  bool closing() const { return closing_requested_ || closed_by_browser_; }
  void UpdateTarouDock();
  void SetAlwaysOnTop(bool enabled);
  bool HandleZoomWheel(HWND root, int delta);
  void FinishLoading() {
    initial_geometry_pending_ = false;
    if (zoom_steps_ != 0) ApplyContentZoom();
    UpdateTarouDock();
    ScheduleGeometrySave();
  }
  bool nativeEventFilter(const QByteArray&, void*, qintptr*) override;
  bool eventFilter(QObject*, QEvent*) override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void closeEvent(QCloseEvent* event) override;
  void changeEvent(QEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  void moveEvent(QMoveEvent* event) override;
  // 同关于窗口：客户区铺满 HWND，系统非客户区不再画灰环。
  bool nativeEvent(const QByteArray& eventType,
                   void* message,
                   qintptr* result) override;

 private:
  // 拦住绕过 Qt 的改尺寸：把窗口矩形抬回最小值（物理像素）。
  void ClampResizeBelowMinimum(HWND window, WINDOWPOS* position);
  void ApplyContentZoom();
  void UpdatePinButton();
  void FollowOwnerWindowState();
  int MinimumWindowWidth() const {
    return options_.tarou_panel ? kMinTarouWidth : kMinWindowWidth;
  }
  // 几何记忆：拖动 / 缩放时顺延写盘，关闭前无条件补一次。
  void ScheduleGeometrySave();
  void SaveGeometryNow();

  ElaAppBar* app_bar_ = nullptr;
  ElaIconButton* pin_button_ = nullptr;
  PopupBrowserView* content_ = nullptr;
  HWND host_handle_ = nullptr;
  // 顶层 HWND 在建窗口时缓存下来，消息回调里只用这个值。
  // 在 nativeEvent 里调 winId() 是会崩的：平台窗口还没建完时，消息已经在
  // 往里派发了，winId() 会再触发一次创建，qwindows.dll 对着空的平台窗口
  // 取句柄 → ACCESS_VIOLATION（太郎窗口栏那条路径实测崩在 nativeEvent+0x88）。
  HWND top_level_hwnd_ = nullptr;
  // 用户按了关闭：窗口先藏起来，等 CEF 的 OnBeforeClose 回来再销对象。
  bool closing_requested_ = false;
  bool closed_by_browser_ = false;
  // 拦截日志只报前几次，改尺寸的来源若持续骚扰，日志不能把它刷满。
  int resize_clamp_logs_ = 0;
  // 最后一次还合法的客户区尺寸：塌下去的时候按它恢复。
  QSize last_valid_size_;
  bool size_restore_pending_ = false;
  // 上次大小和位置的记录键（空 = 这一类弹窗不记）。
  std::string geometry_key_;
  // 构造函数里那几次 resize/move 不算「用户摆的」，建完才允许回写。
  bool geometry_memory_ready_ = false;
  QTimer* geometry_save_timer_ = nullptr;
  bool pinned_ = false;
  bool minimized_with_owner_ = false;
  QPointer<QWidget> dock_owner_;
  HWND owner_hwnd_ = nullptr;
  ShellWindowId shell_window_ = 0;
  PopupWindowOptions options_;
  int zoom_wheel_delta_ = 0;
  int zoom_steps_ = 0;
  bool dock_moving_ = false;
  int dock_offset_y_ = 0;
  bool initial_geometry_pending_ = false;
  RECT normal_native_geometry_{};
  bool user_moving_ = false;
  bool moving_docked_pair_ = false;
  bool dpi_changing_ = false;
  bool MoveDockedPair(const RECT* proposed);
  void ConstrainTarouDock(WINDOWPOS* position);
};

std::map<HWND, QPointer<PopupWindow>>& PopupWindows() {
  static std::map<HWND, QPointer<PopupWindow>> windows;
  return windows;
}

PopupWindow* FindPopupWindow(HWND host_window) {
  if (host_window == nullptr) {
    return nullptr;
  }
  const auto it = PopupWindows().find(host_window);
  return it != PopupWindows().end() ? it->second.data() : nullptr;
}

bool HandlePopupZoomWheel(HWND root, WPARAM wheel) {
  for (const auto& entry : PopupWindows()) {
    if (entry.second &&
        entry.second->HandleZoomWheel(root, GET_WHEEL_DELTA_WPARAM(wheel))) {
      return true;
    }
  }
  return false;
}

bool PopupWindow::HandleZoomWheel(HWND root, int delta) {
  if (root != top_level_hwnd_ || !options_.tarou_panel || closing()) return false;
  zoom_wheel_delta_ += delta;
  const int steps = zoom_wheel_delta_ / WHEEL_DELTA;
  zoom_wheel_delta_ %= WHEEL_DELTA;
  if (steps != 0) {
    zoom_steps_ = std::clamp(zoom_steps_ + steps, -7, 8);
    QTimer::singleShot(0, this, [this] {
      if (!closing()) ApplyContentZoom();
    });
  }
  return true;
}

void PopupWindow::ApplyContentZoom() {
  SetPopupContentZoom(host_handle_, qRound(100 * std::pow(1.2, zoom_steps_)));
}

PopupWindow::PopupWindow(QWidget* owner,
                         const PopupWindowRequest& request,
                         bool always_on_top, PopupWindowOptions options)
    : QWidget(nullptr), pinned_(always_on_top), dock_owner_(owner),
      shell_window_(request.window), options_(std::move(options)) {
  setWindowFlags(FollowsOwner() ? Qt::Tool : Qt::Window);
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowTitle(QStringLiteral("Grancypher"));
  setProperty("GrancypherCustomFrame", true);
  setProperty("GrancypherShellWindow", true);
  if (always_on_top && !options_.tarou_panel) {
    setWindowFlag(Qt::WindowStaysOnTopHint, true);
  }
  if (owner != nullptr) {
    setWindowIcon(owner->windowIcon());
  }

  // 弹窗可缩放：登录页偶尔要求更宽的视口，旧版 BrowserPopupWindow 也能拖。
  app_bar_ = new ElaAppBar(this);
  app_bar_->setAppBarHeight(kTitleBarHeight);
  app_bar_->setIsFixedSize(false);
  app_bar_->setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                                 ElaAppBarType::MaximizeButtonHint |
                                 ElaAppBarType::CloseButtonHint);
  pin_button_ = new ElaIconButton(ElaIconType::Thumbtack, 14, 32, 28, app_bar_);
  pin_button_->setObjectName(QStringLiteral("popupPinButton"));
  pin_button_->setAccessibleName(Tr("置顶此窗口"));
  pin_button_->setFocusPolicy(Qt::NoFocus);
  pin_button_->setBorderRadius(4);
  pin_button_->setCheckable(true);
  UpdatePinButton();
  QObject::connect(pin_button_, &QAbstractButton::toggled, this, [this](bool checked) {
    if (options_.set_tarou_always_on_top) {
      options_.set_tarou_always_on_top(checked);
      UpdatePinButton();
    } else {
      SetAlwaysOnTop(checked);
    }
  });
  app_bar_->setCustomWidget(ElaAppBarType::RightArea, pin_button_);
  EnsureShellBackdrop(this);
  TrackWindowOpacity(this);
  ApplyWindowOpacity(this, LastWindowOpacity());

  auto* root = new QVBoxLayout(this);
  root->setContentsMargins(kResizeGripWidth, 1, kResizeGripWidth,
                           kResizeGripWidth);
  root->setSpacing(0);
  content_ = new PopupBrowserView(this);
  root->addWidget(content_, 1);
  // 句柄必须在窗口真正显示之前拿到：ShowPopupWindow 之前浏览器已经挂在
  // 这个 HWND 上了。
  host_handle_ = content_->native_handle();
  top_level_hwnd_ = reinterpret_cast<HWND>(winId());
  // A normal top-level Tarou window shares the process taskbar group.
  PopupWindows()[host_handle_] = this;

  setMinimumSize(MinimumWindowWidth(), kMinWindowHeight);
  geometry_key_ = PopupGeometryKey(request.url);
  if (options_.tarou_panel) {
    const auto slash = geometry_key_.find('/');
    if (slash != std::string::npos)
      geometry_key_ = geometry_key_.substr(0, slash) + "/src/views/popup/main.html?WindowPanel";
  }
  PopupWindowGeometry requested;
  const QVariant high_dpi = qApp->property("GrancypherHighDpiOptimization");
  const qreal initial_scale = !high_dpi.isValid() || high_dpi.toBool() ? 1.0 : 1.0 / devicePixelRatioF();
  requested.width = std::max(MinimumWindowWidth(), qRound(request.width * initial_scale) + 2 * kResizeGripWidth);
  requested.height = std::max(kMinWindowHeight, qRound(request.height * initial_scale) + kTitleBarHeight + 1 + kResizeGripWidth);
  // 用户上次摆的尺寸优先于扩展每次都要的那个数（太郎窗口栏固定报 360x800）。
  const PopupWindowGeometry remembered =
      RestorePopupGeometry(geometry_key_, requested, shell_window_);
  const bool used_memory = remembered.has_position ||
                           remembered.width != requested.width ||
                           remembered.height != requested.height;

  QRect place(QPoint(remembered.x, remembered.y),
              QSize(std::max(MinimumWindowWidth(), remembered.width),
                    std::max(kMinWindowHeight, remembered.height)));
  if (remembered.has_position) {
    place = FitRememberedRect(place.x(), place.y(), place.width(), place.height(),
                              MinimumWindowWidth());
  }
  resize(place.size());
  last_valid_size_ = size();

  if (!remembered.has_position) {
    QWidget* owner_window = owner != nullptr ? owner->window() : nullptr;
    QScreen* screen = owner_window != nullptr ? owner_window->screen()
                                              : QGuiApplication::primaryScreen();
    const QRect area = screen != nullptr
                           ? screen->availableGeometry()
                           : QRect(0, 0, place.width(), place.height());
    QPoint target;
    if (owner_window != nullptr) {
      target = owner_window->frameGeometry().center() - rect().center();
    } else if (screen != nullptr) {
      target = area.center() - rect().center();
    }
    target.setX(std::clamp(target.x(), area.left(),
                           std::max(area.left(), area.right() - place.width() + 1)));
    target.setY(std::clamp(target.y(), area.top(),
                           std::max(area.top(), area.bottom() - place.height() + 1)));
    place.moveTo(target);
  }
  move(place.topLeft());
  if (options_.tarou_panel) {
    // Hidden Qt windows defer their native move/resize until show(). Materialize
    // the requested rectangle before recording the authoritative native bounds.
    const QRect native = QHighDpi::toNativePixels(place, windowHandle());
    SetWindowPos(top_level_hwnd_, nullptr, native.x(), native.y(), native.width(), native.height(),
                 SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
  }
  if (options_.tarou_panel && owner) {
    owner_hwnd_ = reinterpret_cast<HWND>(owner->winId());
    RECT owner_rect{}, popup_rect{};
    GetWindowRect(owner_hwnd_, &owner_rect);
    GetWindowRect(top_level_hwnd_, &popup_rect);
    dock_offset_y_ = remembered.has_position ? popup_rect.top - owner_rect.top : 0;
    owner->installEventFilter(this);
    qApp->installNativeEventFilter(this);
    UpdateTarouDock();
  }

  LogApp("网页弹窗：窗口已创建 " + std::to_string(place.width()) + "x" +
         std::to_string(place.height()) + " @ " + std::to_string(place.x()) + "," +
         std::to_string(place.y()) +
         (used_memory ? "（沿用上次的几何）" : "") +
         (request.name.empty() ? "" : " name=" + request.name));
  // 构造函数里这几下 resize/move 不是用户摆的，建完了才开始记。
  GetWindowRect(top_level_hwnd_, &normal_native_geometry_);
  initial_geometry_pending_ = options_.tarou_panel;
  geometry_memory_ready_ = true;
}

PopupWindow::~PopupWindow() {
  if (options_.tarou_panel) qApp->removeNativeEventFilter(this);
  if (host_handle_ != nullptr) {
    PopupWindows().erase(host_handle_);
    host_handle_ = nullptr;
  }
  LogApp("网页弹窗：窗口已销毁");
}

void PopupWindow::UpdatePinButton() {
  const QSignalBlocker blocker(pin_button_);
  pin_button_->setChecked(pinned_);
  pin_button_->setIsSelected(pinned_);
  pin_button_->setFluentGlyph(pinned_ ? ElaFluentIcon::Glyph::kPin : ElaFluentIcon::Glyph::kUnpin);
  pin_button_->setToolTip(pinned_ ? Tr("取消此窗口置顶") : Tr("置顶此窗口"));
}

void PopupWindow::SetAlwaysOnTop(bool enabled) {
  if (top_level_hwnd_ &&
      SetWindowPos(top_level_hwnd_, enabled ? HWND_TOPMOST : HWND_NOTOPMOST,
                   0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE)) {
    pinned_ = enabled;
  }
  UpdatePinButton();
}

void PopupWindow::ShowForBrowser() {
  if (closing_requested_) {
    // 用户在 browser 建好之前就点了关闭：现在内核那边有东西可关了。
    ClosePopupBrowserWindow(host_handle_);
    return;
  }
  UpdateTarouDock();
  if (FollowsOwner() && dock_owner_ && dock_owner_->isMinimized()) {
    minimized_with_owner_ = true;
    showMinimized();
  } else {
    show();
    UpdateTarouDock();
    raise();
    activateWindow();
  }
  if (options_.tarou_panel) SetAlwaysOnTop(pinned_);
  content_->SyncBrowserBounds();
  const auto install_resize_hits = [this] {
    if (!top_level_hwnd_ || !host_handle_) return;
    InstallPopupEdgeHitTest(host_handle_, reinterpret_cast<LPARAM>(top_level_hwnd_));
    EnumChildWindows(host_handle_, InstallPopupEdgeHitTest, reinterpret_cast<LPARAM>(top_level_hwnd_));
  };
  install_resize_hits();
  QTimer::singleShot(100, this, install_resize_hits);
  LogApp("网页弹窗：已显示");
}

void PopupWindow::CloseFromBrowser() {
  // browser 已经没了：先把句柄摘掉，closeEvent 里就不要再回调内核。
  if (host_handle_ != nullptr) {
    PopupWindows().erase(host_handle_);
    host_handle_ = nullptr;
  }
  closed_by_browser_ = true;
  // 一律排队到事件循环再关，绝不在回调里同步 close()。这个函数是从 CEF 的
  // OnBeforeClose 里进来的，那一刻内核还在拆弹窗 browser 和它的原生窗口；
  // 同步 close() 会让 Qt 立刻隐藏/销毁宿主窗口，Windows 在销毁过程中派发的
  // 消息又回到正在拆的内核窗口上，触发 libcef 的 CHECK 断言——实测登录页
  // 自己调 window.close() 时整个进程直接退出（崩溃点 libcef.dll，日志停在
  // 「网页弹窗已关闭，销毁宿主窗口」）。等这一轮事件跑完，browser 已经彻底
  // 没了，再关就是纯 Qt 操作。
  QPointer<PopupWindow> self(this);
  QTimer::singleShot(0, this, [self] {
    if (self != nullptr) {
      self->close();
    }
  });
}

void PopupWindow::paintEvent(QPaintEvent* event) {
  (void)event;
  QPainter painter(this);
  ui::PaintWindowBackdrop(painter, rect());
}

void PopupWindow::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  if (isMinimized() || (top_level_hwnd_ && ::IsIconic(top_level_hwnd_))) return;
  if (width() >= MinimumWindowWidth() && height() >= kMinWindowHeight) {
    if (!closing_requested_) {
      last_valid_size_ = size();
      ScheduleGeometrySave();
    }
    return;
  }
  if (closed_by_browser_ || closing_requested_ || size_restore_pending_) {
    return;
  }
  // WM_WINDOWPOSCHANGING 那道兜底没吃住（比如改的是 Qt 自己的尺寸），
  // 排队回抬一次：正在处理 WM_SIZE 时同步 resize 会重入布局。
  size_restore_pending_ = true;
  const QSize target = last_valid_size_.isValid()
                           ? last_valid_size_
                           : QSize(MinimumWindowWidth(), kMinWindowHeight);
  ++resize_clamp_logs_;
  if (resize_clamp_logs_ <= 5) {
    LogApp("网页弹窗：窗口塌到 " + std::to_string(width()) + "x" +
           std::to_string(height()) + "（低于最小 " +
           std::to_string(MinimumWindowWidth()) + "x" +
           std::to_string(kMinWindowHeight) + "），恢复到 " +
           std::to_string(target.width()) + "x" + std::to_string(target.height()) +
           "（第 " + std::to_string(resize_clamp_logs_) + " 次）");
  }
  QPointer<PopupWindow> self(this);
  QTimer::singleShot(0, this, [self, target] {
    if (self == nullptr || self->closed_by_browser_ || self->closing_requested_) {
      return;
    }
    self->size_restore_pending_ = false;
    if (self->isMinimized() ||
        (self->top_level_hwnd_ && ::IsIconic(self->top_level_hwnd_))) return;
    // Construction may already have assigned the requested/remembered size
    // since this recovery was queued. Do not overwrite it with an old minimum.
    if (self->width() >= self->MinimumWindowWidth() && self->height() >= kMinWindowHeight) return;
    self->resize(self->last_valid_size_.isValid() ? self->last_valid_size_ : target);
  });
}

void PopupWindow::moveEvent(QMoveEvent* event) {
  QWidget::moveEvent(event);
  ScheduleGeometrySave();
}

void PopupWindow::changeEvent(QEvent* event) {
  QWidget::changeEvent(event);
  if (event->type() == QEvent::WindowStateChange && options_.tarou_docking &&
      !isMinimized() && !isMaximized() && !isFullScreen()) {
    QTimer::singleShot(0, this, [this] { UpdateTarouDock(); });
  }
}

bool PopupWindow::MoveDockedPair(const RECT* proposed) {
  if (!proposed || !user_moving_ || dock_moving_ || dpi_changing_ ||
      !geometry_memory_ready_ || closing() || !options_.tarou_docking ||
      !dock_owner_ || !IsWindow(owner_hwnd_) || IsIconic(owner_hwnd_) ||
      IsZoomed(owner_hwnd_) || dock_owner_->isFullScreen() ||
      IsIconic(top_level_hwnd_) || IsZoomed(top_level_hwnd_) ||
      options_.tarou_docking().mode == TarouDockMode::kNone) {
    return false;
  }
  RECT owner{}, popup{};
  if (!GetWindowRect(owner_hwnd_, &owner) ||
      !GetWindowRect(top_level_hwnd_, &popup)) {
    return false;
  }
  const int dx = proposed->left - popup.left;
  const int dy = proposed->top - popup.top;
  // Keep the two windows together while Windows tracks the mouse. Apply
  // docking constraints again when the drag ends.
  const bool was_moving = moving_docked_pair_;
  moving_docked_pair_ = true;
  const BOOL moved = SetWindowPos(owner_hwnd_, nullptr, owner.left + dx,
                                  owner.top + dy, 0, 0,
                                  SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  if (!moved) moving_docked_pair_ = was_moving;
  return moved != FALSE;
}

void PopupWindow::ConstrainTarouDock(WINDOWPOS* position) {
  if (!position || !geometry_memory_ready_ || !options_.tarou_docking ||
      !dock_owner_ || !IsWindow(owner_hwnd_) || !IsWindow(top_level_hwnd_) ||
      IsIconic(owner_hwnd_) || IsIconic(top_level_hwnd_) || IsZoomed(top_level_hwnd_) ||
      position->x == -32000 || closing()) return;
  if ((position->flags & SWP_NOMOVE) && (position->flags & SWP_NOSIZE)) return;
  const auto state = options_.tarou_docking();
  if (state.mode == TarouDockMode::kNone) return;
  RECT owner{}, current{};
  GetWindowRect(owner_hwnd_, &owner);
  GetWindowRect(top_level_hwnd_, &current);
  MONITORINFO monitor{sizeof(MONITORINFO)};
  if (!GetMonitorInfoW(MonitorFromWindow(owner_hwnd_, MONITOR_DEFAULTTONEAREST), &monitor)) return;
  const QRect bookmarks = QHighDpi::toNativePixels(state.bookmarks, dock_owner_->windowHandle());
  const int width = (position->flags & SWP_NOSIZE) ? current.right - current.left : position->cx;
  const int height = (position->flags & SWP_NOSIZE) ? current.bottom - current.top : position->cy;
  if (!dock_moving_ && !(position->flags & SWP_NOMOVE)) dock_offset_y_ = position->y - owner.top;
  const auto placement = PlaceTarouPanel(
      {owner.left, owner.top, owner.right - owner.left, owner.bottom - owner.top},
      {monitor.rcWork.left, monitor.rcWork.top, monitor.rcWork.right - monitor.rcWork.left,
       monitor.rcWork.bottom - monitor.rcWork.top},
      {bookmarks.x(), bookmarks.y(), bookmarks.width(), bookmarks.height()},
      width, height, dock_offset_y_, state.mode == TarouDockMode::kLeft, state.auto_flip);
  position->flags &= ~SWP_NOMOVE;
  position->x = placement.x;
  position->y = placement.y;
}

void PopupWindow::UpdateTarouDock() {
  if (dock_moving_ || moving_docked_pair_ || !top_level_hwnd_ ||
      !options_.tarou_docking || closing()) return;
  dock_moving_ = true;
  if (options_.tarou_docking().mode == TarouDockMode::kNone) { dock_moving_ = false; return; }
  RECT current{};
  GetWindowRect(top_level_hwnd_, &current);
  WINDOWPOS position{top_level_hwnd_, nullptr, current.left, current.top,
                     current.right - current.left, current.bottom - current.top,
                     SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE | SWP_NOSIZE};
  ConstrainTarouDock(&position);
  if (position.x != current.left || position.y != current.top)
    SetWindowPos(top_level_hwnd_, nullptr, position.x, position.y, 0, 0, position.flags);
  dock_moving_ = false;
}

bool PopupWindow::nativeEventFilter(const QByteArray&, void* message, qintptr*) {
  const MSG* msg = static_cast<const MSG*>(message);
  if (msg && msg->hwnd == owner_hwnd_ && msg->message == WM_WINDOWPOSCHANGED) UpdateTarouDock();
  return false;
}

bool PopupWindow::eventFilter(QObject* watched, QEvent* event) {
  if (watched == dock_owner_) {
    if (event->type() == QEvent::DynamicPropertyChange &&
        static_cast<QDynamicPropertyChangeEvent*>(event)->propertyName() == "GrancypherBookmarkDockSpan") {
      UpdateTarouDock();
    } else if (FollowsOwner() && (event->type() == QEvent::WindowStateChange ||
                                 event->type() == QEvent::WindowActivate)) {
      QTimer::singleShot(0, this, [this] { FollowOwnerWindowState(); });
    }
  }
  return QWidget::eventFilter(watched, event);
}

void PopupWindow::FollowOwnerWindowState() {
  if (!FollowsOwner() || !dock_owner_ || !isVisible() || closing()) return;
  if (dock_owner_->isMinimized()) {
    if (!isMinimized()) {
      minimized_with_owner_ = true;
      setWindowState(windowState() | Qt::WindowMinimized);
    }
    return;
  }

  const bool owner_active = GetForegroundWindow() == owner_hwnd_;
  if (isMinimized() && (minimized_with_owner_ || owner_active)) {
    minimized_with_owner_ = false;
    if (isMaximized()) {
      setWindowState(windowState() & ~Qt::WindowMinimized);
      if (owner_active && GetForegroundWindow() == top_level_hwnd_)
        SetForegroundWindow(owner_hwnd_);
    } else {
      ShowWindow(top_level_hwnd_, SW_SHOWNOACTIVATE);
    }
    UpdateTarouDock();
  }
  // Bring the pair forward while leaving keyboard focus in the main window.
  if (owner_active && !isMinimized()) {
    SetWindowPos(top_level_hwnd_, HWND_TOP, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
  }
}

void PopupWindow::ScheduleGeometrySave() {
  // 建窗口过程中的那几下 resize/move 不是用户摆的，不能当成「上次的几何」
  // 记下去；没有身份的弹窗（普通 window.open）压根不记。
  if (!geometry_memory_ready_ || initial_geometry_pending_ || geometry_key_.empty() || closing_requested_) {
    return;
  }
  if (geometry_save_timer_ == nullptr) {
    geometry_save_timer_ = new QTimer(this);
    geometry_save_timer_->setSingleShot(true);
    geometry_save_timer_->setInterval(kGeometrySaveDelayMs);
    QPointer<PopupWindow> self(this);
    QObject::connect(geometry_save_timer_, &QTimer::timeout, this, [self] {
      if (self != nullptr) {
        self->SaveGeometryNow();
      }
    });
  }
  // 拖动每帧都顺延，松手之后才真的写盘。
  geometry_save_timer_->start();
}

void PopupWindow::SaveGeometryNow() {
  if (geometry_key_.empty()) {
    return;
  }
  if (geometry_save_timer_ != nullptr) {
    geometry_save_timer_->stop();
  }
  // 最大化时 pos()/size() 是铺满屏幕那一圈，记下来下次开就是一整屏。
  // normalGeometry() 是「还原态」，和主窗口存 rcNormalPosition 同一个道理。
  QRect rect = (isMaximized() || isMinimized())
                         ? normalGeometry() : QRect(pos(), size());
  if (!isMaximized() && !isMinimized() && top_level_hwnd_) {
    RECT native{};
    if (GetWindowRect(top_level_hwnd_, &native))
      rect = QHighDpi::fromNativePixels(QRect(native.left, native.top,
          native.right - native.left, native.bottom - native.top), windowHandle());
  }
  if (rect.width() < MinimumWindowWidth() || rect.height() < kMinWindowHeight) {
    return;  // 塌成一丁点的那一帧不记
  }
  PopupWindowGeometry geometry;
  geometry.width = rect.width();
  geometry.height = rect.height();
  geometry.has_position = true;
  geometry.x = rect.x();
  geometry.y = rect.y();
  RememberPopupGeometry(geometry_key_, geometry, shell_window_);
}

bool PopupWindow::nativeEvent(const QByteArray& eventType,
                              void* message,
                              qintptr* result) {
  // 先做尺寸兜底：只改 WINDOWPOS，不消费消息，标题栏那边照旧处理。
  if (message != nullptr && eventType == "windows_generic_MSG") {
    const MSG* msg = static_cast<const MSG*>(message);
    if (msg->hwnd == top_level_hwnd_ && options_.tarou_panel) {
      if (msg->message == WM_ENTERSIZEMOVE) user_moving_ = true;
      if (msg->message == WM_EXITSIZEMOVE) {
        user_moving_ = false;
        if (moving_docked_pair_) {
          moving_docked_pair_ = false;
          UpdateTarouDock();
        }
      }
      if (msg->message == WM_MOVING &&
          MoveDockedPair(reinterpret_cast<const RECT*>(msg->lParam))) {
        *result = TRUE;
        return true;
      }
      if (msg->message == WM_DPICHANGED) {
        dpi_changing_ = true;
        QTimer::singleShot(0, this, [this] {
          if (top_level_hwnd_) GetWindowRect(top_level_hwnd_, &normal_native_geometry_);
          dpi_changing_ = false;
          UpdateTarouDock();
        });
      }
      if (msg->message == WM_WINDOWPOSCHANGED && geometry_memory_ready_ &&
          !IsIconic(top_level_hwnd_) && !IsZoomed(top_level_hwnd_))
        GetWindowRect(top_level_hwnd_, &normal_native_geometry_);
    }
    // 内核会直接对它认为的「根窗口」改尺寸：我们的 CEF 子窗口挂在内容区上，
    // 根窗口就是这个弹窗本身。这类改法不吃 Qt 的 minimumSize（那是布局和
    // 交互缩放的约束），页面一报到很小的尺寸，窗口当场塌成一丁点。
    // WM_WINDOWPOSCHANGING 是唯一能在改之前就把它按住的时机。
    if (msg->message == WM_WINDOWPOSCHANGING && top_level_hwnd_ != nullptr &&
        msg->hwnd == top_level_hwnd_) {
      // DefWindowProc applies Qt/system minimum tracking sizes. Dock against
      // that final size, otherwise a left resize shifts its attached edge.
      const int handled = app_bar_ ? app_bar_->takeOverNativeEvent(eventType, message, result) : -1;
      ClampResizeBelowMinimum(msg->hwnd,
                              reinterpret_cast<WINDOWPOS*>(msg->lParam));
      // Chrome may restore shared window placement even after its document loads.
      // Tarou's host geometry belongs to the user; only interactive moves,
      // docking and system DPI transitions may replace it.
      auto* position = reinterpret_cast<WINDOWPOS*>(msg->lParam);
      if (options_.tarou_panel && !user_moving_ && !dock_moving_ && !dpi_changing_ &&
          geometry_memory_ready_ && !IsIconic(top_level_hwnd_) &&
          !IsZoomed(top_level_hwnd_) && position && position->x != -32000) {
        if (!(position->flags & SWP_NOMOVE)) {
          position->x = normal_native_geometry_.left;
          position->y = normal_native_geometry_.top;
        }
        if (!(position->flags & SWP_NOSIZE)) {
          position->cx = normal_native_geometry_.right - normal_native_geometry_.left;
          position->cy = normal_native_geometry_.bottom - normal_native_geometry_.top;
        }
      }
      if (!moving_docked_pair_) ConstrainTarouDock(position);
      if (handled != -1) return handled != 0;
    }
  }
  if (app_bar_ != nullptr) {
    const int handled =
        app_bar_->takeOverNativeEvent(eventType, message, result);
    if (handled != -1) {
      return handled != 0;
    }
  }
  return QWidget::nativeEvent(eventType, message, result);
}

void PopupWindow::ClampResizeBelowMinimum(HWND window, WINDOWPOS* position) {
  // Windows moves minimized windows to its iconic coordinates. Never clamp
  // that transition, otherwise a small title-bar remnant can stay on desktop.
  if (::IsIconic(window) || isMinimized() ||
      (position != nullptr && position->x == -32000 && position->y == -32000) ||
      position == nullptr || (position->flags & SWP_NOSIZE) != 0) {
    return;
  }
  // DPI 走 Win32：这里在消息回调里，不能碰 QWidget 的平台接口。
  UINT dpi = ::GetDpiForWindow(window);
  if (dpi == 0) {
    dpi = 96;
  }
  const LONG minimum_width =
      static_cast<LONG>(std::lround(static_cast<double>(MinimumWindowWidth()) * dpi / 96.0));
  const LONG minimum_height =
      static_cast<LONG>(std::lround(static_cast<double>(kMinWindowHeight) * dpi / 96.0));
  const LONG requested_width = position->cx;
  const LONG requested_height = position->cy;
  if (requested_width >= minimum_width && requested_height >= minimum_height) {
    return;
  }
  position->cx = std::max(requested_width, minimum_width);
  position->cy = std::max(requested_height, minimum_height);
  ++resize_clamp_logs_;
  // 报原始请求值：这行就是「谁把窗口压小了」的证据。
  if (resize_clamp_logs_ <= 5) {
    LogApp("网页弹窗：外部请求改成 " + std::to_string(requested_width) + "x" +
           std::to_string(requested_height) + "，已抬回 " +
           std::to_string(position->cx) + "x" + std::to_string(position->cy) +
           "（第 " + std::to_string(resize_clamp_logs_) + " 次）");
  }
}

void PopupWindow::closeEvent(QCloseEvent* event) {
  // 关之前补一次：防抖可能还差几百毫秒，用户改完大小立刻关窗就丢了。
  SaveGeometryNow();
  if (closed_by_browser_) {
    event->accept();
    return;
  }
  // 内核弹窗还活着：父窗口不能先拆（CEF 的还是它的子窗口）。
  event->ignore();
  if (closing_requested_) {
    return;
  }
  closing_requested_ = true;
  LogApp("网页弹窗：用户请求关闭，先关内核弹窗");
  hide();
  if (host_handle_ != nullptr) {
    ClosePopupBrowserWindow(host_handle_);
  }
}

}  // namespace

bool ActivateTarouPopup(QWidget* owner) {
  for (const auto& entry : PopupWindows()) {
    auto* window = entry.second.data();
    if (window && window->IsTarouFor(owner) && !window->closing()) {
      if (window->isMinimized())
        window->setWindowState(window->windowState() & ~Qt::WindowMinimized);
      window->raise();
      window->activateWindow();
      return true;
    }
  }
  return false;
}

bool CloseTarouPopup(QWidget* owner) {
  std::vector<QPointer<PopupWindow>> matching;
  for (const auto& entry : PopupWindows()) {
    auto* window = entry.second.data();
    if (window && window->IsTarouFor(owner)) {
      matching.push_back(window);
    }
  }
  for (const auto& window : matching) {
    if (window && !window->closing()) window->close();
  }
  return !matching.empty();
}

void RefreshTarouPopupDocking(QWidget* owner) {
  for (const auto& entry : PopupWindows()) {
    auto* window = entry.second.data();
    if (window && window->IsTarouFor(owner)) window->UpdateTarouDock();
  }
}

void SetTarouPopupAlwaysOnTop(QWidget* owner, bool enabled) {
  for (const auto& entry : PopupWindows()) {
    auto* window = entry.second.data();
    if (window && window->IsTarouFor(owner) && window->FollowsOwner() &&
        !window->closing())
      window->SetAlwaysOnTop(enabled);
  }
}

HWND CreatePopupWindow(QWidget* owner,
                       const PopupWindowRequest& request,
                       bool always_on_top, PopupWindowOptions options) {
  if (owner == nullptr) {
    LogApp("网页弹窗：没有宿主窗口，退回游戏区子窗口");
    return nullptr;
  }
  // 窗口保持隐藏：browser 建好之前显示会先露一块空表面。
  auto* window = new PopupWindow(owner, request, always_on_top, std::move(options));
  return window->host_handle();
}

void ShowPopupWindow(HWND host_window) {
  PopupWindow* window = FindPopupWindow(host_window);
  if (window == nullptr) {
    LogApp("网页弹窗：窗口已不存在，忽略显示请求");
    return;
  }
  window->ShowForBrowser();
}

void FinishPopupWindowLoading(HWND host_window) {
  if (auto* window = FindPopupWindow(host_window)) window->FinishLoading();
}

void SetPopupWindowPageTitle(HWND host_window, const std::string& title) {
  PopupWindow* window = FindPopupWindow(host_window);
  if (window == nullptr) {
    return;
  }
  const QString text = QString::fromStdString(title);
  window->setWindowTitle(text.trimmed().isEmpty() ? QStringLiteral("Grancypher")
                                                  : text);
}

void DestroyPopupWindow(HWND host_window) {
  PopupWindow* window = FindPopupWindow(host_window);
  if (window == nullptr) {
    return;
  }
  window->CloseFromBrowser();
}

}  // namespace grancypher
