// Copyright 2026 Grancypher. All rights reserved.
//
// Qt 外壳：ElaSkybound 组件库 + 进程内 CEF 内核。
//
// ===========================================================================
// 为什么从「纯 Win32 + Direct2D 自绘」换成 Qt Widgets
// ===========================================================================
//
// 之前的外壳是手写 Win32 窗口过程 + Direct2D 画贴图九宫格。能跑，但：
//
//   * 每加一个控件都要自己写命中测试、悬停/按下状态、焦点、无障碍。
//   * 输入框、标签页、滚动条、输入法这些「看起来简单」的东西，
//     真要做对要写掉几千行。
//   * 贴图布局全写死在代码里，改一次间距要动 C++ 再编译。
//
// 换 Qt 之后这些都由 Qt 提供：QLineEdit 自带输入法和选区，QTabBar 自带
// 拖动重排和滚动，QAbstractButton 自带键盘与无障碍。皮肤那层交给
// third_party/ElaSkybound —— 它是 ElaWidgetTools 的 Skybound 风格分支
// （象牙白 + 天青蓝 + 细金属边框），标题栏、按钮、标签页、滚动条、菜单、
// 弹窗全部是矢量绘制，图标走 ElaAwesome 字体，没有位图皮肤。
//
// ===========================================================================
// 结构
// ===========================================================================
//
//   ElaWindow（QMainWindow 派生，自带 30 高 ElaAppBar 与系统拖动/缩放）
//     └ addCentralWidget()
//         └ QHBoxLayout
//             ├ BrowserViewport        CEF 内核挂在这里（原生子窗口）
//             └ NavRail                右侧竖排导航栏（34 宽）
//
// 为什么是**右侧竖栏**而不是横向工具条：旧版 Grancypher 的
// MainWindow.xaml 就是「26 高标题栏 + 右侧 34 宽竖排导航栏 + 游戏」，
// chrome 总共只占 27 DIP。横条在窄窗口下会把书签挤到放不下（自动裁切
// 后窗口只有 ~320 DIP 宽），竖栏则完全不吃横向空间。
//
// ===========================================================================
// 和 CEF 的三处关键配合
// ===========================================================================
//
// 1. **消息泵归 Qt。** 由 QTimer 定期调 CefDoMessageLoopWork()。不能让 CEF
//    自己 CefRunMessageLoop——那会抢走进程主循环，Qt 的事件没人派发，界面
//    直接僵死。好处是 CEF 的 UI 线程仍然是主线程，cef_host.cc 里所有回调的
//    线程语义和 Win32 外壳时期完全一致，不用改。
//    external_message_pump 则必须保持关闭，原因见 cef_host.h 里的字段说明：
//    那个开关换掉的是泵本身，而 CEF 的泵几乎不跑 idle work。
//
// 2. **内核是原生子窗口。** BrowserViewport 强制 WA_NativeWindow，
//    把它的 HWND 交给 CefWindowInfo::SetAsChild。CEF 建出来的
//    Chrome_WidgetWin_1 就挂在 Qt 控件树下面，跟着 Qt 的布局走；
//    尺寸变化在 resizeEvent 里转成物理像素通知内核。
//
// 3. **避免逐像素分层窗口。** 早期透明/无边框组合导致 CEF 原生子窗口
//    屏幕空白（日志与 CDP 正常），默认外壳因此采用不透明表面。不能据此
//    推断所有透明合成都不支持子窗口：Qt 6.8 在保留原生框架时可用带 alpha
//    的 BitBlt 路径。NativeBackdropProbe 单独验证此非分层 DWM 路线；
//    实测主窗口 layered=0、alpha=1，CEF 仍绘制。普通启动不启用实验。
//
// 编译：bash grancypher/host/build_qt.sh

#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <d3d11.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cwctype>
#include <functional>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>
#include <string>
#include <vector>

#include <QtCore/QBuffer>
#include <QtCore/QByteArray>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QEvent>
#include <QtGui/QPainterPath>
#include <QtGui/QPainter>
#include <QtGui/QImage>
#include <QtGui/QImageReader>
#include "grancypher/core/url_check.h"
#include <QtGui/QRegion>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMetaObject>
#include <QtCore/QPointer>
#include <QtCore/QSet>
#include <QtCore/QString>
#include <QtCore/QTimer>
#include <QtCore/QWinEventNotifier>
#include "grancypher/host/extension_preferences_watch.h"
#include "grancypher/host/welcome_window.h"
#include <QtCore/QUrl>
#include <QtGui/QAction>
#include <QtGui/QColor>
#include <QtGui/QDesktopServices>
#include <QtGui/QIcon>
#include <QtGui/QKeySequence>
#include <QtGui/QMouseEvent>
#include <QtGui/QPixmap>
#include <QtGui/QShortcut>
#include <QtGui/QResizeEvent>
#include <QtGui/QStyleHints>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QApplication>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QToolButton>
#include <QtCore/QJsonArray>
#include <QtCore/QProcess>
#include <QtWidgets/QWidgetAction>
#include <QtWidgets/QLabel>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWidget>

#include <ElaAppBar.h>
#include <ElaDialog.h>
#include <ElaFluentIcon.h>
#include <ElaIconButton.h>
#include <ElaMessageBar.h>
#include <ElaProgressBar.h>
#include <ElaPushButton.h>
#include <ElaText.h>

#include "include/cef_version.h"
#include <ElaSkybound.h>
#include <ElaTheme.h>
#include <ElaWindow.h>

#include "base/files/file_util.h"
#include "grancypher/core/app_settings.h"
#include "grancypher/core/bookmark_native_mirror.h"
#include "grancypher/core/bookmark_store.h"
#include "grancypher/core/kernel_command_line.h"
#include "grancypher/core/profile_manager.h"
#include "grancypher/host/browser_cdp.h"
#include "grancypher/host/about_window.h"
#include "grancypher/host/changelog_window.h"
#include "grancypher/host/bookmark_actions.h"
#include "grancypher/host/bookmark_add_dialog.h"
#include "grancypher/host/bookmark_bar.h"
#include "grancypher/host/bookmark_manager.h"
#include "grancypher/host/browser_data.h"
#include "grancypher/host/bookmark_visuals.h"
#include "grancypher/host/address_bar.h"
#include "grancypher/host/cef_host.h"
#include "grancypher/host/process_disguise.h"
#include "grancypher/host/ui_localization.h"
#include "grancypher/core/localization.h"
#include "grancypher/host/update_service.h"
#include "grancypher/host/extension_host.h"
#include "grancypher/host/extension_action_button.h"
#include "grancypher/host/extension_badge.h"
#include "grancypher/host/extension_manager.h"
#include "grancypher/host/extension_menu.h"
#include "grancypher/host/icon_manager.h"
#include "grancypher/host/extension_panel.h"
#include "grancypher/host/extension_view.h"
#include "grancypher/host/floating_bookmarks.h"
#include <QtCore/QAbstractNativeEventFilter>
#include "grancypher/host/game_fit_math.h"
#include "grancypher/host/global_hotkey.h"
#include "grancypher/host/boss_visibility.h"
#include "grancypher/host/host_log.h"
#include "grancypher/host/performance_timing.h"
#include "grancypher/host/low_usage.h"
#include "grancypher/host/managed_cache.h"
#include "grancypher/host/mouse_shortcut.h"
#include "grancypher/host/nav_rail.h"
#include "grancypher/host/page_bridge.h"
#include "grancypher/host/settings_dialog.h"
#include "grancypher/host/sidebar_bookmarks.h"
#include "grancypher/host/window_opacity.h"
#include "grancypher/host/native_backdrop_probe.h"
#include "grancypher/host/shell_dialog.h"
#include "grancypher/host/system_cursor_splitter.h"
#include "grancypher/host/popup_menu.h"
#include "grancypher/host/popup_window.h"
#include "grancypher/host/restart_prompt.h"
#include "grancypher/host/ui_surface.h"
#include "grancypher/host/window_state.h"

namespace {

using grancypher::LogApp;
using grancypher::LogIfEnabled;
using grancypher::Narrow;

constexpr char kWindowTitle[] = "Grancypher";
constexpr char kHomeUrl[] = "https://game.granbluefantasy.jp/";

// 同一配置的实例互斥量 / 激活事件名。
//
// 用配置目录的哈希而不是配置名：两份便携版可能用同名配置，但物理目录不同，
// 它们的 CEF cache 不冲突，应该允许同时运行。Windows 路径大小写不敏感，
// 先统一小写再哈希，避免同一个目录算出两个名字。
std::wstring InstanceObjectName(const std::wstring& profile_directory,
                                const wchar_t* suffix) {
  unsigned long long hash = 1469598103934665603ull;
  for (wchar_t ch : profile_directory) {
    hash ^= static_cast<unsigned long long>(::towlower(ch));
    hash *= 1099511628211ull;
  }
  wchar_t digits[32] = {};
  // user32 的 wsprintf 不认 C 的 "ll" 长度修饰符（它只认 I64），写 "%016llX"
  // 会原样输出 "lX"——所有配置拿到同一个名字，单实例保护就变成全局互斥。
  ::wsprintfW(digits, L"%016I64X", hash);
  return std::wstring(L"Local\\Grancypher") + suffix + L"_" + digits;
}

// 当前环境能不能建出 D3D11 硬件设备。
//
// 虚拟机 / 远程桌面通常只有 WARP 软件实现，`D3D11CreateDevice(HARDWARE)`
// 直接失败。此时 Chromium 的 GPU 进程会反复崩溃并退回软件渲染
// （cef_internal.log 里是 "Failed to create shared context for
// virtualization"），加载会明显变慢。
bool HasUsableHardwareGpu() {
  ID3D11Device* device = nullptr;
  const HRESULT hr = ::D3D11CreateDevice(
      nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
      D3D11_SDK_VERSION, &device, nullptr, nullptr);
  if (device != nullptr) {
    device->Release();
  }
  return SUCCEEDED(hr);
}

// 标题栏与竖栏的尺寸。
//
// 标题栏 30：旧版 Grancypher 是 26，Ela 默认 45。取 30 是因为 ElaAppBar 的
// 窗口按钮（最小化/最大化/关闭）在这个高度下还能保持 26 高的点击区，
// 再压到 26 按钮就贴边了。vendor 里已经把按钮从 38x32 改到 34x26 配合它。
//
// 竖栏的尺寸（宽 34、按钮 28、图标 15、间距 2、边距 3、圆角 4）搬到
// host/nav_rail.cc 了——那里要按 `SidebarWidth` 等比缩放，还要管三段重排，
// 留在 qt_main.cc 里会和 CEF 的代码搅在一起。
constexpr int kAppBarHeight = 30;

std::wstring ExecutableDirectory() {
  wchar_t path[MAX_PATH * 4] = {};
  const DWORD length = ::GetModuleFileNameW(nullptr, path, MAX_PATH * 4);
  std::wstring full(path, length);
  const size_t slash = full.find_last_of(L'\\');
  if (slash == std::wstring::npos) {
    return std::wstring();
  }
  return full.substr(0, slash + 1);
}

// 输入框有焦点时，自定义快捷键让位。
//
// QShortcut 的窗口上下文优先于焦点控件：地址栏里按一个碰巧绑成单键的
// 快捷键（比如 R = 刷新），按键会被快捷键吃掉，字根本打不进去。
// QLineEdit 只对编辑类按键主动 accept ShortcutOverride，单键绑定它不认识。
// 所以这里在应用层兜一层：焦点在文本输入控件上时把 ShortcutOverride
// accept 掉，快捷键分派跳过，按键照常送进输入框。
bool IsTextInputWidget(const QObject* object) {
  return qobject_cast<const QLineEdit*>(object) != nullptr ||
         qobject_cast<const QTextEdit*>(object) != nullptr ||
         qobject_cast<const QPlainTextEdit*>(object) != nullptr ||
         qobject_cast<const QAbstractSpinBox*>(object) != nullptr;
}

class TextInputShortcutGuard : public QObject {
 public:
  explicit TextInputShortcutGuard(QObject* parent) : QObject(parent) {}

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() != QEvent::ShortcutOverride) {
      return false;
    }
    if (!IsTextInputWidget(watched) &&
        !IsTextInputWidget(QApplication::focusWidget())) {
      return false;
    }
    event->accept();
    return true;
  }
};

// ---------------------------------------------------------------------------
// CEF 的宿主视口
// ---------------------------------------------------------------------------

// 一个什么都不画的原生控件，专门用来当 CEF 内核窗口的父窗口。
//
// WA_NativeWindow 必须在窗口显示之前设好，否则第一次 winId() 会临时建一个
// 句柄、之后 Qt 重新创建时那个句柄就失效了，CEF 会挂在一个死句柄上。
class BrowserViewport : public QWidget {
 public:
  explicit BrowserViewport(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_NativeWindow);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAutoFillBackground(true);
    resize_timer_.setSingleShot(true);
    resize_timer_.setTimerType(Qt::PreciseTimer);
    resize_timer_.setInterval(8);
    connect(&resize_timer_, &QTimer::timeout, this, [this] { ResizeBrowser(); });
    // Match CEF's initial surface so creating the browser doesn't flash from
    // the light shell background to black before the first page frame.
    const auto apply = [this] {
      QPalette palette = this->palette();
      palette.setColor(QPalette::Window,
                       initial_background_);
      setPalette(palette);
    };
    apply();
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [apply](ElaThemeType::ThemeMode) { apply(); });
  }

  HWND native_handle() { return reinterpret_cast<HWND>(winId()); }
  void SetInitialPageUrl(const std::string& url) {
    std::string scheme, host;
    const bool game = grancypher::ParseSchemeAndHost(url, &scheme, &host) &&
        (host == "game.granbluefantasy.jp" || host == "gbf.game.mbga.jp");
    initial_background_ = game ? QColor(14, 15, 17) : QColor(Qt::white);
    QPalette colors = palette();
    colors.setColor(QPalette::Window, initial_background_);
    setPalette(colors);
    update();
  }

  // 相对父窗口客户区的物理像素矩形。cef_host 的 ResizeCefBrowser 收的是
  // 物理像素，DIP 换算必须在调用方做——两边各算各的迟早差一像素。
  RECT pixel_bounds() const {
    const qreal ratio = devicePixelRatioF();
    RECT rect = {};
    rect.right = static_cast<LONG>(std::lround(width() * ratio));
    rect.bottom = static_cast<LONG>(std::lround(height() * ratio));
    return rect;
  }

  void SetShellWindow(grancypher::ShellWindowId id) { shell_window_id_ = id; }

  void SetSplitterDragging(bool dragging) {
    splitter_dragging_ = dragging;
    if (!dragging && resize_timer_.isActive()) {
      resize_timer_.stop();
      ResizeBrowser();
    }
  }

  // A12：这个视口挂的是主窗格还是副窗格。主窗格关闭、副窗格提升之后，
  // 同一个控件要改回主窗格（否则 resize 会去动已经不存在的副浏览器）。
  void SetSecondary(bool secondary) { secondary_ = secondary; }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), initial_background_);
  }
  void resizeEvent(QResizeEvent* event) override {
    QWidget::resizeEvent(event);
    if (splitter_dragging_) {
      if (!resize_timer_.isActive()) resize_timer_.start();
    } else {
      ResizeBrowser();
    }
  }

 private:
  void ResizeBrowser() {
    if (!shell_window_id_) return;
    static grancypher::PerformanceTiming timing("browser_resize");
    timing.Measure([&] {
      if (secondary_) {
        grancypher::ResizeShellWindowSecondary(shell_window_id_, pixel_bounds());
      } else {
        grancypher::ResizeShellWindowBrowser(shell_window_id_, pixel_bounds());
      }
    });
  }

  QTimer resize_timer_;
  grancypher::ShellWindowId shell_window_id_ = 0;
  bool splitter_dragging_ = false;
  bool secondary_ = false;
  QColor initial_background_{14, 15, 17};
};

// 双视图的分隔容器。
//
// 旧版 `SetSplitWidths` 会把左右两栏钳在 [min(120, 总宽/2), 总宽-min] 之间；
// QSplitter 的 childrenCollapsible(false) 只保证不拖到 0，不管最小宽度，
// 所以最小宽度得自己设到两个子控件上。窗口宽度变了，这个下限也跟着变，
// 因此在 resizeEvent 里重算，而不是只在打开分屏时设一次。
class GamePaneHandle : public QSplitterHandle {
 public:
  explicit GamePaneHandle(QSplitter* parent) : QSplitterHandle(Qt::Horizontal, parent) {
    setAttribute(Qt::WA_NativeWindow);
    setCursor(Qt::SizeHorCursor);
  }
 protected:
  bool event(QEvent* event) override {
    if (event->type() == QEvent::MouseButtonPress) pressed_ = true;
    if (event->type() == QEvent::MouseButtonRelease) pressed_ = false;
    const bool result = QSplitterHandle::event(event);
    if (event->type() == QEvent::Enter || event->type() == QEvent::Leave ||
        event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease)
      update();
    return result;
  }
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() == Qt::LeftButton) {
      SetViewportsDragging(true);
    }
    QSplitterHandle::mousePressEvent(event);
  }
  void mouseReleaseEvent(QMouseEvent* event) override {
    QSplitterHandle::mouseReleaseEvent(event);
    if (event->button() == Qt::LeftButton) {
      SetViewportsDragging(false);
    }
  }
  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    // Cover the fractional device edge too; QWidget's clip still protects
    // sibling panes. An integer logical fill can leave a dark physical pixel.
    painter.fillRect(QRectF(rect()).adjusted(-1, 0, 1, 0),
                     grancypher::ui::Role(ElaThemeType::WindowBase));
    QColor ink = grancypher::ui::Role(underMouse() || pressed_
        ? ElaThemeType::PrimaryNormal : ElaThemeType::BasicText);
    ink.setAlphaF(pressed_ ? 0.95 : underMouse() ? 0.75 : 0.30);
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink);
    const qreal length = std::min<qreal>(32, height() * 0.4);
    // Align to the actual exposed native-browser gap. Fractional DPI rounds
    // the CEF child bounds independently from Qt's logical splitter bounds.
    const qreal ratio = devicePixelRatioF();
    const qreal grip = 2 * std::max(1, qRound(ratio)) / ratio;
    const auto transform = painter.deviceTransform();
    qreal device_center = transform.map(QPointF(width() / 2.0, 0)).x();
    // Native child backing-store copies start at an integer device origin.
    // Keep the client width physical, and only round that copy origin.
    RECT client = {};
    if (::GetClientRect(reinterpret_cast<HWND>(winId()), &client))
      device_center = std::round(transform.dx()) + client.right / 2.0;
    // An odd-width physical gap has a half-pixel center. Rounding it shifts
    // the grip by half a pixel; keep fractional edges for symmetric coverage.
    const qreal x = (device_center - transform.dx() - grip * ratio / 2) / ratio;
    painter.drawRoundedRect(QRectF(x, (height() - length) / 2, grip, length),
                            grip / 2, grip / 2);
  }
 private:
  void SetViewportsDragging(bool dragging) {
    for (int i = 0; i < splitter()->count(); ++i) {
      static_cast<BrowserViewport*>(splitter()->widget(i))
          ->SetSplitterDragging(dragging);
    }
  }

  bool pressed_ = false;
};

class ExtensionSidebarHandle : public QWidget {
 public:
  ExtensionSidebarHandle(QWidget* parent, QWidget* panel,
                         std::function<void(int)> resize_panel,
                         std::function<void()> resize_finished = {})
      : QWidget(parent),
        panel_(panel),
        resize_panel_(std::move(resize_panel)),
        resize_finished_(std::move(resize_finished)) {
    setObjectName(QStringLiteral("ExtensionSidebarHandle"));
    setAttribute(Qt::WA_NativeWindow);
    setFixedWidth(8);
    setCursor(Qt::SizeHorCursor);
  }

  void SetPanelOnLeft(bool left) {
    panel_on_left_ = left;
    update();
  }

 protected:
  void mousePressEvent(QMouseEvent* event) override {
    if (event->button() != Qt::LeftButton) return;
    press_x_ = event->globalPosition().x();
    press_width_ = panel_->width();
    dragging_ = true;
  }

  void mouseMoveEvent(QMouseEvent* event) override {
    if (!dragging_ || !(event->buttons() & Qt::LeftButton)) return;
    const int offset = qRound(event->globalPosition().x() - press_x_);
    resize_panel_(press_width_ + (panel_on_left_ ? offset : -offset));
  }

  void mouseReleaseEvent(QMouseEvent* event) override {
    if (event->button() != Qt::LeftButton || !dragging_) return;
    dragging_ = false;
    if (panel_->width() != press_width_ && resize_finished_) resize_finished_();
  }

  void paintEvent(QPaintEvent*) override {
    QPainter painter(this);
    painter.fillRect(rect(), grancypher::ui::Role(ElaThemeType::WindowBase));
    QColor ink = grancypher::ui::Role(ElaThemeType::BasicText);
    ink.setAlphaF(0.30);
    const qreal length = std::min(32, height());
    const QMargins margins = panel_->layout()->contentsMargins();
    // The visible gap includes the sidebar inset next to the handle.
    const int inset = panel_on_left_ ? -margins.right() : margins.left();
    const qreal ratio = devicePixelRatioF();
    const auto transform = painter.deviceTransform();
    RECT client = {};
    const qreal device_width = ::GetClientRect(reinterpret_cast<HWND>(winId()), &client)
        ? client.right : width() * ratio;
    const qreal center = (std::round(transform.dx()) - transform.dx() +
                          (device_width + inset * ratio) / 2) / ratio;
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(ink);
    painter.drawRect(QRectF(center - 1, (height() - length) / 2, 2, length));
  }

 private:
  QWidget* panel_;
  std::function<void(int)> resize_panel_;
  std::function<void()> resize_finished_;
  bool panel_on_left_ = false;
  bool dragging_ = false;
  qreal press_x_ = 0;
  int press_width_ = 0;
};

class PaneSplitter : public grancypher::SystemCursorSplitter {
 public:
  explicit PaneSplitter(QWidget* parent)
      : grancypher::SystemCursorSplitter(Qt::Horizontal, parent) {
    // Native clipping is necessary: the CEF child windows paint independently
    // of Qt, so a stylesheet radius cannot clip the rendered page.
    setAttribute(Qt::WA_NativeWindow);
    window()->installEventFilter(this);
    grancypher::ui::AttachAccentChangedHook(this, [this] { UpdatePageCorner(); });
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, this,
                     [this] { UpdatePageCorner(); });
  }

  ~PaneSplitter() override {
    if (corner_window_) ::DestroyWindow(corner_window_);
  }

  void SetSidebarOnLeft(bool left) {
    sidebar_on_left_ = left;
    UpdatePageCorner();
  }

  void UpdatePageCorner() {
    // QRegion rounds to logical integer pixels and has no edge alpha. Native
    // CEF children expose those stair steps at fractional DPI. Composite a tiny
    // per-pixel-alpha corner above them instead, without masking the browser.
    clearMask();
    if (window()->isMaximized() || window()->isFullScreen() ||
        width() <= 0 || height() <= 0) {
      if (corner_window_) ::ShowWindow(corner_window_, SW_HIDE);
      return;
    }
    const HWND parent = reinterpret_cast<HWND>(winId());
    RECT client = {};
    if (!::GetClientRect(parent, &client)) return;
    const qreal inset = sidebar_on_left_ ? window()->contentsMargins().right()
                                         : window()->contentsMargins().left();
    const int pixels = std::min({qRound(std::max<qreal>(1, 8 - inset) * devicePixelRatioF()),
                                int(client.right / 2), int(client.bottom / 2)});
    if (pixels < 1) return;
    if (!corner_window_) {
      // STATIC has CS_PARENTDC, which is incompatible with WS_EX_LAYERED.
      static const ATOM corner_class = [] {
        WNDCLASSW cls = {};
        cls.lpfnWndProc = ::DefWindowProcW;
        cls.hInstance = ::GetModuleHandleW(nullptr);
        cls.lpszClassName = L"GrancypherPageCorner";
        return ::RegisterClassW(&cls);
      }();
      if (!corner_class) return;
      corner_window_ = ::CreateWindowExW(
          WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE,
          L"GrancypherPageCorner", L"Grancypher smooth page corner", WS_CHILD,
          0, 0, pixels, pixels, parent, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    }
    if (!corner_window_) {
      grancypher::LogApp("Page corner creation failed: " + std::to_string(::GetLastError()));
      return;
    }
    const auto position_corner = [&] {
      ::SetWindowPos(corner_window_, HWND_TOP,
          sidebar_on_left_ ? client.right - pixels : 0, client.bottom - pixels,
          pixels, pixels, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    };
    const QColor color = grancypher::ui::Role(ElaThemeType::WindowBase);
    if (corner_pixels_ == pixels && corner_color_ == color &&
        corner_sidebar_on_left_ == sidebar_on_left_) {
      position_corner();
      return;
    }
    QImage image(pixels * 4, pixels * 4, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
      QPainter painter(&image);
      painter.setRenderHint(QPainter::Antialiasing);
      painter.scale(4, 4);
      if (!sidebar_on_left_) {
        painter.translate(pixels, 0);
        painter.scale(-1, 1);
      }
      QPainterPath outside;
      outside.moveTo(pixels, 0);
      constexpr qreal k = 0.5522847498307936;
      outside.cubicTo(pixels, k * pixels, k * pixels, pixels, 0, pixels);
      outside.lineTo(pixels, pixels);
      outside.closeSubpath();
      painter.fillPath(outside, color);
    }
    image = image.scaled(pixels, pixels, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = pixels;
    info.bmiHeader.biHeight = -pixels;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HDC dc = ::CreateCompatibleDC(nullptr);
    HBITMAP bitmap = ::CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) {
      if (bitmap) ::DeleteObject(bitmap);
      ::DeleteDC(dc);
      return;
    }
    std::memcpy(bits, image.constBits(), image.sizeInBytes());
    HGDIOBJ previous = ::SelectObject(dc, bitmap);
    POINT source = {};
    SIZE size = {pixels, pixels};
    BLENDFUNCTION blend = {AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
    const bool updated = ::UpdateLayeredWindow(
        corner_window_, nullptr, nullptr, &size, dc, &source, 0, &blend, ULW_ALPHA);
    ::SelectObject(dc, previous);
    ::DeleteObject(bitmap);
    ::DeleteDC(dc);
    if (updated) {
      corner_pixels_ = pixels;
      corner_color_ = color;
      corner_sidebar_on_left_ = sidebar_on_left_;
      position_corner();
    }
  }

  // 只有两栏时才钳制；回到单窗口要把下限清掉，否则主窗格再也缩不窄。
  void UpdatePaneMinimums() {
    const int available = std::max(0, width() - handleWidth());
    const int minimum = count() >= 2 ? std::min(120, available / 2) : 0;
    if (minimum == minimum_) {
      return;
    }
    minimum_ = minimum;
    for (int index = 0; index < count(); ++index) {
      if (QWidget* pane = widget(index)) {
        pane->setMinimumWidth(minimum);
      }
    }
  }

 protected:
  QSplitterHandle* createHandle() override { return new GamePaneHandle(this); }
  void resizeEvent(QResizeEvent* event) override {
    static grancypher::PerformanceTiming timing("splitter_resize");
    timing.Measure([&] {
      QSplitter::resizeEvent(event);
      UpdatePaneMinimums();
      UpdatePageCorner();
    });
  }

  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == window() && event->type() == QEvent::WindowStateChange)
      QTimer::singleShot(0, this, [this] { UpdatePageCorner(); });
    return QSplitter::eventFilter(watched, event);
  }

 private:
  int minimum_ = -1;
  bool sidebar_on_left_ = true;
  HWND corner_window_ = nullptr;
  int corner_pixels_ = 0;
  QColor corner_color_;
  bool corner_sidebar_on_left_ = true;
};

// ---------------------------------------------------------------------------
// 扩展 popup：点别处收起
// ---------------------------------------------------------------------------

// 旧版 popup 是独立顶层窗口，点主窗口会让它收到 WindowActivationState.
// Deactivated，`BrowserPopupService` 随即 Close()（见
// src/GranblueBrowser/Services/BrowserPopupService.cs 的 extensionPopup 分支）。
// 这里 popup 是主窗口里的子控件，永远不会「失去激活」，所以换成三个
// 等价触发点：
//
//   * Qt 控件上的左键按下（地址栏 / 竖栏 / 书签栏 / 标题栏）——本过滤器；
//   * 游戏区（CEF 原生子窗口，Qt 收不到事件）——主浏览器 OnGotFocus，
//     见 cef_host.h 的 SetGameFocusCallback；
//   * 整个主窗口失去激活（点到别的程序）——WindowDeactivate。
//
// 扩展图标本身要放过：左键点它是「再点一次收起」，由图标自己的 click
// 处理；过滤器要是先关掉，click 接着会把同一个 popup 重新打开。
class PopupDismissWatcher : public QObject {
 public:
  PopupDismissWatcher(QWidget* root,
                      std::function<bool(const QWidget*)> ignore,
                      std::function<void()> dismiss)
      : QObject(root),
        root_(root),
        ignore_(std::move(ignore)),
        dismiss_(std::move(dismiss)) {}

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    // 排查用：GRANCYPHER_LOG_POPUP=1 时记录是哪条路径触发了收起。
    static const bool log_popup =
        qEnvironmentVariableIsSet("GRANCYPHER_LOG_POPUP");
    if (event->type() == QEvent::WindowDeactivate) {
      if (watched == root_) {
        // Tool activation deactivates the owner first; inspect the destination
        // after Qt has completed the activation transition.
        QTimer::singleShot(0, this, [this] {
          QWidget* active = QApplication::activeWindow();
          if (active && active->property("grancypherExtensionPopup").toBool()) return;
          dismiss_();
        });
      }
    } else if (event->type() == QEvent::MouseButtonPress) {
      auto* mouse = static_cast<QMouseEvent*>(event);
      auto* widget = qobject_cast<QWidget*>(watched);
      // 只认左键：右键弹扩展菜单时主窗口不一定失活，但 popup 不该被这次
      // 点击提前关掉——菜单里的操作（打开扩展目录、去设置）还需要它。
      if (mouse->button() == Qt::LeftButton && widget != nullptr &&
          !ignore_(widget)) {
        if (log_popup) {
          grancypher::LogApp(std::string("popup 收起触发：点击 ") +
                             widget->metaObject()->className() + " [" +
                             widget->objectName().toUtf8().constData() + "]");
        }
        dismiss_();
      }
    }
    return QObject::eventFilter(watched, event);
  }

 private:
  QWidget* root_ = nullptr;
  std::function<bool(const QWidget*)> ignore_;
  std::function<void()> dismiss_;
};

// ---------------------------------------------------------------------------
// 悬浮书签栏跟随主窗口
// ---------------------------------------------------------------------------

// 主窗口移动/改尺寸时把悬浮面板重新贴回去。
//
// 不用 Q_OBJECT：只需要重写 eventFilter，不需要信号槽，加了反而要往
// build_qt.sh 的 HOST_MOC_HEADERS 里多登记一行。
class WindowFollower : public QObject, public QAbstractNativeEventFilter {
 public:
  WindowFollower(QWidget* target, std::function<void()> callback, std::function<void()> follow_native)
      : QObject(target), target_(target), callback_(std::move(callback)), follow_native_(std::move(follow_native)) {
    if (target_ != nullptr) {
      target_->installEventFilter(this);
    }
    qApp->installNativeEventFilter(this);
  }
  ~WindowFollower() override { qApp->removeNativeEventFilter(this); }
  bool nativeEventFilter(const QByteArray&, void* message, qintptr*) override {
    auto* msg = static_cast<MSG*>(message);
    if (!following_ && target_ && msg->hwnd == reinterpret_cast<HWND>(target_->internalWinId()) &&
        msg->message == WM_WINDOWPOSCHANGED && follow_native_) {
      following_ = true;
      follow_native_();
      following_ = false;
    }
    return false;
  }

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == target_ && callback_ != nullptr &&
        (event->type() == QEvent::Resize ||
         event->type() == QEvent::Show)) {
      if (!pending_) {
        pending_ = true;
        QTimer::singleShot(0, this, [this] {
          pending_ = false;
          callback_();
        });
      }
    }
    return QObject::eventFilter(watched, event);
  }

 private:
  QWidget* target_ = nullptr;
  std::function<void()> callback_;
  std::function<void()> follow_native_;
  bool pending_ = false;
  bool following_ = false;
};

// ---------------------------------------------------------------------------
// 排查用：顶层窗口显隐日志
// ---------------------------------------------------------------------------

// GRANCYPHER_LOG_TOPLEVELS=1 时，把每个顶层窗口的 Show/Hide 写进日志。
//
// 起因：打开设置窗口之前会闪出几个 268x91 的小窗口，Win32 那边只能看到
// 一个无主的弹出窗口，看不出是哪个 Qt 控件。这里在 Qt 层抓 Show 事件，
// 能直接拿到类名和父控件。
class TopLevelShowLogger : public QObject {
 public:
  explicit TopLevelShowLogger(QObject* parent) : QObject(parent) {}

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (event->type() == QEvent::Show || event->type() == QEvent::Hide) {
      auto* widget = qobject_cast<QWidget*>(watched);
      if (widget != nullptr && widget->isWindow()) {
        const QRect box = widget->geometry();
        QWidget* owner = widget->parentWidget();
        grancypher::LogApp(
            std::string(event->type() == QEvent::Show ? "顶层显示: "
                                                       : "顶层隐藏: ") +
            widget->metaObject()->className() + " [" +
            widget->objectName().toUtf8().constData() + "] parent=" +
            (owner == nullptr ? std::string("null")
                              : std::string(owner->metaObject()->className())) +
            " " + std::to_string(box.x()) + "," + std::to_string(box.y()) +
            " " + std::to_string(box.width()) + "x" +
            std::to_string(box.height()));
      }
    }
    return QObject::eventFilter(watched, event);
  }
};

// 用户关掉外壳窗口（标题栏 X / 菜单「关闭窗口」）时通知 ShellWindow。
// QWidget 没有 close 信号，只能走事件过滤器。
class ShellCloseFilter : public QObject {
 public:
  ShellCloseFilter(QWidget* window, std::function<void()> on_close,
                   std::function<void()> on_geometry)
      : QObject(window),
        window_(window),
        on_close_(std::move(on_close)),
        on_geometry_(std::move(on_geometry)) {}

 protected:
  bool eventFilter(QObject* watched, QEvent* event) override {
    if (watched == window_) {
      if (event->type() == QEvent::Close) {
        on_close_();
      } else if ((event->type() == QEvent::Move ||
                  event->type() == QEvent::Resize) &&
                 on_geometry_) {
        on_geometry_();
      }
    }
    return QObject::eventFilter(watched, event);
  }

 private:
  QWidget* window_ = nullptr;
  std::function<void()> on_close_;
  std::function<void()> on_geometry_;
};

// ---------------------------------------------------------------------------
// 游戏区自适应
// ---------------------------------------------------------------------------

// 页面报「游戏画布 480 CSS px，视口 860 CSS px」时，把窗口收窄 380 DIP。
//
// 双视图（A12）时两栏各自报一份：窗口宽度的目标是**两栏差值之和**，分隔条
// 宽度也按每栏自己的差值补，和旧版 ResizeToKnownGameWidths 一致。差值本身
// 由 game_fit_math.h 的纯函数算，这里只负责测量时机和改尺寸。
//
// 和 Win32 版（main.cc 的 ApplyGameFit）的区别只在**怎么改尺寸**：那边
// 有自己算的 ShellLayout，直接 SetWindowPos；这边 Qt 负责布局，所以只需要
// 「当前窗口宽 + 差值」，让 Qt 重新排一遍，viewport 的 resizeEvent 会自己
// 把新尺寸通知内核。差值的算法完全一致，别在这里重新发明。
//
// 为什么不用「窗口宽 = 游戏宽 + 侧栏宽 + 边框」直接算：皮肤边框、DPI 缩放、
// 内容区留白三者叠加后的实际占用在每个 DPI 下都不一样，写死会交替出现
// 「右边留黑边」和「画面被切掉」。测差值再补，就不依赖这些常量。
void ResizeGameWindowWidth(QWidget* window, int target, bool keep_right_edge,
                           bool keep_on_screen = false) {
  const HWND hwnd = reinterpret_cast<HWND>(window->winId());
  RECT frame{};
  if (!::GetWindowRect(hwnd, &frame)) return;
  const int width = std::clamp(target, window->minimumWidth(), window->maximumWidth());
  const LONG delta = qRound((width - window->width()) * window->devicePixelRatioF());
  const LONG native_width = frame.right - frame.left + delta;
  LONG x = keep_right_edge ? frame.left - delta : frame.left;
  if (keep_on_screen) {
    MONITORINFO monitor{sizeof(MONITORINFO)};
    if (::GetMonitorInfoW(::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
      const auto& work = monitor.rcWork;
      x = std::clamp(x, work.left, std::max(work.left, work.right - native_width));
    }
  }
  ::SetWindowPos(hwnd, nullptr, x, frame.top, native_width, frame.bottom - frame.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

class GameFitController : public grancypher::PageMessageObserver {
 public:
  explicit GameFitController(const grancypher::AppSettings& settings)
      : settings_(settings) {
    // 同一个定时器重复 start() 会重置计时，正好当防抖用。
    debounce_.setSingleShot(true);
    debounce_.setInterval(kFitDebounceMs);
    QObject::connect(&debounce_, &QTimer::timeout, [this] {
      BeginMeasureRound();
    });
    // 旧版在第一次测量后等 200ms 再测一遍，宽度还在变就不适配。
    stability_.setSingleShot(true);
    stability_.setInterval(kStabilityDelayMs);
    QObject::connect(&stability_, &QTimer::timeout, [this] {
      BeginPass(Phase::kSecondPass);
    });
    // 可见窗格没装脚本 / 不是游戏页时不会回报，不能让流程一直挂着。
    response_.setSingleShot(true);
    response_.setInterval(kResponseTimeoutMs);
    QObject::connect(&response_, &QTimer::timeout, [this] {
      LogApp("适配测量超时，放弃本次调整");
      EndRound();
    });
  }

  void Attach(QWidget* window, BrowserViewport* primary, QSplitter* splitter) {
    window_ = window;
    panes_[0].viewport = primary;
    splitter_ = splitter;
    grancypher::SetPageMessageObserver(this);
  }

  // 内核窗口 id 要等 CreateShellWindowBrowser 才有，所以按窗口注册观察者
  // 单独立一步。这一步不能省：`SetPageMessageObserver` 只有一个全局槽位，
  // 第二个窗口 Attach 就把第一个顶掉，第一个窗口的上报会打到第二个窗口的
  // 控制器上（改错窗口）；第二个窗口一关，Detach 又把全局清成 nullptr，
  // 活下来的那个窗口再也收不到任何尺寸上报——消息照样进桥，日志里能看到
  // 「页面报告布局变化」，但一条适配都没有（多窗口回归）。
  void BindShellWindow(grancypher::ShellWindowId id) {
    if (id == 0 || id == shell_window_id_) {
      return;
    }
    if (shell_window_id_ != 0) {
      grancypher::SetShellWindowMessageObserver(shell_window_id_, nullptr);
    }
    shell_window_id_ = id;
    grancypher::SetShellWindowMessageObserver(id, this);
  }

  void Detach() {
    CancelRound();
    if (shell_window_id_ != 0) {
      grancypher::SetShellWindowMessageObserver(shell_window_id_, nullptr);
      shell_window_id_ = 0;
    }
    // 全局槽位只在自己占着的时候清：别的窗口还指着它呢，清了就一起变聋。
    if (grancypher::CurrentPageMessageObserver() == this) {
      grancypher::SetPageMessageObserver(nullptr);
    }
  }

  // 页面加载中上报的尺寸是加载条 / 滚动条占位，不是游戏画布。拿它改窗口
  // 会在加载期把窗口从 850 一路缩到最小，而且每次 resize 都让页面重排。
  void SetPaneLoading(int pane, bool loading) {
    if (pane < 0 || pane > 1 || pane_loading_[pane] == loading) {
      return;
    }
    pane_loading_[pane] = loading;
    if (loading) {
      const auto split_close_anchor = split_close_anchor_right_;
      const auto trigger = auto_fit_trigger_;
      CancelRound();
      auto_fit_trigger_ = split_close_anchor ? trigger : nullptr;
      split_close_anchor_right_ = split_close_anchor;
      retry_after_load_ = split_close_anchor.has_value();
      shrink_probe_.pending = false;
    } else if (retry_after_load_) {
      debounce_.start();
    }
  }

  void OnWindowDragStarted() {
    window_drag_active_ = true;
    const auto trigger = auto_fit_trigger_;
    CancelRound();
    auto_fit_trigger_ = trigger;
  }

  void OnWindowDragFinished(bool width_changed) {
    window_drag_active_ = false;
    const auto resize_trigger = &grancypher::AppSettings::auto_fit_after_window_resize;
    if (width_changed && AutoFitEnabled(resize_trigger)) {
      auto_fit_trigger_ = resize_trigger;
      from_window_drag_ = true;
    }
    if (AutoFitEnabled(auto_fit_trigger_)) {
      debounce_.start();
    }
  }

  // A12：主窗格关闭、副窗格提升之后，自适应要改盯新的主视口。
  void SetPrimaryViewport(BrowserViewport* viewport) {
    if (panes_[0].viewport == viewport) {
      return;
    }
    CancelRound();
    // 量的是另一块画布了，上一次缩小的账作废——留着它只会拿旧视口的宽度
    // 去裁新视口。
    shrink_probe_.pending = false;
    panes_[0] = PaneState{};
    pane_loading_[0] = false;
    panes_[0].viewport = viewport;
  }

  // 打开副窗格时传新视口，关闭时传 nullptr。关闭后的旧窗格如果还有尺寸
  // 回报，会因为 viewport 为空被忽略，不会拿一个已经没显示的页面改窗口。
  void SetSecondaryViewport(BrowserViewport* viewport, bool restoring = false) {
    CancelRound();
    restore_split_fit_ = restoring;
    // 分屏的出现/消失让「整窗增量 = 一栏画布差值」这个前提失效，账作废。
    shrink_probe_.pending = false;
    panes_[1] = PaneState{};
    pane_loading_[1] = false;
    panes_[1].viewport = viewport;
  }

  int RequiredPaneWidthDip(const QWidget* viewport) {
    for (PaneState& pane : panes_) {
      if (pane.viewport != viewport) continue;
      if (pane.content_width_dip > 0) return pane.content_width_dip;
      // Until the game reports its canvas, preserve its pre-panel viewport.
      if (pane.preserved_width_dip == 0)
        pane.preserved_width_dip = std::max(1, viewport->width());
      return pane.preserved_width_dip;
    }
    return std::max(1, viewport->width());
  }

  // 手动适配先退出最大化/全屏，然后只测一轮就应用。
  void RequestFit() {
    CancelRound();
    if (identity_dialog_visible_) {
      // 账户确认弹窗打开时窗口被临时撑宽，适配会和「撑宽 → 收回」打架。
      // 旧版在 _identityDialogPanes 非空时同样跳过 FitWindowToGameContent。
      LogApp("账户确认弹窗打开中，跳过游戏适配");
      return;
    }
    if (window_ == nullptr || window_->isMinimized()) {
      return;
    }
    if (window_->isFullScreen() || window_->isMaximized()) {
      LogApp("手动适配：先还原窗口");
      window_->showNormal();
    }
    BeginPass(Phase::kManualPass);
  }

  // 账户确认弹窗的可见性。打开期间所有适配路径都让路：自动路径、页面
  // 布局变化和手动适配都不该在撑宽的窗口上量尺寸。
  void SetIdentityDialogVisible(bool visible) {
    if (identity_dialog_visible_ == visible) {
      return;
    }
    identity_dialog_visible_ = visible;
    if (visible) {
      CancelRound();
    }
  }

  // grancypher::PageMessageObserver
  void OnGameMeasured(int pane,
                      double content,
                      double viewport,
                      bool force_fit) override {
    OnMeasured(pane, content, viewport, force_fit, false, 0);
  }

  void OnPopupGameMeasured(int pane, double width, double viewport,
                           double initial_height) override {
    OnMeasured(pane, width, viewport, true, true, initial_height);
  }

  void OnMeasured(int pane, double content, double viewport, bool force_fit,
                  bool popup_layout, double initial_height) {
    if (pane < 0 || pane > 1) {
      return;
    }
    PaneState& state = panes_[pane];
    if (state.viewport == nullptr) {
      return;
    }
    // 加载中的测量不是游戏画布，丢弃。手动适配 / Size 档位是用户显式动作，
    // 仍然允许用当前测量落地。
    if (pane_loading_[pane] && !force_fit) {
      return;
    }
    if (content > 0 && viewport > 0) {
      state.content_width_dip = static_cast<int>(
          std::ceil(content * state.viewport->width() / viewport));
    }
    state.valid = true;

    // 上一次缩小裁掉的是空白还是画面，只有在这里——新宿主宽度上的第一次
    // 测量——才对得出来。对账结果是「画面」就别再缩了。
    VerifyPendingShrink(pane, content);

    // Passive and late measurements update the cache only.
    if (!force_fit || window_drag_active_ || phase_ == Phase::kIdle) return;
    state.content_css = content;
    state.viewport_css = viewport;
    state.popup_layout = popup_layout;
    state.initial_height_css = initial_height;
    state.fresh = true;
    switch (phase_) {
      case Phase::kIdle:
        return;
      case Phase::kFirstPass:
        if (AllVisibleFresh()) {
          FinishFirstPass();
        }
        return;
      case Phase::kStability:
        // 这只是稳定性窗口里的自然更新，流程由定时器推进。
        return;
      case Phase::kSecondPass:
        if (AllVisibleFresh()) {
          FinishSecondPass();
        }
        return;
      case Phase::kManualPass:
        if (AllVisibleFresh()) {
          response_.stop();
          Apply(/*explicit_request=*/true);
          EndRound();
        }
        return;
    }
  }

  void RequestFitAfterSplit(bool keep_right_edge) {
    if (ScheduleAutoFit(0, &grancypher::AppSettings::auto_fit_after_split_close)) {
      split_close_anchor_right_ = keep_right_edge;
    }
  }

  void OnFitModeChanged() {
    ScheduleAutoFit(0, &grancypher::AppSettings::auto_fit_game);
  }

  void OnPopupLayoutChanged(int pane) override {
    // Split opening reserves space explicitly. A page load in either
    // pane should only grow the window when restoring saved geometry.
    if (panes_[1].viewport == nullptr || restore_split_fit_) {
      ScheduleAutoFit(pane, &grancypher::AppSettings::auto_fit_popup_layout);
    }
  }

  void OnGameLayoutChanged(int pane, bool force_fit) override {
    if (force_fit) {
      ScheduleAutoFit(pane, &grancypher::AppSettings::auto_fit_size_preset);
    }
  }

 private:
  using AutoFitTrigger = bool grancypher::AppSettings::*;

  bool AutoFitEnabled(AutoFitTrigger trigger) const {
    return trigger && settings_.auto_fit_game && settings_.*trigger;
  }

  bool ScheduleAutoFit(int pane, AutoFitTrigger trigger) {
    if (!AutoFitEnabled(trigger) || identity_dialog_visible_ ||
        pane < 0 || pane > 1 || panes_[pane].viewport == nullptr) {
      return false;
    }
    if (window_drag_active_) {
      auto_fit_trigger_ = trigger;
      return true;
    }
    const bool from_window_drag = from_window_drag_;
    const auto split_close_anchor = split_close_anchor_right_;
    CancelRound();
    auto_fit_trigger_ = trigger;
    from_window_drag_ = from_window_drag;
    split_close_anchor_right_ = split_close_anchor;
    debounce_.start();
    return true;
  }

  enum class Phase {
    kIdle,
    kFirstPass,
    kStability,
    kSecondPass,
    kManualPass,
  };

  struct PaneState {
    BrowserViewport* viewport = nullptr;
    double content_css = 0.0;
    double viewport_css = 0.0;
    int content_width_dip = 0;
    int preserved_width_dip = 0;
    bool valid = false;
    bool fresh = false;
    bool popup_layout = false;
    double initial_height_css = 0;
  };

  static constexpr int kFitDebounceMs = 150;
  static constexpr int kStabilityDelayMs = 200;
  static constexpr int kResponseTimeoutMs = 800;

  bool AllVisibleFresh() const {
    for (const PaneState& pane : panes_) {
      if (pane.viewport != nullptr && !pane.fresh) {
        return false;
      }
    }
    return true;
  }

  // 上一次自动缩小到底裁对了没有：在新宽度上重新量一次画布，和裁切时照着的
  // 那个数对账。画布没动 = 裁的是空白，放行；画布跟着变窄 = 裁的是画面，
  // 停用本轮之后的自动裁切，并把窗口还原到裁切前。
  //
  // 只盯单窗格：分屏时窗口增量按两栏差值之和分摊，一栏的画布宽对不上整窗
  // 的裁切量，误判会去还原一个本来正确的宽度。
  void VerifyPendingShrink(int pane, double content_css) {
    if (pane != 0 || !shrink_probe_.pending || window_ == nullptr ||
        panes_[1].viewport != nullptr || pane_loading_[0] ||
        !panes_[0].valid) {
      return;
    }
    const grancypher::GameShrinkVerdict verdict = grancypher::ClassifyShrink(
        shrink_probe_, window_->width(), content_css);
    if (verdict == grancypher::GameShrinkVerdict::kNothingPending) {
      return;
    }
    if (verdict == grancypher::GameShrinkVerdict::kConverged) {
      shrink_probe_.pending = false;
      return;
    }
    shrink_probe_.pending = false;
    crop_untrusted_ = true;
    LogApp("画布跟着窗口变窄（" +
           std::to_string(static_cast<int>(shrink_probe_.content_css_before)) +
           " → " + std::to_string(static_cast<int>(content_css)) +
           " CSS px），停用自动裁切");
    // 还原只在窗口还是我们裁出来的那个宽度时做；中间被用户或侧栏改过就作罢，
    // 别抢在他们头上改窗口。
    const int restore_dip = shrink_probe_.before_width_dip;
    if (window_->width() == shrink_probe_.after_width_dip &&
        !window_->isMaximized() && !window_->isFullScreen()) {
      const int height = window_->height();
      const int expect = shrink_probe_.after_width_dip;
      QTimer::singleShot(0, window_, [this, restore_dip, expect, height] {
        if (window_ == nullptr || window_->width() != expect ||
            window_->isMaximized() || window_->isFullScreen()) {
          return;
        }
        window_->resize(restore_dip, height);
        LogApp("窗口还原到裁切前的宽度 " + std::to_string(restore_dip));
      });
    }
  }

  // 防抖结束：让所有可见窗格在**同一个宿主尺寸**下重新测量。
  void BeginMeasureRound() {
    if (!AutoFitEnabled(auto_fit_trigger_)) {
      CancelRound();
      return;
    }
    if (identity_dialog_visible_) {
      return;
    }
    if (window_ == nullptr || window_->isMinimized()) {
      return;
    }
    retry_after_load_ = false;
    for (int index = 0; index < 2; ++index) {
      if (panes_[index].viewport != nullptr && pane_loading_[index]) {
        retry_after_load_ = true;
        return;
      }
    }
    // Size 档位不在最大化/全屏下改尺寸；手动适配已经在
    // RequestFit 里先还原了。
    if (window_->isMaximized() || window_->isFullScreen()) {
      return;
    }
    BeginPass(Phase::kFirstPass);
  }

  void BeginPass(Phase phase) {
    if (phase != Phase::kManualPass && !AutoFitEnabled(auto_fit_trigger_)) {
      CancelRound();
      return;
    }
    phase_ = phase;
    for (PaneState& pane : panes_) {
      pane.fresh = false;
    }
    response_.start();
    const bool from_window_drag = from_window_drag_;
    from_window_drag_ = false;
    grancypher::RequestShellWindowGameFit(shell_window_id_, /*force=*/true,
                                         from_window_drag);
  }

  void FinishFirstPass() {
    response_.stop();
    if (panes_[0].popup_layout ||
        (panes_[1].viewport && panes_[1].popup_layout)) {
      Apply(/*explicit_request=*/false);
      EndRound();
      return;
    }
    for (int index = 0; index < 2; ++index) {
      baseline_css_[index] = panes_[index].content_css;
    }
    phase_ = Phase::kStability;
    stability_.start();
  }

  void FinishSecondPass() {
    response_.stop();
    for (int index = 0; index < 2; ++index) {
      const PaneState& pane = panes_[index];
      if (pane.viewport == nullptr) {
        continue;
      }
      if (std::abs(pane.content_css - baseline_css_[index]) > 1.5) {
        LogApp("游戏画布宽度仍在变化，跳过本次适配");
        EndRound();
        return;
      }
    }
    Apply(/*explicit_request=*/false);
    EndRound();
  }

  void EndRound() {
    auto_fit_trigger_ = nullptr;
    split_close_anchor_right_.reset();
    phase_ = Phase::kIdle;
    response_.stop();
    stability_.stop();
  }

  void CancelRound() {
    auto_fit_trigger_ = nullptr;
    split_close_anchor_right_.reset();
    retry_after_load_ = false;
    from_window_drag_ = false;
    debounce_.stop();
    stability_.stop();
    response_.stop();
    phase_ = Phase::kIdle;
  }

  void Apply(bool explicit_request) {
    if (identity_dialog_visible_ ||
        (!explicit_request && !AutoFitEnabled(auto_fit_trigger_))) {
      return;
    }
    if (window_ == nullptr || window_->isMinimized()) {
      return;
    }
    if (window_->isMaximized() || window_->isFullScreen()) {
      return;
    }

    grancypher::GamePaneFitInput inputs[2];
    int input_pane[2] = {0, 1};
    int count = 0;
    for (int index = 0; index < 2; ++index) {
      const PaneState& pane = panes_[index];
      if (pane.viewport == nullptr) {
        continue;
      }
      // 两栏都必须有事发时的测量：拿一栏的新值和另一栏的旧视口拼出来的
      // 差值会把窗口改错。
      if (!pane.valid) {
        return;
      }
      const double pane_dip = static_cast<double>(pane.viewport->width());
      if (pane_dip <= 0.0) {
        return;
      }
      inputs[count].content_css = pane.content_css;
      inputs[count].viewport_css = pane.viewport_css;
      if (split_close_anchor_right_ && pane.popup_layout &&
          panes_[1].viewport == nullptr) {
        // A promoted renderer can still report the old half-width viewport.
        // The POPUP target is fixed by game zoom, so convert it using the
        // browser's page zoom instead of a possibly stale viewport ratio.
        if (const auto browser = grancypher::ShellWindowGameBrowser(shell_window_id_)) {
          const double zoom = std::pow(1.2, browser->GetHost()->GetZoomLevel());
          inputs[count].viewport_css = pane_dip / zoom;
        }
      }
      inputs[count].pane_width_dip = pane_dip;
      input_pane[count] = index;
      ++count;
    }
    if (count == 0) {
      return;
    }

    const int current_dip = window_->width();
    const bool popup_layout = panes_[0].popup_layout ||
                              (panes_[1].viewport && panes_[1].popup_layout);
    const grancypher::GameFitResult fit = grancypher::ComputeGameFit(
        inputs, count, current_dip);

    // 已经证明这里的画布是按视口重排的，自动路径就别再缩了——剩下的差值是
    // 画面，不是空白。用户点「重新适配」是明确意图，以它为准并重新给信任。
    if (explicit_request) {
      crop_untrusted_ = false;
      shrink_probe_.pending = false;
    } else if (!popup_layout && crop_untrusted_ && fit.target_width_dip < current_dip) {
      return;
    }

    // 分屏时按每栏自己的差值调整分隔条，而不是让 QSplitter 把窗口增量
    // 平均分掉；两栏差值刚好抵消时也照样各自修正。
    int split_left = 0;
    int split_right = 0;
    bool have_split = false;
    if (panes_[1].viewport != nullptr && splitter_ != nullptr &&
        splitter_->count() >= 2) {
      const QList<int> sizes = splitter_->sizes();
      if (sizes.size() >= 2 && sizes[0] > 0 && sizes[1] > 0) {
        const auto correction_for = [&](const QWidget* widget) -> double {
          for (int i = 0; i < count; ++i) {
            if (panes_[input_pane[i]].viewport == widget) {
              return grancypher::PaneCorrectionDip(inputs[i]);
            }
          }
          return 0.0;
        };
        have_split = grancypher::ComputeSplitWidths(
            sizes[0], sizes[1], correction_for(splitter_->widget(0)),
            correction_for(splitter_->widget(1)), &split_left, &split_right);
      }
    }

    // Saved split geometry already includes both panes. Only grow it if
    // the restored game pages need more room, including older compact saves.
    const bool restoring_split = std::exchange(restore_split_fit_, false);
    const bool resize = fit.should_resize &&
                        (!restoring_split || explicit_request || fit.target_width_dip > current_dip);
    if (!resize && !have_split) {
      return;
    }

    std::string detail = "内容 " + std::to_string(static_cast<int>(inputs[0].content_css)) +
                         " / 视口 " +
                         std::to_string(static_cast<int>(inputs[0].viewport_css));
    if (count > 1) {
      detail += "，副 " +
                std::to_string(static_cast<int>(inputs[1].content_css)) +
                " / " +
                std::to_string(static_cast<int>(inputs[1].viewport_css));
    }
    const char* suffix = explicit_request ? "，手动）" :
        popup_layout ? "，POPUP 档位）" : "，Size）";

    // 推迟到事件循环里再 resize。
    //
    // 页面脚本在 CreateBrowser 之后立刻就会回报尺寸，那时我们还在 CEF 初始化
    // 里、没进 app.exec()，show() 挂着的初始几何还没落地。此时 resize() 是
    // 「成功」的（日志能读到 353），但事件循环一开跑就被那份初始几何盖回原值
    // ——实测窗口最终仍是 734。singleShot(0) 排到已投递事件（Show / Resize /
    // Expose）之后，那时窗口的几何才是最终值。
    const int target = fit.target_width_dip;
    int height = window_->height();
    if (!split_close_anchor_right_ && count == 1 &&
        panes_[0].initial_height_css > 0) {
      const int chrome_height = height - panes_[0].viewport->height();
      height = chrome_height + static_cast<int>(std::lround(
          panes_[0].initial_height_css * inputs[0].pane_width_dip /
          inputs[0].viewport_css));
    }
    // 缩小要在落地之后对账（见 VerifyPendingShrink），这里只留事前记录。
    const bool record_shrink =
        resize && !popup_layout && !explicit_request && target < current_dip &&
        panes_[1].viewport == nullptr;
    QTimer::singleShot(0, window_,
                       [this, current_dip, target, height, resize,
                        record_shrink, restoring_split, explicit_request,
                        trigger = auto_fit_trigger_, content_css = inputs[0].content_css,
                        have_split, split_left, split_right, detail, suffix,
                        split_close_anchor = split_close_anchor_right_,
                        primary = panes_[0].viewport, secondary = panes_[1].viewport] {
      if (window_ == nullptr || window_drag_active_ ||
          (!explicit_request && !AutoFitEnabled(trigger)) ||
          window_->width() != current_dip ||
          panes_[0].viewport != primary || panes_[1].viewport != secondary) {
        return;
      }
      if (record_shrink) {
        shrink_probe_.pending = true;
        shrink_probe_.before_width_dip = current_dip;
        shrink_probe_.after_width_dip = target;
        shrink_probe_.content_css_before = content_css;
      }
      if (resize && split_close_anchor) {
        // Preserve the actual outer edge. Qt's client geometry can differ
        // from the native frame position for the custom title bar.
        ResizeGameWindowWidth(window_, target, *split_close_anchor);
      } else if (resize && restoring_split) {
        ResizeGameWindowWidth(window_, target, /*keep_right_edge=*/false,
                              /*keep_on_screen=*/true);
      } else if (resize) {
        window_->resize(target, height);
      }
      // Qt 有最小宽度，实际落地的宽度可能比目标大——对账要按落地的算。
      if (record_shrink) {
        shrink_probe_.after_width_dip = window_->width();
      }
      // 窗口 resize 之后再设分隔条，否则新宽度会被 QSplitter 按比例分掉。
      if (have_split && splitter_ != nullptr && splitter_->count() >= 2) {
        splitter_->setSizes({split_left, split_right});
      }
      std::string line = "游戏区适配：窗口宽 " + std::to_string(current_dip) +
                         " → " + std::to_string(window_->width()) + "（" +
                         detail + suffix;
      if (have_split) {
        line += " 分屏 " + std::to_string(split_left) + "/" +
                std::to_string(split_right);
      }
      LogApp(line);
    });
  }

  QWidget* window_ = nullptr;
  QSplitter* splitter_ = nullptr;
  // 本控制器所属的外壳窗口 id（BindShellWindow 之后才非 0）。
  grancypher::ShellWindowId shell_window_id_ = 0;
  PaneState panes_[2];
  double baseline_css_[2] = {0.0, 0.0};
  // 上一次自动缩小，等着在新宿主宽度上对账（算法在 game_fit_math.h）。
  grancypher::GameShrinkProbe shrink_probe_;
  // 对账对出了「画布跟着视口走」：这次运行里自动路径不再缩窗口，
  // 只有用户手动适配能重新打开。
  bool crop_untrusted_ = false;
  const grancypher::AppSettings& settings_;
  AutoFitTrigger auto_fit_trigger_ = nullptr;
  bool retry_after_load_ = false;
  bool from_window_drag_ = false;
  bool window_drag_active_ = false;
  bool restore_split_fit_ = false;
  std::optional<bool> split_close_anchor_right_;
  Phase phase_ = Phase::kIdle;
  bool pane_loading_[2] = {false, false};

  bool identity_dialog_visible_ = false;
  QTimer debounce_;
  QTimer stability_;
  QTimer response_;
};

// ---------------------------------------------------------------------------
// FedCM 账户确认弹窗（登录确认）
// ---------------------------------------------------------------------------

// 旧版 MainWindow.OnIdentityDialogVisibilityChanged 的等价实现。
//
// WebView2 把账户确认框画在浏览器 UI 层，窗口太窄时确认按钮会落在可视区
// 外面。旧版在弹窗出现时把窗口撑到 min(工作区宽, 1000 * DPI 缩放)，关闭后
// 恢复原尺寸/位置。这里做同一件事；撑宽前先让页面里的 resize 守卫生效
// （page_script.cc 的 __grancypherIdentityResizeGuard），避免 GBF 重排。
//
// 分屏时两个窗格各自上报，只有最后一个关掉才收回窗口。最大化 / 全屏下
// 不动窗口（旧版同样跳过），因为那里的「宽度」不是用户可预期的。
class IdentityDialogController {
 public:
  void Attach(QWidget* window, GameFitController* fit) {
    window_ = window;
    fit_ = fit;
  }

  void SetVisible(int pane, bool visible) {
    if (pane < 0 || pane > 1) {
      return;
    }
    visible_[pane] = visible;
    const bool any = visible_[0] || visible_[1];
    if (any == active_) {
      return;
    }
    active_ = any;
    if (fit_ != nullptr) {
      fit_->SetIdentityDialogVisible(active_);
    }
    // 等脚本真正跑完再改窗口尺寸，撑宽派发的 resize 才会被守卫吞掉。
    if (active_) {
      grancypher::ApplyIdentityDialogResizeGuard(true,
                                                 [this] { Expand(); });
    } else {
      grancypher::ApplyIdentityDialogResizeGuard(false,
                                                 [this] { Restore(); });
    }
  }

 private:
  void Expand() {
    if (window_ == nullptr || window_->isMinimized() ||
        window_->isMaximized() || window_->isFullScreen()) {
      return;
    }
    QScreen* screen = window_->screen();
    if (screen == nullptr) {
      return;
    }
    const QRect work = screen->availableGeometry();
    const qreal scale = window_->devicePixelRatioF();
    const int minimum = std::min(
        work.width(), static_cast<int>(std::ceil(1000.0 * scale)));
    if (minimum <= 0 || window_->width() >= minimum) {
      LogApp("账户确认弹窗：窗口已经够宽，不调整");
      return;
    }
    if (!expanded_) {
      original_ = window_->geometry();
      expanded_ = true;
    }
    expanded_width_ = minimum;
    // 高度不动；X 往工作区里推，宽度撑出去以后右边不能越界。
    const int max_x = work.x() + work.width() - minimum;
    const int x =
        std::clamp(window_->x(), work.x(), std::max(work.x(), max_x));
    const int before = window_->width();
    window_->setGeometry(x, window_->y(), minimum, window_->height());
    LogApp("账户确认弹窗：窗口宽 " + std::to_string(before) + " → " +
           std::to_string(minimum) + "（工作区 " +
           std::to_string(work.width()) + "，缩放 " +
           std::to_string(scale) + "）");
  }

  void Restore() {
    if (window_ == nullptr || !expanded_) {
      return;
    }
    expanded_ = false;
    if (window_->isMinimized() || window_->isMaximized() ||
        window_->isFullScreen()) {
      return;
    }
    // 弹窗期间用户自己改过宽度：尊重用户，别把他拉回旧尺寸。
    if (window_->width() != expanded_width_) {
      LogApp("账户确认弹窗关闭：窗口宽度已被用户调整，保持 " +
             std::to_string(window_->width()));
      return;
    }
    window_->setGeometry(original_);
    LogApp("账户确认弹窗关闭：窗口恢复为 " +
           std::to_string(original_.width()) + "x" +
           std::to_string(original_.height()));
  }

  QWidget* window_ = nullptr;
  GameFitController* fit_ = nullptr;
  bool visible_[2] = {false, false};
  bool active_ = false;
  bool expanded_ = false;
  QRect original_;
  int expanded_width_ = 0;
};

// E5：--migrate-data 辅助进程。
//
// 设置页改了配置目录后，当前进程必须退出才能拿到独占租约；旧版的做法是
// 另起一个自身进程，带 --wait-for-pid 等原窗口退出，再完成复制。这里保持
// 同一套命令行契约，方便脚本/旧快捷方式继续工作。
int RunDataMigration(const std::vector<std::string>& arguments) {
  for (size_t index = 0; index + 1 < arguments.size(); ++index) {
    if (arguments[index] != "--wait-for-pid") {
      continue;
    }
    const long pid = std::strtol(arguments[index + 1].c_str(), nullptr, 10);
    if (pid <= 0) {
      continue;
    }
    HANDLE process =
        ::OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
    if (process != nullptr) {
      // 旧版最多等 2 分钟；超时也继续尝试，拿不到租约会顺延。
      ::WaitForSingleObject(process, 120000);
      ::CloseHandle(process);
    }
  }

  grancypher::ProfileManager profiles(
      grancypher::ProfileManager::DefaultDataDirectory(),
      grancypher::ProfileManager::DefaultProgramDirectory());
  std::string error;
  std::string name = profiles.ResolveStartupProfile(arguments, &error);
  if (name.empty()) {
    name = grancypher::ProfileManager::kDefaultProfile;
  }
  grancypher::LogApp("迁移进程启动：配置 " + name);
  bool failed = false;
  if (profiles.PendingRelocation(name)) {
    if (profiles.TryCompletePendingRelocation(name, &error)) {
      grancypher::LogApp("迁移进程：配置目录迁移完成");
    } else {
      grancypher::LogApp("迁移进程：配置目录迁移失败: " + error);
      failed = true;
    }
  }
  // 缓存搬移和配置迁移可能同时排队，两件事都要尝试；任一失败留给下次
  // 启动继续（旧版同样不丢待办）。
  const bool copied = profiles.TryCompletePendingCacheCopy(name, &error);
  if (!error.empty()) {
    grancypher::LogApp("迁移进程：缓存复制失败: " + error);
    failed = true;
  } else if (copied) {
    grancypher::LogApp("迁移进程：缓存复制完成");
  }
  if (!failed && !profiles.PendingRelocation(name)) {
    grancypher::LogApp("迁移进程：没有待完成的迁移");
  }
  grancypher::LogApp(failed ? "迁移进程未完成" : "迁移进程完成: " + name);
  if (!failed && std::find(arguments.begin(), arguments.end(), "--welcome-complete") != arguments.end())
    QFile::remove(QString::fromStdWString(profiles.ProfileDirectory(name).value()) + "/welcome-pending." + QString::fromStdString(name) + ".flag");
  if (!failed && std::find(arguments.begin(), arguments.end(), "--relaunch") != arguments.end()) {
    wchar_t executable[32768]{};
    ::GetModuleFileNameW(nullptr, executable, 32768);
    if (!QProcess::startDetached(QString::fromWCharArray(executable),
        {"--profile", QString::fromStdString(name)},
        QString::fromStdWString(profiles.program_directory().value()))) return 1;
  }
  return failed ? 1 : 0;
}

// 速达按钮的提示文字。存过网址就把它一起显示出来：旧版是存完弹一条 flyout，
// 而本仓库的 vendor 把 ElaMessageBar 整个关掉了，tooltip 成了唯一能看见
// 「现在存的是哪个站」的地方。
QString QuickAccessTip(const grancypher::AppSettings& settings) {
  QString tip = QString::fromUtf8("速达（左键打开，右键设为当前网址）");
  if (!settings.quick_access_url.empty()) {
    tip += QString::fromUtf8("\n") +
           QString::fromStdString(settings.quick_access_url);
  }
  return tip;
}

}  // namespace
// ---------------------------------------------------------------------------
// 外壳窗口
// ---------------------------------------------------------------------------
namespace {

// 内容区是一串原生子窗口：BrowserViewport 强制原生后，Qt 把沿途祖先控件都
// 变成了原生窗口，最里面再挂着 CEF 的 Chrome_WidgetWin_1。鼠标落在子窗口
// 上时 WM_NCHITTEST 在子窗口就停了，顶层 ElaAppBar 的缩放边框判定收不到，
// 可抓的只剩布局外侧那 1 DIP 的缝，右侧竖栏上尤其难抓。让子窗口在边框
// 范围内答 HTTRANSPARENT，把命中测试交还给顶层；范围与 ElaAppBar 的判定
// 保持一致（竖栏一侧在标题栏以下放宽到 14 DIP）。
constexpr UINT_PTR kShellEdgeSubclass = 0x47534548;
constexpr wchar_t kShellSidebarEdgeProp[] = L"GrancypherSidebarResizeEdge";

LRESULT CALLBACK ShellEdgeHitTest(HWND window, UINT message, WPARAM wp,
                                  LPARAM lp, UINT_PTR id, DWORD_PTR root_data);

BOOL CALLBACK InstallShellEdgeChild(HWND child, LPARAM root) {
  SetWindowSubclass(child, ShellEdgeHitTest, kShellEdgeSubclass,
                    static_cast<DWORD_PTR>(root));
  return TRUE;
}

void InstallShellEdgeSubtree(HWND root, HWND subtree) {
  SetWindowSubclass(subtree, ShellEdgeHitTest, kShellEdgeSubclass,
                    reinterpret_cast<DWORD_PTR>(root));
  ::EnumChildWindows(subtree, InstallShellEdgeChild,
                     reinterpret_cast<LPARAM>(root));
}

int ShellResizeBorder(HWND root) {
  const UINT dpi = ::GetDpiForWindow(root);
  using GetSystemMetricsForDpiFn = int(WINAPI*)(int, UINT);
  static const auto metrics_for_dpi =
      reinterpret_cast<GetSystemMetricsForDpiFn>(reinterpret_cast<void*>(
          ::GetProcAddress(::GetModuleHandleW(L"user32.dll"),
                           "GetSystemMetricsForDpi")));
  if (metrics_for_dpi != nullptr) {
    return metrics_for_dpi(SM_CXSIZEFRAME, dpi) +
           metrics_for_dpi(SM_CXPADDEDBORDER, dpi);
  }
  return std::max(1, static_cast<int>(dpi * 8 / 96));
}

LRESULT CALLBACK ShellEdgeHitTest(HWND window, UINT message, WPARAM wp,
                                  LPARAM lp, UINT_PTR id, DWORD_PTR root_data) {
  const HWND root = reinterpret_cast<HWND>(root_data);
  if (message == WM_NCHITTEST && IsWindow(root) && !IsZoomed(root)) {
    RECT bounds{};
    ::GetWindowRect(root, &bounds);
    MONITORINFO monitor{sizeof(MONITORINFO)};
    const bool full_screen =
        ::GetMonitorInfoW(::MonitorFromWindow(root, MONITOR_DEFAULTTONEAREST),
                          &monitor) &&
        bounds.left == monitor.rcMonitor.left &&
        bounds.top == monitor.rcMonitor.top &&
        bounds.right == monitor.rcMonitor.right &&
        bounds.bottom == monitor.rcMonitor.bottom;
    const int px = static_cast<short>(LOWORD(lp));
    const int py = static_cast<short>(HIWORD(lp));
    if (!full_screen && px >= bounds.left && px < bounds.right &&
        py >= bounds.top && py < bounds.bottom) {
      const UINT dpi = ::GetDpiForWindow(root);
      const int margin = ShellResizeBorder(root);
      int left_margin = margin;
      int right_margin = margin;
      const int sidebar_edge = static_cast<int>(reinterpret_cast<intptr_t>(
          ::GetPropW(root, kShellSidebarEdgeProp)));
      if (sidebar_edge != 0 &&
          py - bounds.top >= MulDiv(30, static_cast<int>(dpi), 96)) {
        const int sidebar_margin =
            std::max(margin, MulDiv(14, static_cast<int>(dpi), 96));
        (sidebar_edge < 0 ? left_margin : right_margin) = sidebar_margin;
      }
      if (px - bounds.left < left_margin ||
          bounds.right - px <= right_margin ||
          bounds.bottom - py <= margin)
        return HTTRANSPARENT;
    }
  }
  if (message == WM_PARENTNOTIFY && LOWORD(wp) == WM_CREATE) {
    const HWND child = reinterpret_cast<HWND>(lp);
    if (IsWindow(child) && IsChild(window, child))
      InstallShellEdgeSubtree(root, child);
  }
  if (message == WM_NCDESTROY)
    RemoveWindowSubclass(window, ShellEdgeHitTest, id);
  return DefSubclassProc(window, message, wp, lp);
}

}  // namespace

// 旧版把整个窗口的构建过程直接写在 WinMain 里。多窗口要求同一套界面能被
// 建多次，所以把「一个窗口」的全部状态收进这里：控件、定时器、两套浏览器
// 回调、分屏和扩展按钮。进程级的东西（设置、书签、扩展宿主、CEF）只有
// 一份，通过构造函数传引用进来。
//
// 成员名刻意和原来的局部变量保持一致，构建代码因此可以原样搬进来。
// Main and auxiliary windows must use the same theme tint and material strength.
// ElaWindow's default material path clears to transparent without applying either.
class MainSurfaceWindow : public ElaWindow {
 public:
  void SetWindowDragHandlers(std::function<void()> started,
                             std::function<void(bool)> finished) {
    window_drag_started_ = std::move(started);
    window_drag_finished_ = std::move(finished);
  }

  void SetSidebarResizeEdge(int edge) {
    sidebar_resize_edge_ = edge;
    setProperty("GrancypherSidebarResizeEdge", edge);
    if (const HWND hwnd = reinterpret_cast<HWND>(internalWinId()))
      ApplySidebarResizeEdgeProp(hwnd);
  }

  void InstallEdgeHitTest() {
    const HWND root = reinterpret_cast<HWND>(winId());
    if (root == nullptr) return;
    ApplySidebarResizeEdgeProp(root);
    ::EnumChildWindows(root, InstallShellEdgeChild,
                       reinterpret_cast<LPARAM>(root));
  }

 protected:
  bool nativeEvent(const QByteArray& type, void* message, qintptr* result) override {
    if (type == "windows_generic_MSG" && message) {
      const auto* msg = static_cast<const MSG*>(message);
      if (msg->message == WM_NCCREATE && msg->hwnd != nullptr) {
        ApplySidebarResizeEdgeProp(msg->hwnd);
      } else if (msg->message == WM_SHOWWINDOW && msg->wParam) {
        InstallEdgeHitTest();
      } else if (msg->message == WM_PARENTNOTIFY &&
                 LOWORD(msg->wParam) == WM_CREATE) {
        const HWND child = reinterpret_cast<HWND>(msg->lParam);
        if (child != nullptr && ::IsWindow(child) &&
            ::IsChild(msg->hwnd, child))
          InstallShellEdgeSubtree(msg->hwnd, child);
      } else if (msg->message == WM_ENTERSIZEMOVE || msg->message == WM_EXITSIZEMOVE) {
        RECT bounds{};
        ::GetWindowRect(msg->hwnd, &bounds);
        const int native_width = bounds.right - bounds.left;
        if (msg->message == WM_ENTERSIZEMOVE) {
          drag_start_width_ = native_width;
          if (window_drag_started_) window_drag_started_();
        } else if (drag_start_width_ > 0) {
          const bool width_changed = drag_start_width_ != native_width;
          drag_start_width_ = 0;
          if (window_drag_finished_) window_drag_finished_(width_changed);
        }
      }
    }
    return ElaWindow::nativeEvent(type, message, result);
  }

  void paintEvent(QPaintEvent* event) override {
    if (grancypher::ui::MaterialActive(this)) {
      QPainter painter(this);
      grancypher::ui::PaintWindowBackdrop(painter, rect());
      return;
    }
    ElaWindow::paintEvent(event);
  }

 private:
  void ApplySidebarResizeEdgeProp(HWND hwnd) {
    ::SetPropW(hwnd, kShellSidebarEdgeProp,
               reinterpret_cast<HANDLE>(static_cast<intptr_t>(sidebar_resize_edge_)));
  }

  std::function<void()> window_drag_started_;
  std::function<void(bool)> window_drag_finished_;
  int drag_start_width_ = 0;
  int sidebar_resize_edge_ = 0;
};

struct ShellWindow {
  struct ShellUiState {
    bool address_bar_visible = false;
    int address_bar_height = grancypher::kAddressBarStandard;
    bool address_bar_navigation_visible = false;
    int address_bar_address_width = grancypher::kAddressBarWidthAuto;
    bool address_bar_address_visible = true;
  };

  struct SidePanelTabInfo {
    QString folder;
    QString url;
    QString title;
    QString icon_path;
  };

  ShellWindow(QApplication& app_,
              grancypher::AppSettings& settings_,
              grancypher::BookmarkStore& store_,
              grancypher::BookmarkIconCache& icon_cache_,
              grancypher::ProfileManager& profiles_,
              const std::string& profile_name_,
              grancypher::ExtensionHost& extension_host_,
              QHash<QString, QString>& extension_ids_,
              int& extension_debug_port_,
              const std::wstring& profile_directory_,
              const std::wstring& settings_path_,
              const std::wstring& bookmarks_path_,
              const QIcon& app_icon_,
              HANDLE activate_event_,
              HANDLE activate_ack_,
              std::function<grancypher::ManagedCacheConfig()> managed_cache_config_)
      : app(app_),
        settings(settings_),
        store(store_),
        icon_cache(icon_cache_),
        profiles(profiles_),
        profile_name(profile_name_),
        extension_host(extension_host_),
        extension_ids(extension_ids_),
        extension_debug_port(extension_debug_port_),
        profile_directory(profile_directory_),
        settings_path(settings_path_),
        bookmarks_path(bookmarks_path_),
        app_icon(app_icon_),
        activate_event(activate_event_),
        activate_ack(activate_ack_),
        managed_cache_config(std::move(managed_cache_config_)) {
    s_instances.push_back(this);
  }

  ~ShellWindow();

  void Build();
  bool Start(const grancypher::CefHostConfig& new_config);

  auto extension_tab_meta(const QString& folder, QString* name,
                                     QString* icon_path,
                                     QString* version = nullptr,
                                     QString* popup_path = nullptr) {
    QFile manifest(folder + QStringLiteral("/manifest.json"));
    if (!manifest.open(QIODevice::ReadOnly)) {
      return;
    }
    const QJsonDocument document =
        QJsonDocument::fromJson(manifest.readAll());
    manifest.close();
    if (!document.isObject()) {
      return;
    }
    const QJsonObject object = document.object();
    *name = object.value(QStringLiteral("name")).toString();
    if (name->isEmpty() || name->startsWith(QStringLiteral("__MSG_"))) {
      const QString key = name->mid(6, name->size() - 8);
      QFile messages(folder + QStringLiteral("/_locales/") +
          object.value(QStringLiteral("default_locale")).toString(QStringLiteral("en")) +
          QStringLiteral("/messages.json"));
      QString localized;
      if (messages.open(QIODevice::ReadOnly))
        localized = QJsonDocument::fromJson(messages.readAll()).object()
            .value(key).toObject().value(QStringLiteral("message")).toString();
      *name = localized.isEmpty() ? QDir(folder).dirName() : localized;
    }
    if (version != nullptr) {
      *version = object.value(QStringLiteral("version")).toString();
    }
    if (popup_path != nullptr) {
      const QJsonValue action = object.value(QStringLiteral("action"));
      if (action.isObject()) {
        *popup_path = action.toObject()
                          .value(QStringLiteral("default_popup"))
                          .toString();
      }
    }
    QString icon_file;
    int best_size = -1;
    const QJsonValue icons = object.value(QStringLiteral("icons"));
    if (icons.isObject()) {
      const QJsonObject map = icons.toObject();
      for (auto it = map.begin(); it != map.end(); ++it) {
        bool ok = false;
        const int size = it.key().toInt(&ok);
        if (!ok || !it.value().isString()) {
          continue;
        }
        if (size > best_size) {
          best_size = size;
          icon_file = it.value().toString();
        }
      }
    }
    if (!icon_file.isEmpty()) {
      *icon_path = QDir::isAbsolutePath(icon_file)
                       ? icon_file
                       : folder + QStringLiteral("/") + icon_file;
    }
  }

  auto tab_title(const QList<SidePanelTabInfo>& tabs,
                            const QString& url) {
    for (const SidePanelTabInfo& tab : tabs) {
      if (tab.url == url) {
        return tab.title;
      }
    }
    return QString::fromUtf8("侧边栏");
  }

  bool is_tarou_panel(const QString& url) const {
    const QUrl page(url);
    if (page.scheme() != QStringLiteral("chrome-extension") ||
        !grancypher::IsTarouPanelPage(page.path(), page.query())) return false;
    for (auto it = extension_ids.cbegin(); it != extension_ids.cend(); ++it)
      if (it.value() == page.host() && grancypher::IsTarouExtensionFolder(it.key())) return true;
    return false;
  }

  QByteArray tarou_background_css() {
    if (settings.tarou_background_path.empty()) return {};
    const QFileInfo file(QString::fromStdString(settings.tarou_background_path));
    const auto modified = file.lastModified();
    const auto file_size = file.size();
    if (tarou_background_file != file.filePath() ||
        tarou_background_modified != modified || tarou_background_file_size != file_size) {
      tarou_background_data.clear();
      tarou_background_file = file.filePath();
      tarou_background_modified = modified;
      tarou_background_file_size = file_size;

      QImageReader reader(file.filePath());
      reader.setAutoTransform(true);
      const QSize size = reader.size();
      if (!size.isValid()) return {};
      if (size.width() > 1920 || size.height() > 1920)
        reader.setScaledSize(size.scaled(1920, 1920, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
      const QImage image = reader.read();
      QByteArray bytes;
      QBuffer buffer(&bytes);
      const bool alpha = image.hasAlphaChannel();
      if (image.isNull() || !buffer.open(QIODevice::WriteOnly) ||
          !image.save(&buffer, alpha ? "PNG" : "JPEG", alpha ? -1 : 94)) return {};
      tarou_background_data = alpha ? "data:image/png;base64," : "data:image/jpeg;base64,";
      tarou_background_data += bytes.toBase64();
    }
    if (tarou_background_data.isEmpty()) return {};

    const int opacity = settings.tarou_background_overlay
        ? qRound(std::clamp(settings.tarou_background_opacity, 0.0, 1.0) * 100)
        : 100;
    const int brightness = std::clamp(settings.tarou_background_brightness, 0, 100);
    return R"CSS(
      html { isolation: isolate; background: #000 !important; }
      body, #app { background: transparent !important; }
      html::before {
        content: "";
        position: fixed;
        inset: 0;
        z-index: -1;
        pointer-events: none;
        background: center / cover no-repeat url(")CSS" +
        tarou_background_data + "\"); opacity:" + QByteArray::number(opacity) +
        "%; filter: brightness(" + QByteArray::number(brightness) + "%); }";
  }

  std::string tarou_panel_style_script(const QUrl& url) {
    QByteArray css = tarou_background_css();
    const int opacity = qRound(std::clamp(settings.tarou_card_opacity, 0.0, 1.0) * 100);
    if (opacity < 100) {
      css += "html { --grancypher-tarou-card-opacity: " + QByteArray::number(opacity) +
             "%; }";
      // Tarou's dashboard renders cards and the status table as siblings.
      // Move the table fill to its individual cells so the two fills never stack.
      css += R"CSS(
        #app [grid][gap-10px] > .el-card {
          background-color: color-mix(in srgb, var(--el-card-bg-color)
              var(--grancypher-tarou-card-opacity), transparent);
        }
        #app [grid][gap-10px] > .el-descriptions .el-descriptions__body {
          background-color: transparent;
        }
        #app [grid][gap-10px] > .el-descriptions .el-descriptions__cell {
          background-color: color-mix(in srgb, var(--el-fill-color-blank)
              var(--grancypher-tarou-card-opacity), transparent);
        }
        #app [grid][gap-10px] > .el-descriptions .el-descriptions__label.is-bordered-label {
          background-color: color-mix(in srgb, var(--el-descriptions-item-bordered-label-background)
              var(--grancypher-tarou-card-opacity), transparent);
        }
      )CSS";
    }
    if (css.isEmpty()) return {};

    const QByteArray args = QJsonDocument(QJsonArray{
        url.host(), url.path(), QString::fromLatin1(css)}).toJson(QJsonDocument::Compact);
    return (QByteArray(R"JS((([host, path, css]) => {
      if (location.protocol !== 'chrome-extension:' ||
          location.host !== host || location.pathname !== path) return;
      const style = document.createElement('style');
      style.id = 'grancypher-tarou-background';
      style.textContent = css;
      document.getElementById(style.id)?.remove();
      document.head.appendChild(style);
    })()JS") + args + ");").toStdString();
  }

  void place_extension_sidebar(bool tarou) {
    const bool left = tarou &&
        settings.tarou_sidebar_side == grancypher::TarouSidebarSide::kLeft;
    body->removeWidget(ext_side);
    body->removeWidget(extension_sidebar_handle);
    const int split_index = body->indexOf(split);
    body->insertWidget(left ? split_index : split_index + 1, ext_side);
    body->insertWidget(body->indexOf(split) + (left ? 0 : 1), extension_sidebar_handle);
    extension_sidebar_handle->SetPanelOnLeft(left);
  }

  QRect without_extension_sidebar(QRect bounds) const {
    const QRect& before = sidebar_before_expand;
    const QRect& after = sidebar_after_expand;
    if (!before.isValid()) return bounds;
    bounds.setWidth(std::max(window.minimumWidth(),
                             bounds.width() - (after.width() - before.width())));
    bounds.translate(before.x() - after.x(), 0);
    return bounds;
  }

  void record_sidebar_frame_change(const QRect& before) {
    if (!sidebar_before_expand.isValid()) {
      sidebar_before_expand = before;
      sidebar_after_expand = before;
    }
    sidebar_after_expand.translate(window.x() - before.x(), 0);
    sidebar_after_expand.setWidth(sidebar_after_expand.width() +
                                  window.width() - before.width());
    TrackNormalGeometry();
  }

  void resize_extension_sidebar(int requested_width) {
    const bool fixed_frame = window.isMaximized() || window.isFullScreen();
    const int old_width = ext_side->width();
    const int room = fixed_frame
        ? std::max(0, split->width() - std::max(kMinGameWidth, split->minimumSizeHint().width()))
        : window.maximumWidth() - window.width();
    const int limit = std::min(1000, old_width + room);
    const int width = std::clamp(requested_width, std::min(180, limit), limit);
    const int delta = width - old_width;
    if (delta == 0) return;

    const bool tarou = is_tarou_panel(ext_side->url());
    (tarou ? tarou_sidebar_width : extension_sidebar_width) = width;
    (tarou ? settings.tarou_sidebar_width : settings.extension_sidebar_width) =
        width;
    if (fixed_frame) {
      ext_side->setFixedWidth(width);
      body->activate();
      return;
    }

    const QRect before(window.pos(), window.size());
    const auto pane_widths = split->sizes();
    const bool left = tarou &&
        settings.tarou_sidebar_side == grancypher::TarouSidebarSide::kLeft;
    ext_side->setFixedWidth(width);
    window.resize(before.width() + delta, before.height());
    if (!left) window.move(before.x() - delta, before.y());
    body->activate();
    split->setSizes(pane_widths);

    record_sidebar_frame_change(before);
  }

  void open_side_panel(const QString& folder, bool toggle = true,
                                   const QString& requested_url = QString()) {
    const QList<SidePanelTabInfo> tabs = collect_side_panel_tabs();
    if (tabs.isEmpty() && requested_url.isEmpty()) {
      LogApp("没有扩展提供侧栏页面，侧边栏打不开");
      return;
    }
    QString url;
    if (!requested_url.isEmpty()) {
      url = requested_url;
    } else if (!folder.isEmpty()) {
      url = side_panel_url_for(folder);
      if (url.isEmpty()) {
        LogApp("扩展没有可用的侧栏页面: " + folder.toStdString());
        return;
      }
    } else if (ext_side->is_open() && !ext_side->url().isEmpty()) {
      // 竖栏按钮 = 切换显隐：开着时保持当前 tab，再点一次收起。
      url = ext_side->url();
    } else {
      url = tabs.first().url;
    }
    if (is_tarou_panel(url)) {
      if (settings.tarou_open_mode == grancypher::TarouOpenMode::kPopup) {
        if (grancypher::ActivateTarouPopup(&window)) return;
        bool closing_sidebar = false;
        for (ShellWindow* instance : s_instances) {
          if (instance->ext_side && instance->ext_side->is_open() &&
              instance->is_tarou_panel(instance->ext_side->url())) {
            instance->ext_side->CloseView();
          }
          if (instance->ext_side && instance->ext_side->has_pending_close()) closing_sidebar = true;
        }
        // Let CEF finish destroying the old document before Tarou checks for
        // duplicate runtime contexts in its new panel.
        if (closing_sidebar) {
          QTimer::singleShot(30, &window, [this, folder, url] { open_side_panel(folder, false, url); });
          return;
        }
        QTimer::singleShot(0, &window, [this, url] {
          if (!grancypher::ActivateTarouPopup(&window))
            grancypher::OpenShellWindowPopup(window_id, url.toStdString(), 360, 800);
        });
        return;
      }
      if (grancypher::CloseTarouPopup(&window)) {
        QTimer::singleShot(50, &window, [this, folder, toggle, requested_url] {
          open_side_panel(folder, toggle, requested_url);
        });
        return;
      }
    }
    QString title = tab_title(tabs, url);
    QString requested_icon;
    if (!requested_url.isEmpty()) extension_tab_meta(folder, &title, &requested_icon);
    // 再点一次同一个页面 = 收起。
    const bool same = ext_side->is_open() && ext_side->url() == url;
    auto items = tab_items();
    if (!requested_url.isEmpty()) {
      bool found = false;
      for (const auto& item : items) if (item.url == url) found = true;
      if (!found) items.append({url, title, requested_icon});
    }
    ext_side->SetTabs(items, url);
    if (same && !toggle) {
      ext_side->Open(url, title);
      return;
    }
    if (same) {
      ext_side->CloseView();
      return;
    }
    if (ext_side->is_open()) {
      ext_side->CloseView();
    }
    const bool tarou = is_tarou_panel(url);
    place_extension_sidebar(tarou);
    ext_side->SetHeaderVisible(!tarou);
    ext_side->setFixedWidth(tarou ? tarou_sidebar_width : extension_sidebar_width);
    ext_side->Open(url, title, tarou ? tarou_panel_style_script(QUrl(url)) : std::string());
    LogApp("扩展侧边栏已展开: " + url.toStdString() + "（" +
           std::to_string(tabs.size()) + " 个可用 tab）");
  }

  auto add_rail_button(grancypher::SidebarSection section,
                             const char* id, ElaIconType::IconName icon,
                             const char* tip,
                             const std::function<void()>& action,
                             bool pinned_last = false) {
    return rail->AddButton(section, id, icon, QString::fromUtf8(tip), action,
                           pinned_last);
  }

  // ---- 进程级状态（所有窗口共用）----
  QApplication& app;
  grancypher::AppSettings& settings;
  grancypher::BookmarkStore& store;
  grancypher::BookmarkIconCache& icon_cache;
  grancypher::ProfileManager& profiles;
  std::string profile_name;
  grancypher::ExtensionHost& extension_host;
  QHash<QString, QString>& extension_ids;
  int& extension_debug_port;
  std::wstring profile_directory;
  std::wstring settings_path;
  std::wstring bookmarks_path;
  const QIcon& app_icon;
  HANDLE activate_event = nullptr;
  HANDLE activate_ack = nullptr;
  std::function<grancypher::ManagedCacheConfig()> managed_cache_config;

  // ---- 本窗口 ----
  grancypher::ShellWindowId window_id = 0;
  grancypher::CefHostConfig config;
  grancypher::ShellWindowCallbacks callbacks;

  grancypher::WindowGeometry geometry;
  MainSurfaceWindow window;
  QWidget* page = nullptr;
  QHBoxLayout* root = nullptr;
  QVBoxLayout* outer = nullptr;
  QWidget* center = nullptr;
  QHBoxLayout* body = nullptr;
  grancypher::AddressBar* address_bar = nullptr;
  grancypher::AddressBar* secondary_address_bar = nullptr;
  QString shell_ui_path;
  ShellUiState shell_ui;
  std::function<ShellUiState()> load_shell_ui;
  std::function<void(const ShellUiState&)> save_shell_ui;
  int active_pane = 0;
  grancypher::BrowserState pane_state[2];
  GameFitController game_fit{settings};
  grancypher::BookmarkBar* top_bar = nullptr;
  grancypher::BookmarkBar* bottom_bar = nullptr;
  PaneSplitter* split = nullptr;
  BrowserViewport* viewport = nullptr;
  BrowserViewport* secondary_viewport = nullptr;
  grancypher::ExtensionView* ext_popup = nullptr;
  grancypher::ExtensionView* ext_side = nullptr;
  ExtensionSidebarHandle* extension_sidebar_handle = nullptr;
  int tarou_sidebar_width =
      std::clamp(settings.tarou_sidebar_width, 180, 1000);
  int extension_sidebar_width =
      std::clamp(settings.extension_sidebar_width, 180, 1000);
  QString tarou_background_file;
  QDateTime tarou_background_modified;
  qint64 tarou_background_file_size = -1;
  QByteArray tarou_background_data;
  QRect sidebar_before_expand;
  QRect sidebar_after_expand;
  grancypher::NavRail* rail = nullptr;
  grancypher::SidebarBookmarks* rail_bookmarks = nullptr;
  IdentityDialogController identity_dialog;
  QWinEventNotifier* activation_notifier = nullptr;
  std::unique_ptr<TextInputShortcutGuard> shortcut_guard;
  QMenu split_menu;
  QMenu menu;
  std::vector<QAction*> overflow_actions;
  // 菜单 / 分屏菜单里的动作。必须归窗口持有：Build() 返回后局部指针就
  // 没了，而这些动作的 triggered / 异步回调活得比 Build() 久。
  QAction* swap_action = nullptr;
  QAction* close_left_action = nullptr;
  QAction* close_right_action = nullptr;
  QAction* icons_action = nullptr;
  QAction* update_action = nullptr;
  QAction* skip_update_action = nullptr;
  QAction* release_page_action = nullptr;
  QAction* theme_action = nullptr;
  QAction* debug_action = nullptr;
  QAction* devtools_action = nullptr;
  QAction* about_action = nullptr;
  QAction* close_action = nullptr;
  // 装到 qApp 上的事件过滤器，随窗口一起销毁。
  PopupDismissWatcher* popup_dismiss = nullptr;
  // 窗口关闭事件过滤器（关闭该窗口的 CEF 浏览器，见 BeginClose）。
  ShellCloseFilter* close_filter = nullptr;

  std::function<BrowserViewport*()> active_viewport;
  std::function<void()> sync_address_bars;
  std::function<QRect()> game_rect;
  std::function<QString(const QString&)> extension_id_for;
  std::function<bool(const QString&)> extension_enabled;
  std::function<QString(const QString&)> side_panel_url_for;
  std::function<QList<SidePanelTabInfo>()> collect_side_panel_tabs;
  std::function<QList<grancypher::ExtensionView::TabItem>()> tab_items;
  std::function<void(const QString&, const QString&, const QString&,
                     const QPoint&)>
      open_ext_popup;
  std::function<void(const char*)> close_ext_popup;
  std::function<void(int)> switch_active_pane;
  std::function<void(const grancypher::AddressBarOptions&)>
      apply_address_bar_options;

  QPointer<grancypher::SettingsDialog> settings_dialog;
  QPointer<grancypher::SettingsDialog> profile_manager_dialog;
  QPointer<QDialog> restart_prompt;
  std::function<void(const std::string&, const QString&)> open_profile_manager;
  std::function<void(const QString&)> open_settings_page;
  std::function<void()> open_settings;
  std::function<void()> apply_sidebar;
  std::function<void()> apply_always_on_top;
  std::function<void(bool)> set_always_on_top;
  std::function<void()> apply_boss_key;
  std::function<void()> apply_bookmark_bar;
  std::function<void()> rebuild_shortcuts;
  std::function<void()> update_pin_state;
  std::function<void()> toggle_split;
  std::function<void()> swap_split_panes;
  std::function<void(bool)> close_split_side;
  std::function<void()> toggle_window_visibility;
  std::function<void()> clear_boss_hotkeys;
  std::function<void(const QString&)> open_extension_manager;
  std::optional<QString> pending_extension_manager;
  std::function<void()> restart_badge_watcher;
  std::function<void(const QString&)> add_extension_button;
  std::function<void(const QString&)> remove_extension_button;
  std::function<void()> refresh_extension_ids;
  std::function<void()> open_icon_manager;
  std::function<void()> add_current_bookmark;
  std::function<void()> on_bookmarks_changed;
  std::function<void(const std::string&)> open_bookmark_manager;
  std::function<void(grancypher::BookmarkBar*, bool)> wire_bar;
  std::function<void()> reset_update_entry;
  std::function<void()> show_pending_entry;
  std::function<void()> begin_update_download;
  std::function<void()> show_startup_update_prompt;
  std::function<void(bool)> run_update_check;
  std::function<void(bool)> persist_split_flag;
  std::function<bool(bool restoring)> open_secondary_pane;
  std::function<void()> close_secondary_pane;
  std::function<void()> sync_store_extensions;
  std::function<std::vector<std::string>()> enabled_extension_folders;
  std::function<void()> start_badge_watcher;
  std::function<bool(const std::string&, std::optional<POINT>)> run_shortcut;
  std::function<void(const std::string&)> add_shortcut;
  std::function<void()> refresh_mouse_shortcuts;
  std::function<void(const std::string&)> navigate;
  std::function<std::string()> current_url;

  grancypher::ExtensionManagerWindow* extension_manager = nullptr;
  grancypher::IconManagerWindow* icon_manager = nullptr;
  grancypher::BookmarkManagerWindow* bookmark_manager = nullptr;
  grancypher::FloatingBookmarks* floating = nullptr;
  std::unique_ptr<WindowFollower> floating_follower;
  QHash<QString, grancypher::ExtensionActionButton*> extension_buttons;
  QSet<QString> dynamic_icon_applied;
  QHash<QString, QString> registry_extension_roots;
  grancypher::ExtensionPreferencesWatch* preferences_watch = nullptr;
  grancypher::ExtensionBadgeWatcher badge_watcher;
  grancypher::UpdateService* update_service = nullptr;
  QPointer<grancypher::ShellDialog> startup_update_prompt;
  grancypher::AppRelease pending_release;
  bool has_pending_release = false;
  bool debug_auto_triggered = false;
  std::string update_test_mode;
  QPointer<grancypher::AboutWindow> about_window;
  std::vector<std::unique_ptr<grancypher::GlobalHotkey>> boss_hotkeys;
  std::vector<std::unique_ptr<QShortcut>> window_shortcuts;
  grancypher::MouseShortcutListener mouse_shortcuts;
  ElaIconButton* address_bar_button = nullptr;
  ElaIconButton* split_button = nullptr;
  ElaIconButton* always_on_top_button = nullptr;
  ElaIconButton* extensions_button = nullptr;
  ElaIconButton* settings_button = nullptr;
  ElaIconButton* menu_button = nullptr;
  bool split_open = false;
  bool promote_in_progress = false;
  BrowserViewport* pending_old_primary = nullptr;

  // ---- 多窗口协作 ----
  //
  // WinMain 建好窗口对象后填这些回调。新窗口的构建流程和第一个窗口完全
  // 一样（Build + Start），所以这里不需要额外分支。
  std::function<void()> open_new_window;
  // 用户关掉这个窗口、它的浏览器也全部销毁后调用；WinMain 负责把它从
  // 窗口表里摘掉并 delete。
  std::function<void()> notify_closed;
  // 老板键是系统级注册，整个进程只能有一份。WinMain 提供实现，触发时
  // 作用在当前活动窗口上。
  std::function<void()> rebind_boss_keys;
  // 第 N 个窗口的层叠偏移，避免和已有窗口完全重叠。
  int cascade_index = 0;
  // 用户正在关这个窗口：浏览器全部销毁时走 notify_closed，而不是分屏
  // 的「副窗格接管」分支。
  bool closing = false;
  bool browsers_closed = false;
  // 最近一次「正常态」的窗口几何。最大化时 normalGeometry() 会被运行期
  // 的 setGeometry 改坏（实测每轮缩小几十像素），所以自己记。
  QRect last_normal_geometry;

  // 页面加载完成 / 页面内快捷键 / 老板键这些全局回调只能注册一次，
  // 触发时按当前活动窗口转发。registry 只记还活着的窗口。
  inline static std::vector<ShellWindow*> s_instances;
  inline static bool s_extensions_load_started = false;
  static ShellWindow* ActiveInstance();
  static ShellWindow* HoveredInstance(POINT point, int* pane);
  static ShellWindow* FindInstance(grancypher::ShellWindowId window_id);
  void OnMainFrameLoaded();
  void RefreshAfterExtensionLoad();
  // 正常态（非最大化/最小化/全屏）下的几何变化记进 last_normal_geometry。
  void TrackNormalGeometry();
  // 用户点了关闭：把该窗口的浏览器按顺序关掉，销毁完成后走 notify_closed。
  void BeginClose();
  // 浏览器已经全部销毁后，释放 Qt 侧的常驻管理器（WinMain 退出时也调）。
  void Release();

  static constexpr int kSidePanelWidth = 320;
  static constexpr int kMinGameWidth = 180;
};

void ShellWindow::Build() {
  // These fields contain Qt logical pixels. The Win32 restore helper is for
  // the native host and clamps against physical monitor coordinates.
  geometry.width = settings.window_width > 0 ? settings.window_width : 1120;
  geometry.height = settings.window_height > 0 ? settings.window_height : 760;
  if (settings.window_x && settings.window_y) {
    geometry.x = *settings.window_x;
    geometry.y = *settings.window_y;
  } else if (QScreen* screen = QGuiApplication::primaryScreen()) {
    const QRect work = screen->availableGeometry();
    geometry.width = std::min(geometry.width, work.width());
    geometry.height = std::min(geometry.height, work.height());
    geometry.x = work.x() + (work.width() - geometry.width) / 2;
    geometry.y = work.y() + (work.height() - geometry.height) / 2;
  }
  // 后开的窗口不要和已有窗口完全重叠：按序号层叠偏移。第一个窗口
  // （序号 0）保持恢复出来的位置，和旧版单窗口一致。
  if (cascade_index > 0) {
    const int offset = 32 * cascade_index;
    geometry.x += offset;
    geometry.y += offset;
  }
  LogApp("窗口几何 " + std::to_string(geometry.x) + "," +
         std::to_string(geometry.y) + " " + std::to_string(geometry.width) +
         "x" + std::to_string(geometry.height));

  if (!app_icon.isNull()) {
    window.setWindowIcon(app_icon);
  }
  window.setProperty("GrancypherCustomFrame", true);
  // 参与统一表面模型：标题栏、侧栏、书签栏和内容区共用一块窗口表面。
  window.setProperty("GrancypherShellWindow", true);
  // Legacy enum order is Solid/Mica/Acrylic/MicaAlt; DWM values are 1/2/3/4.
  // Preview launchers select an initial value; settings can change it afterwards.
  const QString backdrop_probe = qEnvironmentVariable("GRANCYPHER_BACKDROP_PROBE");
  bool material_test_messages = false;
  if (backdrop_probe == "Mica" || backdrop_probe == "MicaAlt" ||
      backdrop_probe == "Acrylic" || backdrop_probe == "Solid") {
    settings.surface_mode = backdrop_probe == "Mica" ? grancypher::SurfaceMode::kMica
        : backdrop_probe == "Acrylic" ? grancypher::SurfaceMode::kAcrylic
        : backdrop_probe == "MicaAlt" ? grancypher::SurfaceMode::kMicaAlt
        : grancypher::SurfaceMode::kSolid;
    material_test_messages = true;
    // 主窗口可能在更早的 ApplyShellSurface 里就被登记，测试消息开关要
    // 走应用级属性，不能只靠这一次带参数的 EnsureShellBackdrop。
    qApp->setProperty("GrancypherTestMessages", true);
    grancypher::ApplyShellSurface(static_cast<int>(settings.surface_mode) + 1,
                                  settings.material_strength);
  }
  // 透明度变成分层窗口时材质会失效，回到 100% 后要能自己恢复。
  grancypher::AttachSurfaceRefreshHook(
      [] { grancypher::RefreshShellBackdrops(); });
  grancypher::EnsureShellBackdrop(&window, material_test_messages);
  window.setWindowTitle(QString::fromUtf8(kWindowTitle));

  // 恢复出来的几何可能比当前屏幕还大（换过显示器、改过分辨率，或者上次被拖到
  // 屏幕外面）。Qt 不会替你裁剪，窗口会有一半在屏幕外、标题栏抓不到。
  // 夹到窗口中心所在屏幕的可用区域里。
  QRect target(geometry.x, geometry.y, geometry.width, geometry.height);
  QScreen* screen = QGuiApplication::screenAt(target.center());
  if (screen == nullptr) {
    screen = QGuiApplication::primaryScreen();
  }
  if (screen != nullptr) {
    const QRect available = screen->availableGeometry();
    target.setWidth(std::min(target.width(), available.width()));
    target.setHeight(std::min(target.height(), available.height()));
    target.moveLeft(std::clamp(target.left(), available.left(),
                               available.right() - target.width() + 1));
    target.moveTop(std::clamp(target.top(), available.top(),
                              available.bottom() - target.height() + 1));
  }
  window.setGeometry(target);
  // 起手是正常态，先把它当作「最近的正常态几何」；用户之后拖拽/缩放会由
  // TrackNormalGeometry 覆盖。
  last_normal_geometry = target;
  window.setAppBarHeight(kAppBarHeight);
  // 左侧导航栏是 Ela 的「页面路由」那套，Grancypher 只有一个游戏页面，
  // 开着它只是白占 200 多像素。
  window.setIsNavigationBarEnable(false);
  window.setIsCentralStackedWidgetTransparent(true);
  window.setStackSwitchMode(ElaWindowType::None);
  // 只要窗口控制。路由前进/后退属于 Ela 的页面栈，和 CEF 的导航无关，
  // 留在标题栏上会让人误以为是网页的后退键。
  window.setWindowButtonFlags(ElaAppBarType::MinimizeButtonHint |
                              ElaAppBarType::MaximizeButtonHint |
                              ElaAppBarType::CloseButtonHint);

  // ---- 内容区 ----
  //
  // 横向两栏：竖栏贯通整页高度，右边才是「顶部书签栏 / 游戏区 / 底部书签栏」
  // 纵向三段。交汇处（窗口四角附近）归竖栏，书签栏只铺到竖栏边上——竖栏本身
  // 就是窗口边缘的一部分，被书签栏横切一刀会很怪。
  // 书签栏只在 BookmarkBarMode 是 Top / Bottom 时显示，其余形态两条都隐藏
  // （Integrated 把书签铺进竖栏书签段，Floating 是独立的悬浮窗）。
  page = new QWidget(&window);
  root = new QHBoxLayout(page);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);
  outer = new QVBoxLayout();
  root->addLayout(outer, 1);
  // 内容顶到窗口边：游戏区和竖栏就是窗口表面本身，四角由窗口圆角裁掉，
  // 不再在内部留一圈浅色沟槽把内容围成一张卡片。
  outer->setContentsMargins(0, 0, 0, 0);
  outer->setSpacing(0);

  // ---- 地址工具栏 ----
  //
  // 顺序照 Chrome：工具栏在上、书签栏在下。旧版没有这一条，是新加的
  // （CEF 的 Views 工具栏在 CHROME+SetAsChild 模式下拿不到，只能自绘）。
  //
  // 扩展加载器声明在这里而不是文件末尾：地址栏的扩展图标点击要查「这个
  // 目录装载后得到的扩展 id」，只有加载器知道（id 由 Chrome 按路径算，
  // 外壳不自己算）。
  // 目录 → 内核分配的扩展 id。ExtensionHost 的 LoadAsync 会整批替换结果表，
  // 而运行时安装是另一批，所以外壳自己留一份累积的映射。扩展 id 由 Chrome
  // 按绝对路径算，外壳不自己算，只能从装载结果里来。
  // 内核的 remote-debugging 端口。config 要到很后面才建，而扩展管理的回调
  // 在用户点按钮时就要用它，所以先占位、建好 config 再赋值。
  address_bar = new grancypher::AddressBar(page, &settings);
  secondary_address_bar = new grancypher::AddressBar(page, &settings);
  secondary_address_bar->SetBarVisible(false, false);
  // **不进布局**：工具栏是独立顶层窗口，盖在游戏视口顶部（见 address_bar.h
  // 的形态说明）。视口建好后由 AttachTo 贴上去。

  // 地址栏显隐记在**独立的小文件**里，不写 settings.json。
  // settings.json 是旧版兼容契约（90 个键，往返零新增），多塞一个键就破坏
  // 「旧版读回去不丢不增」这条铁律。窗口几何之所以能进 settings.json，
  // 是因为旧版本来就有 WindowX/WindowY 这些字段。
  shell_ui_path =
      QString::fromStdWString(profile_directory) + QStringLiteral("/shell_ui.json");
  // 界面状态（显隐 / 高度 / 导航按钮 / 地址框宽度）全部只落这个文件。
  load_shell_ui = [shell_ui_path = shell_ui_path]() {
    ShellUiState state;
    QFile file(shell_ui_path);
    if (!file.open(QIODevice::ReadOnly)) {
      return state;  // 没记录过：隐藏、标准高度、内嵌
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
      return state;
    }
    const QJsonObject object = document.object();
    state.address_bar_visible =
        object.value(QStringLiteral("address_bar_visible")).toBool(state.address_bar_visible);
    const int height = object.value(QStringLiteral("address_bar_height"))
                           .toInt(grancypher::kAddressBarStandard);
    state.address_bar_height =
        height > 0 ? height : grancypher::kAddressBarStandard;
    state.address_bar_navigation_visible =
        object.value(QStringLiteral("address_bar_navigation_visible"))
            .toBool(false);
    const int address_width =
        object.value(QStringLiteral("address_bar_address_width"))
            .toInt(grancypher::kAddressBarWidthAuto);
    // 0 是「自适应」这个合法值，所以这里不能用 `> 0` 判空，只挡负数。
    state.address_bar_address_width =
        address_width >= 0 ? address_width : grancypher::kAddressBarWidthAuto;
    state.address_bar_address_visible =
        object.value(QStringLiteral("address_bar_address_visible")).toBool(true);
    return state;
  };
  save_shell_ui = [shell_ui_path = shell_ui_path](const ShellUiState& state) {
    QJsonObject object;
    object.insert(QStringLiteral("address_bar_visible"),
                  state.address_bar_visible);
    object.insert(QStringLiteral("address_bar_height"),
                  state.address_bar_height);
    object.insert(QStringLiteral("address_bar_navigation_visible"),
                  state.address_bar_navigation_visible);
    object.insert(QStringLiteral("address_bar_address_width"),
                  state.address_bar_address_width);
    object.insert(QStringLiteral("address_bar_address_visible"),
                  state.address_bar_address_visible);
    // QSaveFile 先写临时文件再改名，关窗时断电不会留下半个 JSON。
    QSaveFile file(shell_ui_path);
    if (!file.open(QIODevice::WriteOnly)) {
      LogApp("保存界面状态失败: " + shell_ui_path.toStdString());
      return;
    }
    if (file.write(QJsonDocument(object).toJson(QJsonDocument::Indented)) < 0 ||
        !file.commit()) {
      LogApp("保存界面状态失败: " + shell_ui_path.toStdString());
    }
  };

  shell_ui = load_shell_ui();
  {
    grancypher::AddressBarOptions options;
    options.height = shell_ui.address_bar_height;
    options.navigation_visible = shell_ui.address_bar_navigation_visible;
    options.address_width = shell_ui.address_bar_address_width;
    options.address_visible = shell_ui.address_bar_address_visible;
    address_bar->ApplyOptions(options);
    secondary_address_bar->ApplyOptions(options);
  }
  // 注意别用 isVisible() 判断：窗口还没 show 时，子控件的 isVisible()
  // 恒为 false，日志会永远写「隐藏」。真正的显隐要等视口建好后
  // AttachTo + SetBarVisible 才生效。
  LogApp(std::string("地址栏初始状态: ") +
         (shell_ui.address_bar_visible ? "显示" : "隐藏") + "，高度 " +
         std::to_string(shell_ui.address_bar_height) + "，导航按钮 " +
         (shell_ui.address_bar_navigation_visible ? "显示" : "隐藏") +
         "，地址框宽度 " +
         std::to_string(shell_ui.address_bar_address_width) + "，地址框 " +
         (shell_ui.address_bar_address_visible ? "显示" : "隐藏"));

  // 当前活动窗格（0 主 / 1 副）与两个窗格最近一次的状态快照。
  // 声明得比视口早：状态回调要先于视口建立，用来接首屏的导航事件。
  // 游戏区自适应。必须比状态回调先声明：回调会把每个窗格的加载状态喂给它，
  // 加载中不按页面尺寸改窗口。

  // 内核状态 → 地址栏。回调在 UI 线程，直接改控件。
  //
  // Each pane updates its own address bar, independently of keyboard focus.
  callbacks.primary_state = [&](const grancypher::BrowserState& state) {
        pane_state[0] = state;
        game_fit.SetPaneLoading(0, state.loading);
        if (address_bar != nullptr) {
          address_bar->ApplyState(state);
        }
  };
  callbacks.secondary_state = [&](const grancypher::BrowserState& state) {
        pane_state[1] = state;
        game_fit.SetPaneLoading(1, state.loading);
        if (secondary_address_bar != nullptr) {
          secondary_address_bar->ApplyState(state);
        }
  };

  top_bar = new grancypher::BookmarkBar(page);
  outer->addWidget(top_bar);
  top_bar->hide();

  center = new QWidget(page);
  body = new QHBoxLayout(center);
  body->setContentsMargins(0, 0, 0, 0);
  body->setSpacing(0);
  outer->addWidget(center, 1);

  bottom_bar = new grancypher::BookmarkBar(page);
  outer->addWidget(bottom_bar);
  bottom_bar->hide();

  // ---- 内核视口 ----
  //
  // A12 双视图：两个浏览器窗格放在一个 QSplitter 里，分隔条 8 DIP（旧版
  // SplitDivider 的宽度）。默认只有主窗格；打开分屏时把副视口加进来。
  split = new PaneSplitter(center);
  split->setHandleWidth(8);
  split->setChildrenCollapsible(false);
  viewport = new BrowserViewport(center);
  viewport->SetInitialPageUrl(settings.home_url.empty() ? kHomeUrl : settings.home_url);
  split->addWidget(viewport);
  body->addWidget(split, 1);

  // 副视口 / 当前活动窗格。活动窗格 = 最后一次拿到焦点的那个，地址栏、
  // 竖栏导航和快捷键都跟着它走；CDP、扩展加载、页面测量仍属于主窗格。

  // 当前应该把地址栏贴在哪个视口上。
  active_viewport = [&]() -> BrowserViewport* {
    if (active_pane == 1 && secondary_viewport != nullptr) {
      return secondary_viewport;
    }
    return viewport;
  };

  // 工具栏贴到游戏视口顶部：宽度取视口宽度，盖在网页本体上。
  // 必须等视口建好、能算出全局坐标之后再调。
  //
  // 启动恢复不播动画：一打开就看到工具栏从上面滑下来会很怪。
  address_bar->AttachTo(viewport);
  address_bar->SetBarVisible(shell_ui.address_bar_visible, false);
  sync_address_bars = [&] {
    address_bar->AttachTo(viewport);
    address_bar->ApplyState(pane_state[0]);
    address_bar->SetBarVisible(shell_ui.address_bar_visible, false);
    secondary_address_bar->AttachTo(secondary_viewport);
    secondary_address_bar->ApplyState(pane_state[1]);
    secondary_address_bar->SetBarVisible(
        secondary_viewport && shell_ui.address_bar_visible, false);
  };

  // ---- 扩展 UI（popup / 侧边栏）----
  //
  // 为什么是「外壳自己开第二个浏览器」而不是让 Chrome 弹：见
  // extension_view.h 与 docs/12。一句话——CEF 没有浏览器 UI，
  // `chrome.action.openPopup()` 返回成功但只多出一个空白窗口，
  // `chrome.sidePanel.open()` 什么都不建。
  //
  // Action popups float; the shared side panel sits to the right of the game panes.
  ext_popup = new grancypher::ExtensionView(
      page, grancypher::ExtensionView::Kind::kPopup);
  ext_side = new grancypher::ExtensionView(
      center, grancypher::ExtensionView::Kind::kSidePanel);
  ext_side->setObjectName(QStringLiteral("ExtensionSidePanel"));
  ext_side->setFixedWidth(kSidePanelWidth);
  body->addWidget(ext_side);
  extension_sidebar_handle = new ExtensionSidebarHandle(
      center, ext_side, [this](int width) { resize_extension_sidebar(width); },
      [this] {
        std::string save_error;
        if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                      &save_error)) {
          LogApp("保存侧栏宽度失败: " + save_error);
        }
      });
  body->addWidget(extension_sidebar_handle);
  extension_sidebar_handle->hide();
  ext_popup->hide();
  ext_side->hide();

  // 游戏区在 `page` 坐标系里的矩形。两个视图都贴着**活动窗格**摆。
  game_rect = [&] {
    BrowserViewport* target = active_viewport();
    return QRect(target->mapTo(page, QPoint(0, 0)), target->size());
  };

  // 目录 → 扩展 id。id 由 Chrome 按绝对路径算，外壳不自己算，
  // 只从加载结果里查（Extensions.loadUnpacked 的返回里就有）。
  // 缓存由 refresh_extension_ids() 回填，见扩展按钮那一节。
  extension_id_for = [&](const QString& folder) -> QString {
    return extension_ids.value(folder);
  };

  // 这个扩展当前是否启用。停用状态只落在 settings.json 里（内核没有运行时
  // 停用接口），启动时据此决定装不装、建不建按钮。
  extension_enabled = [&](const QString& folder) {
    const std::string path = folder.toStdString();
    return std::find(settings.disabled_extension_folders.begin(),
                     settings.disabled_extension_folders.end(),
                     path) == settings.disabled_extension_folders.end();
  };

  // 侧边栏宽度（逻辑像素）。Chrome 的侧栏也是这个量级。

  // 一个扩展的侧栏页面。manifest 里 `side_panel.default_path` 优先；没有就
  // 按名字在目录里猜（见 extension_panel.h——Tarou 的路径只写在 service
  // worker 里，manifest 一个字都没有，只看 manifest 会误判成「没有侧栏」）。
  side_panel_url_for = [&](const QString& folder) -> QString {
    const QString path = grancypher::FindExtensionPanelPage(folder);
    const QString id = extension_id_for(folder);
    if (path.isEmpty() || id.isEmpty()) {
      return QString();
    }
    return QStringLiteral("chrome-extension://") + id + QStringLiteral("/") +
           path;
  };

  // 侧栏 tab / 扩展按钮共用的展示信息：名称 + manifest 里最大的一档图标。
  // |version| 和 |popup_path| 只有竖栏按钮要，侧栏 tab 传真指针时跳过。

  // 所有「真的能打开侧栏」的扩展，按设置里的顺序。侧栏 tab 就按这个顺序排。
  collect_side_panel_tabs = [&] {
    QList<SidePanelTabInfo> tabs;
    for (const std::string& folder_value : settings.extension_folders) {
      const QString folder = QString::fromStdString(folder_value);
      if (!extension_enabled(folder)) {
        continue;
      }
      const QString url = side_panel_url_for(folder);
      if (url.isEmpty()) {
        continue;
      }
      bool duplicate = false;
      for (const SidePanelTabInfo& tab : tabs) {
        if (tab.url == url) {
          duplicate = true;
          break;
        }
      }
      if (duplicate) {
        continue;
      }
      SidePanelTabInfo tab;
      tab.folder = folder;
      tab.url = url;
      extension_tab_meta(folder, &tab.title, &tab.icon_path);
      if (tab.title.isEmpty()) {
        tab.title = QDir(folder).dirName();
      }
      tabs.append(tab);
    }
    return tabs;
  };
  tab_items = [&] {
    QList<grancypher::ExtensionView::TabItem> items;
    for (const SidePanelTabInfo& tab : collect_side_panel_tabs()) {
      items.append({tab.url, tab.title, tab.icon_path});
    }
    return items;
  };

  // 打开侧栏。`folder` 为空 = 竖栏按钮（切换显隐）；指定 folder = 那个
  // 扩展的 tab。
  //
  // All entry points use the panel inside the main window's right edge.
  // Buttons toggle; native sidePanel.open requests only reveal the panel.

  // 点 tab 只换页面，不收起侧栏。
  ext_side->SetTabActivatedHandler([&](const QString& url) {
    if (url.isEmpty()) {
      return;
    }
    QString folder;
    for (auto it = extension_ids.cbegin(); it != extension_ids.cend(); ++it)
      if (it.value() == QUrl(url).host()) { folder = it.key(); break; }
    open_side_panel(folder, false, url);
    LogApp("侧栏切换 tab: " + url.toStdString());
  });


  open_ext_popup = [&](const QString& folder,
                                             const QString& name,
                                             const QString& popup_path,
                                             const QPoint& anchor) {
    const QString id = extension_id_for(folder);
    if (id.isEmpty()) {
      LogApp("扩展 " + name.toStdString() + " 还没装载完成，打不开 popup");
      return;
    }
    // 没有 default_popup 的扩展：点图标在 Chrome 里等于触发
    // `chrome.action.onClicked`。Tarou 就是靠这个开侧边栏，所以这里跟着
    // 开侧栏，而不是弹一个「这个扩展没有 popup」的信息菜单。
    if (grancypher::IsTarouExtensionFolder(folder)) {
      const bool had_popup = grancypher::CloseTarouPopup(&window);
      const bool had_sidebar = ext_side->is_open() && is_tarou_panel(ext_side->url());
      if (had_sidebar) ext_side->CloseView();
      if (!had_popup && !had_sidebar) open_side_panel(folder);
      return;
    }
    if (popup_path.isEmpty()) {
      open_side_panel(folder);
      return;
    }
    const QString url = QStringLiteral("chrome-extension://") + id +
                        QStringLiteral("/") + popup_path;
    // 再点一次同一个图标 = 收起（Chrome 的行为）。
    if (ext_popup->is_open()) {
      const bool same = ext_popup->url() == url;
      ext_popup->CloseView();
      if (same) {
        return;
      }
    }
    const QRect game = game_rect();
    // 竖栏图标旁展开；靠下的图标向上避让，不能固定贴游戏顶部。
    const int width = std::min(360, game.width());
    const int height = std::min(320, game.height());
    const QPoint local = page->mapFromGlobal(anchor);
    const bool left_rail = local.x() < game.center().x();
    const int x = std::clamp(left_rail ? local.x() + 6 : local.x() - width - 32,
                             game.left(), game.right() - width + 1);
    const int y = std::clamp(local.y() - 28, game.top(),
                             game.bottom() - height + 1);
    ext_popup->SetPopupAnchor(anchor);
    ext_popup->setGeometry(x, y, width, height);
    if (qEnvironmentVariableIsSet("GRANCYPHER_LOG_POPUP")) {
      const QPoint origin = ext_popup->mapToGlobal(QPoint(0, 0));
      LogApp("调试：popup 屏幕位置 " + std::to_string(origin.x()) + "," +
             std::to_string(origin.y()) + " " + std::to_string(width) + "x" +
             std::to_string(height));
    }
    ext_popup->Open(url, name);
  };

  ext_popup->SetClosedHandler([] { LogApp("扩展 popup 已关闭"); });

  // 「点别处收起」：Qt 控件走应用级过滤器，游戏区走内核焦点回调（见
  // PopupDismissWatcher 的注释）。
  close_ext_popup = [&](const char* reason) {
    if (!ext_popup->is_open()) {
      return;
    }
    ext_popup->CloseView();
    LogApp(std::string("扩展 popup 已关闭（") + reason + "）");
  };
  popup_dismiss = new PopupDismissWatcher(
      &window,
      [&](const QWidget* widget) {
        if (widget == ext_popup || ext_popup->isAncestorOf(widget)) {
          return true;
        }
        // 扩展图标已经搬到竖栏：按动态属性认，避免这里再去认识具体控件类型。
        for (const QWidget* current = widget; current != nullptr;
             current = current->parentWidget()) {
          if (current->property("grancypherExtensionButton").toBool()) {
            return true;
          }
        }
        return false;
      },
      [&] { close_ext_popup("点击外部"); });
  qApp->installEventFilter(popup_dismiss);
  // 用户关掉这个窗口：关掉它自己的浏览器，销毁完成后由 WinMain 回收对象。
  close_filter = new ShellCloseFilter(&window, [this] { BeginClose(); },
                                      [this] { TrackNormalGeometry(); });
  window.installEventFilter(close_filter);
  TrackNormalGeometry();

  // Game focus still selects the pane used by shared navigation and shortcuts.
  // Each address bar remains attached to its own browser viewport.
  switch_active_pane = [&](int pane) {
    if (pane == 1 && secondary_viewport == nullptr) {
      pane = 0;
    }
    if (pane == active_pane) {
      return;
    }
    active_pane = pane;
    grancypher::SetShellWindowActivePane(window_id, pane);
    // 角标和图标跟着活动窗格的网页走，切窗格就叫轮询立刻补一轮。
    badge_watcher.KickNow();
    LogApp(std::string("活动窗格切换为 ") +
           (pane == 0 ? "主窗格" : "副窗格"));
  };

  address_bar->SetNavigateHandler([&](const std::string& url) {
    switch_active_pane(0);
    grancypher::NavigateTo(url);
  });
  secondary_address_bar->SetNavigateHandler([&](const std::string& url) {
    switch_active_pane(1);
    grancypher::NavigateTo(url);
  });

  callbacks.game_focus = [&](int pane) {
    close_ext_popup("点进游戏区");
    switch_active_pane(pane);
  };

  // 侧边栏入口统一走上面的 open_side_panel()：竖栏按钮、扩展图标左键、
  // 调试开关三条路都落在同一个函数里，行为不会分叉。


  // 调试：无鼠标环境下直接打开第一个带 default_popup 的扩展。
  // 走的是和真实点击同一条 open_ext_popup，不另开路径。
  if (qEnvironmentVariableIsSet("GRANCYPHER_OPEN_EXT_POPUP")) {
    // 12s 只是最早的可能时刻：目录→id 的缓存要等扩展记录器回填，扩展首装时自己
    // 开一次选项页就会晚于这里，那时 open_ext_popup 只打出「还没装载完成」，
    // popup 探针会误判成「打不开」。所以 id 没就绪就隔一秒重来，最多 12 次。
    auto open_first_popup = std::make_shared<std::function<void(int)>>();
    *open_first_popup = [&, open_first_popup](int attempt) {
      for (const std::string& folder : settings.extension_folders) {
        const QString folder_path = QString::fromStdString(folder);
        QFile manifest(folder_path + QStringLiteral("/manifest.json"));
        if (!manifest.open(QIODevice::ReadOnly)) {
          continue;
        }
        const QJsonDocument document =
            QJsonDocument::fromJson(manifest.readAll());
        manifest.close();
        if (!document.isObject()) {
          continue;
        }
        const QJsonObject object = document.object();
        const QJsonValue action = object.value(QStringLiteral("action"));
        if (!action.isObject()) {
          continue;
        }
        const QString popup =
            action.toObject().value(QStringLiteral("default_popup")).toString();
        if (popup.isEmpty()) {
          continue;
        }
        const QString name = object.value(QStringLiteral("name")).toString();
        if (extension_id_for(folder_path).isEmpty()) {
          LogApp("调试：扩展 " + name.toStdString() + " 的 id 还没回填，1 秒后重试");
          if (attempt < 12) {
            QTimer::singleShot(1000, &window, [open_first_popup, attempt] {
              (*open_first_popup)(attempt + 1);
            });
          }
          return;
        }
        LogApp("调试：打开扩展 popup " + name.toStdString());
        open_ext_popup(folder_path, name, popup,
                       address_bar->mapToGlobal(
                           QPoint(address_bar->width() - 60,
                                  address_bar->height())));
        // 调试：无鼠标环境下验证「点别处收起」。
        // GRANCYPHER_EXT_POPUP_DISMISS_TEST=1
        //
        // 两条路径分开验：合成 Qt 左键（走应用级过滤器）、主浏览器
        // SetFocus（点游戏区的等价信号，走 OnGotFocus）。
        if (qEnvironmentVariableIsSet("GRANCYPHER_EXT_POPUP_DISMISS_TEST")) {
          QTimer::singleShot(1500, &window, [this, folder_path, name, popup] {
            LogApp(std::string("调试：popup 状态=") +
                   (ext_popup->is_open() ? "开" : "关"));
            QMouseEvent press(
                QEvent::MouseButtonPress, QPointF(5, 5),
                QPointF(address_bar->mapToGlobal(QPoint(5, 5))),
                Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
            LogApp("调试：向地址栏合成一次左键按下");
            QApplication::sendEvent(address_bar, &press);
            LogApp(std::string("调试：合成点击后 popup=") +
                   (ext_popup->is_open() ? "开" : "关"));
            open_ext_popup(folder_path, name, popup,
                           address_bar->mapToGlobal(QPoint(
                               address_bar->width() - 60,
                               address_bar->height())));
            LogApp(std::string("调试：重新打开后 popup=") +
                   (ext_popup->is_open() ? "开" : "关"));
          });
          // 等辅助浏览器建好之后再模拟「点游戏区」。注意：非交互桌面
          // （GetForegroundWindow=0）上 SetFocus 不会触发 OnGotFocus，
          // 这条只能当接线检查，不能替代真实鼠标点一下。
          QTimer::singleShot(4000, &window, [&] {
            LogApp("调试：模拟游戏区获得焦点");
            if (auto browser = grancypher::CurrentBrowser()) {
              browser->GetHost()->SetFocus(false);
              browser->GetHost()->SetFocus(true);
            }
          });
          QTimer::singleShot(5500, &window, [&] {
            LogApp(std::string("调试：焦点模拟后 popup=") +
                   (ext_popup->is_open() ? "开" : "关"));
          });
        }
        return;
      }
      LogApp("调试：没有找到带 default_popup 的扩展");
    };
    QTimer::singleShot(12000, &window,
                       [open_first_popup] { (*open_first_popup)(0); });
  }

  // 调试：无鼠标环境下打开工具栏设置菜单（截图核对用）。
  if (qEnvironmentVariableIsSet("GRANCYPHER_ADDRESS_BAR_MENU")) {
    QTimer::singleShot(2500, address_bar,
                       [&] { address_bar->OpenOptionsMenu(); });
  }

  apply_address_bar_options = [&](const grancypher::AddressBarOptions& options) {
        address_bar->ApplyOptions(options);
        secondary_address_bar->ApplyOptions(options);
        shell_ui.address_bar_height = options.height;
        shell_ui.address_bar_navigation_visible = options.navigation_visible;
        shell_ui.address_bar_address_width = options.address_width;
        shell_ui.address_bar_address_visible = options.address_visible;
        save_shell_ui(shell_ui);
        LogApp(std::string("地址栏设置: 高度=") +
               std::to_string(options.height) + "，导航按钮=" +
               (options.navigation_visible ? "显示" : "隐藏") +
               "，地址框宽度=" + std::to_string(options.address_width) +
               "，地址框=" + (options.address_visible ? "显示" : "隐藏"));
      };
  address_bar->SetOptionsChangedHandler(apply_address_bar_options);
  secondary_address_bar->SetOptionsChangedHandler(apply_address_bar_options);

  // ---- 竖栏 ----
  //
  // 三段（书签 / 工具 / 导航）的上下顺序、各段高度比例、整条栏的宽度、
  // 靠左还是靠右，全部由 settings 决定，实现在 host/nav_rail.cc。
  // 这里只负责往段里塞按钮，以及把「拖动分隔条」的结果写回 settings.json。
  rail = new grancypher::NavRail(page);
  root->insertWidget(settings.sidebar_on_left ? 0 : root->count(), rail);

  // 竖栏按钮：纯图标，ElaIconButton 自己画 hover 底色和字体图标。
  // 图标统一换成 Fluent（nav_rail.cc 里做），尺寸按 SidebarWidth 缩放。
  // id 要跟 host/nav_rail.cc 的 SidebarItemCatalog 对上：ToolOrder /
  // NavigationOrder / HiddenTools 都靠它。

  // 内核还没起来时点了什么也不做（ShellNavigateHistory 直接返回 false）。
  // A12：导航作用于**活动窗格**，分屏时点哪边就刷哪边。
  // 后退/前进不能直接用内核的 GoBack/GoForward，原因见 cef_host.cc 里
  // ShellNavigateHistory 的说明。
  add_rail_button(grancypher::SidebarSection::kNavigation, "navigation:back",
                  ElaIconType::ArrowLeft, "后退", [this] {
                    grancypher::ShellNavigateHistory(window_id, -1);
                  });
  add_rail_button(grancypher::SidebarSection::kNavigation, "navigation:forward",
                  ElaIconType::ArrowRight, "前进", [this] {
                    grancypher::ShellNavigateHistory(window_id, 1);
                  });
  add_rail_button(grancypher::SidebarSection::kNavigation, "navigation:reload",
                  ElaIconType::ArrowRotateRight, "刷新", [this] {
                    // 刷新=向网络要新资源：30 秒内托管缓存不接命中，新响应
                    // 会覆盖旧条目。普通导航仍走缓存。
                    grancypher::BeginManagedCacheRefresh();
                    if (auto browser = grancypher::ShellWindowGameBrowser(window_id)) {
                      browser->ReloadIgnoreCache();
                    }
                  });
  add_rail_button(grancypher::SidebarSection::kNavigation, "navigation:home",
                  ElaIconType::House, "主页", [&] {
                    if (auto browser = grancypher::ShellWindowGameBrowser(window_id)) {
                      browser->GetMainFrame()->LoadURL(
                          settings.home_url.empty() ? kHomeUrl
                                                    : settings.home_url);
                    }
                  });

  // 速达（C9）：左键跳 QuickAccessUrl，右键把当前网址存成速达网址。
  // 存盘失败只记日志，和置顶按钮那一档一致——那是恢复起来不痛的事。
  ElaIconButton* quick_access_button = add_rail_button(
      grancypher::SidebarSection::kNavigation, "navigation:quick-access",
      ElaIconType::ArrowRightToLine, "速达（左键打开，右键设为当前网址）", [&] {
        if (settings.quick_access_url.empty()) {
          LogApp("速达键：还没有设置速达网址");
          return;
        }
        if (auto browser = grancypher::ShellWindowGameBrowser(window_id)) {
          browser->GetMainFrame()->LoadURL(settings.quick_access_url);
        }
      });
  if (quick_access_button != nullptr) {
    quick_access_button->setToolTip(QuickAccessTip(settings));
    quick_access_button->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(
        quick_access_button, &QWidget::customContextMenuRequested,
        quick_access_button, [this, quick_access_button](const QPoint&) {
          const std::string url = current_url ? current_url() : std::string();
          if (url.empty()) {
            LogApp("保存速达网址失败: 当前页面没有网址");
            return;
          }
          settings.quick_access_url = url;
          std::string save_error;
          if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                        &save_error)) {
            LogApp("保存速达网址失败: " + save_error);
          }
          LogApp("速达网址已保存：" + url);
          quick_access_button->setToolTip(QuickAccessTip(settings));
        });
  }

  // ---- 书签 ----
  //
  // 书签段的内容控件在下面 wire_bar 附近创建：它要复用书签栏的导航、
  // 右键菜单和「已改动」回调，那些 lambda 在后面才定义。

  // ---- 打开设置 ----
  //
  // 菜单项和竖栏齿轮按钮共用这一份。模态对话框，exec() 返回后统一处理落盘：
  // 设置界面的控件一改就写进内存里的 settings，这里负责写文件。
  // 快捷键的 QShortcut 要在设置改过之后重建。这里先占个位，
  // 真正的实现在后面（需要用到 CEF 相关的变量）。
  // 设置页里的「窗口置顶」和竖栏图钉改的是同一个字段，应用后要同步
  // 窗口 z-order 和按钮的按下态。
  // 书签栏形态（Integrated / Floating / Top / Bottom）切换后要重排。
  // A12 分屏：开/关、交换左右、关闭某一侧（false=左，true=右）。
  // 真正实现在 config 建好、主 browser 起来之后赋值——按钮先建出来，
  // 点的时候函数一定已经有值。
  // 设置窗口是非模态的：打开时仍然能操作主窗口。同一时间只开一个，
  // 再次点齿轮 / 菜单只是把它提到前面。
  // 带页面参数的重载：open_settings 是它不带参数的特例。
  // 拆出来是为了 GRANCYPHER_SETTINGS_PAGE 这个调试开关能直接跳页。
  // 打开扩展管理窗口。参数为目录时直接进那个扩展的详情页，空串回到卡片
  // 网格。实现在扩展按钮建好之后赋值（它要知道当前有哪些按钮）。
  // 重新扫一遍已装载扩展并重启角标轮询。扩展管理里装卸扩展后要调，
  // 否则新扩展没有角标、卸掉的还留在轮询列表里。实现在内核起来之后赋值。

  open_settings = [&] { open_settings_page(QString()); };

  open_settings_page = [&](const QString& page) {
    if (settings_dialog != nullptr) {
      if (!page.isEmpty()) {
        settings_dialog->ShowPage(page);
      }
      settings_dialog->show();
      settings_dialog->raise();
      settings_dialog->activateWindow();
      return;
    }

    // 「应用」和「确定」都走这里：先把内存里的设置 / 书签写盘，再刷新
    // 运行时。返回 false 时对话框保持打开，把错误显示在底部状态行。
    //
    // 书签改动只重排书签相关界面；设置改动才重建快捷键 / 侧栏 / 热键。
    // 取消路径不会进这个回调——对话框自己把 store 和当场生效的外观还原。
    auto apply_from_dialog = [&](bool settings_changed, bool bookmarks_changed,
                                 std::string* error) -> bool {
      if (bookmarks_changed) {
        // settings.json 里也留一份当前树，避免下次保存时用旧树覆盖。
        settings.bookmarks = store.bookmarks();
      }

      std::string save_error;
      bool ok = true;
      if (settings_changed &&
          !grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                    &save_error)) {
        ok = false;
        if (error != nullptr) {
          *error = save_error;
        }
      }
      if (bookmarks_changed &&
          !grancypher::SaveBookmarks(base::FilePath(bookmarks_path),
                                     store.bookmarks(), &save_error)) {
        ok = false;
        if (error != nullptr && error->empty()) {
          *error = save_error;
        }
      }
      if (!ok) {
        LogApp("保存设置失败: " + save_error);
        return false;
      }

      if (settings_changed) {
        LogApp("设置已保存");
        // 快捷键改过就要重建 QShortcut；页面内那套读的是实时值，不用动。
        if (rebuild_shortcuts) {
          rebuild_shortcuts();
        }
        // 侧栏的宽度 / 左右 / 分段顺序改过，重排一次。
        if (apply_sidebar) {
          apply_sidebar();
        }
        if (apply_always_on_top) {
          apply_always_on_top();
        }
        // 老板键改过要重新注册全局热键（旧的那条得先解绑，不然会被自己占着）。
        if (apply_boss_key) {
          apply_boss_key();
        }
        // 书签栏形态 / 显示模式 / 缩放 / 悬浮参数改过，重排一次。
        if (apply_bookmark_bar) {
          apply_bookmark_bar();
        }
        // 静音在开关回调里已经即时应用过；这里再补一次，覆盖配置还原这类
        // 没有经过开关回调的路径。
        grancypher::SetGameAudioMuted(settings.mute_game_windows);
        grancypher::SetScrollbarsHidden(settings.hide_page_scrollbars);
        grancypher::SetElementDraggingEnabled(
            settings.element_dragging_enabled);
        grancypher::SetContextMenusDisabled(settings.context_menus_disabled);
        if (grancypher::SetGameFitMode(settings.game_fit_mode)) {
          for (ShellWindow* instance : s_instances)
            instance->game_fit.OnFitModeChanged();
        }
        // 低占用模式要先落到应用属性上：下面两条（透明度、材质）读的就是它，
        // 地址栏动画和各窗口新挂的投影也一样。
        grancypher::SetLowUsageMode(settings.low_usage_mode);
        // 明暗 / 强调色 / 透明度不在控件回调里即时改，统一在「应用 / 确定」
        // 时落到所有窗口上；取消或直接关掉设置不会有任何外观变化。
        bool dark = settings.color_mode == grancypher::ColorMode::kDark;
        if (settings.color_mode == grancypher::ColorMode::kSystem) {
          dark = QGuiApplication::styleHints()->colorScheme() ==
                 Qt::ColorScheme::Dark;
        }
        ElaSkybound::setMode(dark ? ElaSkybound::Mode::Dusk
                                  : ElaSkybound::Mode::Dawn);
        grancypher::ui::ApplyAccentColor(
            QString::fromStdString(settings.accent_color));
        grancypher::ApplyWindowOpacity(&window, settings.window_opacity);
        // 缓存策略（开关、内存上限、预取、后台暂停）可以运行时生效，不必重启。
        grancypher::ConfigureManagedCache(managed_cache_config());
        // 材质模式/强度同步到所有外壳窗口（主窗口 + 当前打开的其他窗口）。
        grancypher::ApplyShellSurface(
            static_cast<int>(settings.surface_mode) + 1,
            settings.material_strength);
        // 卡片投影不归窗口表面管，按登记表把已经建好的卡片刷一遍。
        grancypher::ui::RefreshCardShadows();
        LogApp(settings.low_usage_mode
                   ? "低占用模式：启用（Skybound 表面、完全不透明、"
                     "无投影与显隐动画）"
                   : "低占用模式：关闭");
      } else if (bookmarks_changed && apply_bookmark_bar) {
        // 只改了书签：设置没变，但侧栏 / 书签栏 / 悬浮栏读的是 store，
        // 必须重排一次才能看到新书签。
        apply_bookmark_bar();
      }
      return true;
    };

    auto* dialog = new grancypher::SettingsDialog(
        &settings, &store, &profiles, profile_name, apply_from_dialog, &window);
    dialog->SetWelcomeHandler([this] {
      QTimer::singleShot(0, &window, [this] {
        const auto result = grancypher::ShowWelcomeWindow(&window, settings, profiles, profile_name, false);
        if (result == grancypher::WelcomeResult::kRestartRequired) qApp->quit();
      });
    });
    // 非模态窗口没有 exec() 的栈生命周期兜底，关掉就销毁。
    dialog->setAttribute(Qt::WA_DeleteOnClose, true);
    settings_dialog = dialog;
    if (!page.isEmpty()) {
      dialog->ShowPage(page);
    }
    QObject::connect(dialog, &QDialog::finished, &window, [&, dialog](int) {
      // 保存 / 运行时刷新都在按钮回调里完成了。取消时对话框已经把设置和
      // 当场生效的外观拉回「上次应用」的状态；这里只补一次内核静音，
      // 它是 browser 级状态，不经过 Qt 主题。
      grancypher::SetGameAudioMuted(settings.mute_game_windows);
      // 代理 / UA / 硬件加速 / 图形后端进的是内核命令行，CEF 没有运行时
      // 换代理的公开接口，只能重启。这里明确告诉用户，别让他以为没生效。
      // 提示按「累计应用过」判断：先应用再取消，改动仍然已经落盘。
      if (dialog->restart_required()) {
        // Let the settings close handler unwind before opening another window.
        QTimer::singleShot(0, &window, [this] {
          restart_prompt = grancypher::ShowRestartPrompt(
            &window, [this](QString* error) {
              LogApp("正在启动新实例（--restart）");
              const bool started = QProcess::startDetached(
                  qApp->applicationFilePath(),
                  {QString::fromUtf8("--profile"),
                   QString::fromStdString(profile_name),
                   QString::fromUtf8("--restart")});
              LogApp(started ? "新实例已启动" : "新实例启动失败");
              if (!started && error != nullptr) {
                *error =
                    QString::fromUtf8("无法启动新实例，请手动关闭后重新打开。");
              }
              return started;
            }, [](bool restarted) {
              if (restarted) {
                LogApp("用户选择立即重启，关闭当前进程");
                qApp->quit();
              } else {
                LogApp("用户选择稍后重启");
              }
            });
        });
      }
    });
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
  };

  // Restore the legacy accounts tool, including the original vector icon.
  open_profile_manager = [this](const std::string& id, const QString& action) {
    if (!profile_manager_dialog) {
      profile_manager_dialog = new grancypher::SettingsDialog(
          &settings, &store, &profiles, profile_name, {}, &window, true);
      profile_manager_dialog->setAttribute(Qt::WA_DeleteOnClose);
    }
    profile_manager_dialog->ShowProfileAction(id, action);
    profile_manager_dialog->show();
    profile_manager_dialog->raise();
    profile_manager_dialog->activateWindow();
  };
  auto* accounts_button = add_rail_button(
      grancypher::SidebarSection::kTools, "accounts", ElaIconType::AddressCard,
      "账户配置", [] {});
  QObject::connect(accounts_button, &QAbstractButton::clicked, accounts_button,
                   [this, accounts_button] {
    auto* menu = new QMenu(accounts_button);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    grancypher::ui::PolishPopupMenu(menu);
    const auto label = [this](const std::string& id) {
      return QString::fromStdString(profiles.DisplayName(id).value_or(id));
    };
    menu->addAction(QString::fromUtf8("当前账户：") + label(profile_name))->setEnabled(false);
    menu->addSeparator();
    for (const auto& id : profiles.ListInDisplayOrder()) {
      auto* submenu = menu->addMenu(label(id));
      QObject::connect(submenu->addAction(QString::fromUtf8("启动此配置")),
          &QAction::triggered, &window, [id] {
        QProcess::startDetached(QCoreApplication::applicationFilePath(),
            {QStringLiteral("--profile"), QString::fromStdString(id),
             QStringLiteral("--new-window")},
            QCoreApplication::applicationDirPath());
      });
      QObject::connect(submenu->addAction(QString::fromUtf8("更改用户配置名…")),
          &QAction::triggered, &window, [this, id] {
        open_profile_manager(id, QStringLiteral("rename"));
      });
      auto* remove = submenu->addAction(QString::fromUtf8("删除账户配置…"));
      remove->setEnabled(id != profile_name && id != grancypher::ProfileManager::kDefaultProfile &&
                         id != profiles.StartupProfileName() && !profiles.IsInUse(id));
      QObject::connect(remove, &QAction::triggered, &window, [this, id] {
        open_profile_manager(id, QStringLiteral("delete"));
      });
    }
    menu->addSeparator();
    QObject::connect(menu->addAction(QString::fromUtf8("用户配置管理…")),
        &QAction::triggered, &window, [this] {
      open_profile_manager(profile_name, QString());
    });
    QObject::connect(menu->addAction(QString::fromUtf8("新建账户配置…")),
        &QAction::triggered, &window, [this] {
      open_profile_manager(profile_name, QStringLiteral("create"));
    });
    menu->popup(rail->PopupAnchor(accounts_button, menu->sizeHint().width(),
                                  menu->sizeHint().height()));
  });
  if (qEnvironmentVariableIsSet("GRANCYPHER_OPEN_ACCOUNTS_MENU"))
    QTimer::singleShot(1800, accounts_button, &QAbstractButton::click);

  // 地址栏显隐开关。图标用 Globe——地址栏本身表达的就是「网址」这件事。
  address_bar_button = add_rail_button(
      grancypher::SidebarSection::kTools, "address-bar", ElaIconType::Globe,
      "地址栏", [&] {
        // 用 bar_visible() 而不是 isHidden()：隐藏动画播完窗口才真正 hide，
        // 动画途中 isHidden() 还是 false，连点两下会变成「再隐藏一次」。
        const bool visible = !address_bar->bar_visible();
        shell_ui.address_bar_visible = visible;
        address_bar->SetBarVisible(visible);
        secondary_address_bar->SetBarVisible(secondary_viewport && visible);
        save_shell_ui(shell_ui);
        LogApp(std::string("地址栏切换为: ") + (visible ? "显示" : "隐藏"));
      });
  address_bar_button->setToolTip(QString::fromUtf8("显示 / 隐藏地址栏"));
  // 调试：无鼠标环境下模拟点一下这个按钮（走的是同一条 clicked 信号）。
  if (qEnvironmentVariableIsSet("GRANCYPHER_TOGGLE_ADDRESS_BAR")) {
    QTimer::singleShot(2500, &window, [&] {
      LogApp("调试：模拟点击地址栏开关");
      address_bar_button->click();
    });
    // =twice 再点一次，用来核对「重新显示」的动画落点（透明度应回到当前
    // 窗口透明度而不是写死的 100%）。
    if (qEnvironmentVariable("GRANCYPHER_TOGGLE_ADDRESS_BAR") == "twice") {
      QTimer::singleShot(4500, &window, [&] {
        LogApp("调试：再次点击地址栏开关");
        address_bar_button->click();
      });
    }
  }

  
  // ---- 双视图（A12）----
  //
  // 旧版 SplitButton：左键切换分屏；右键弹「交换左右窗口 / 关闭左窗口 /
  // 关闭右窗口」（MainWindow.xaml.cs 的 SplitButton_OnRightTapped）。
  // 图标用 Fluent 的 Split，和旁边的 Globe / Sidebar 区分开。
  split_button = add_rail_button(
      grancypher::SidebarSection::kTools, "split", ElaIconType::Split,
      "双视图", [&] {
        if (toggle_split) {
          toggle_split();
        }
      });
  split_button->setToolTip(QString::fromUtf8("双视图（右键：交换 / 关闭）"));
  split_button->setContextMenuPolicy(Qt::CustomContextMenu);
  grancypher::ui::PolishPopupMenu(&split_menu);
  swap_action = split_menu.addAction(QString::fromUtf8("交换左右窗口"));
  close_left_action =
      split_menu.addAction(QString::fromUtf8("关闭左窗口"));
  close_right_action =
      split_menu.addAction(QString::fromUtf8("关闭右窗口"));
  QObject::connect(&split_menu, &QMenu::aboutToShow, &window, [&] {
    const bool open = secondary_viewport != nullptr;
    swap_action->setEnabled(open);
    close_left_action->setEnabled(open);
    close_right_action->setEnabled(open);
  });
  QObject::connect(swap_action, &QAction::triggered, &window, [&] {
    if (swap_split_panes) {
      swap_split_panes();
    }
  });
  QObject::connect(close_left_action, &QAction::triggered, &window, [&] {
    if (close_split_side) {
      close_split_side(/*right=*/false);
    }
  });
  QObject::connect(close_right_action, &QAction::triggered, &window, [&] {
    if (close_split_side) {
      close_split_side(/*right=*/true);
    }
  });
  QObject::connect(
      split_button, &QWidget::customContextMenuRequested, split_button,
      [&](const QPoint&) {
        split_menu.popup(
            rail->PopupAnchor(split_button, split_menu.sizeHint().width()));
      });

  // ---- 重新适配游戏画面（A10）----
  //
  // 旧版竖栏第 4 项。用户可以随时手动适配窗口，手动改过
  // 窗口、或者量错了的时候，需要有一个当场重量的入口。
  add_rail_button(grancypher::SidebarSection::kTools, "fit",
                  ElaIconType::Crop, "重新适配游戏画面", [this] {
                    game_fit.RequestFit();
                  });

  // ---- 新窗口 ----
  //
  // 同一配置再开一个完整窗口：共用内核、cookie、缓存和扩展（旧版的
  // 「在新窗口中打开」）。窗口本身由 WinMain 的窗口表管理。
  add_rail_button(grancypher::SidebarSection::kTools, "new-window",
                  ElaIconType::WindowRestore, "新窗口", [this] {
                    if (open_new_window) {
                      open_new_window();
                    }
                  });

  // ---- 窗口置顶 ----
  //
  // 原来在标题栏（ElaAppBarType::StayTopButtonHint）。它是游戏窗口的常用
  // 开关，和地址栏 / 双视图一样属于「随手点」的级别，所以挪进竖栏工具段。
  //
  // 不用 Qt::WindowStaysOnTopHint：改窗口标志会让 Qt 重建顶层 HWND，
  // CEF 的子窗口挂在旧句柄上会直接失效。SetWindowPos 只动 z-order。
  always_on_top_button = add_rail_button(
      grancypher::SidebarSection::kTools, "always-on-top",
      ElaIconType::Thumbtack, "窗口置顶", [] {});
  always_on_top_button->setToolTip(QString::fromUtf8("窗口置顶"));
  // Match the legacy pin contour in both states; selection carries the state.
  update_pin_state = [&] {
    always_on_top_button->setFluentGlyph(settings.window_always_on_top
        ? ElaFluentIcon::Glyph::kPin : ElaFluentIcon::Glyph::kUnpin);
    always_on_top_button->setGlyphRotation(0.0);
    always_on_top_button->setIsSelected(settings.window_always_on_top);
  };
  update_pin_state();
  set_always_on_top = [this](bool enabled) {
    settings.window_always_on_top = enabled;
    if (apply_always_on_top) {
      apply_always_on_top();
    }
    std::string save_error;
    if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                  &save_error)) {
      LogApp("保存置顶设置失败: " + save_error);
    }
    LogApp(std::string("窗口置顶: ") +
           (settings.window_always_on_top ? "开" : "关"));
  };
  QObject::connect(
      always_on_top_button, &QAbstractButton::clicked, always_on_top_button,
      [this] { set_always_on_top(!settings.window_always_on_top); });
  apply_always_on_top = [&] {
    const HWND hwnd = reinterpret_cast<HWND>(window.winId());
    const bool topmost = (::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
    if (topmost != settings.window_always_on_top)
      ::SetWindowPos(hwnd, settings.window_always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST,
                     0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE |
                                     SWP_NOOWNERZORDER);
    update_pin_state();
    grancypher::SetTarouPopupAlwaysOnTop(&window, settings.window_always_on_top);
    // 设置窗口开着时也一起跟着切（非模态，两个窗口可以同时操作）。
    if (settings_dialog != nullptr) {
      settings_dialog->SetAlwaysOnTop(settings.window_always_on_top);
    }
    if (profile_manager_dialog) profile_manager_dialog->SetAlwaysOnTop(settings.window_always_on_top);
    if (floating != nullptr) floating->SetAlwaysOnTop(settings.window_always_on_top);
  };

  // ---- 扩展按钮（F4）----
  //
  // 位置对齐旧版：扩展图标在**竖栏工具段**，不在地址栏
  // （旧版 `_toolButtons["extension:" + id]`，见 MainWindow.Tools.cs）。
  // 角标和动态图标都由 ExtensionBadgeWatcher 回填，见下面的轮询回调。
  //
  // id 先按目录名登记，扩展装载完成后再换成内核分配的真实 Id
  // （Settings 里 ToolOrder / HiddenTools 存的是旧版的 `extension:<Id>`）。
  // 装载期间按钮也要可见，所以不能等 Id 拿到再建。
  // 运行时装卸扩展时一边增删按钮，一边把装载结果里的 id 换成按钮 id。
  // 拆成两个具名 lambda，扩展管理窗口的回调直接复用，不另写一份。

  add_extension_button = [&](const QString& folder) {
    if (extension_buttons.contains(folder)) {
      return;
    }
    QString name;
    QString icon_path;
    QString version;
    QString popup_path;
    extension_tab_meta(folder, &name, &icon_path, &version, &popup_path);

    auto* button = new grancypher::ExtensionActionButton(
        rail->ButtonPixelSize(), rail->IconPixelSize());
    button->setProperty("grancypherExtensionButton", true);
    if (grancypher::IsTarouExtensionFolder(folder)) button->setAccessibleName(name);
    button->setToolTip(version.isEmpty()
                           ? name
                           : name + QStringLiteral("  ·  ") + version);
    const QIcon icon(icon_path);
    if (!icon_path.isEmpty() && !icon.isNull()) {
      button->SetActionIcon(icon.pixmap(rail->IconPixelSize(),
                                        rail->IconPixelSize()));
    } else {
      button->SetFallbackText(name.left(1));
    }

    const std::string tool_id =
        "extension:" + QDir(folder).dirName().toStdString();
    rail->AddPreparedButton(grancypher::SidebarSection::kTools, tool_id,
                            button, button->toolTip());
    extension_buttons.insert(folder, button);

    // 左键：有 popup 开 popup，没有就开侧栏（Chrome 里等于
    // `action.onClicked`，Tarou 靠它开侧边栏）。
    QObject::connect(
        button, &QAbstractButton::clicked, button,
        [&, folder, name, popup_path, button] {
          open_ext_popup(folder, name, popup_path,
                         button->mapToGlobal(
                             QPoint(button->width(), button->height())));
        });

    // 右键：扩展信息菜单（打开目录 / 去扩展管理），和旧版一致。
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(
        button, &QWidget::customContextMenuRequested, button,
        [&, folder, name, version, button](const QPoint& pos) {
          auto* menu = new QMenu(button);
          grancypher::ui::PolishPopupMenu(menu);
          QObject::connect(menu, &QMenu::aboutToHide, menu,
                           [menu] { menu->deleteLater(); });
          QAction* title = menu->addAction(name);
          title->setEnabled(false);
          if (!version.isEmpty()) {
            QAction* version_item =
                menu->addAction(QString::fromUtf8("版本 ") + version);
            version_item->setEnabled(false);
          }
          menu->addSeparator();
          QAction* open_folder =
              menu->addAction(QString::fromUtf8("打开扩展文件夹"));
          QObject::connect(open_folder, &QAction::triggered, menu,
                           [folder] {
                             QDesktopServices::openUrl(
                                 QUrl::fromLocalFile(folder));
                           });
          QAction* manage =
              menu->addAction(QString::fromUtf8("管理扩展程序…"));
          QObject::connect(manage, &QAction::triggered, menu,
                           [this, folder] {
                             if (open_extension_manager) {
                               open_extension_manager(folder);
                             }
                           });
          // 从扩展列表的「…」触发时，pos 是反算回来的局部点，
          // 两种入口都落在实际点击处，而不是竖栏按钮的空槽位。
          menu->popup(button->mapToGlobal(pos));
        });
  };

  remove_extension_button = [&](const QString& folder) {
    grancypher::ExtensionActionButton* button =
        extension_buttons.take(folder);
    if (button == nullptr) {
      return;
    }
    // 装载成功后按钮 id 已经换成内核 id，先按目录名试，不行再按缓存里的
    // 真实 id 摘。
    const std::string folder_id =
        "extension:" + QDir(folder).dirName().toStdString();
    if (!rail->RemoveButton(folder_id)) {
      const QString real_id = extension_ids.value(folder);
      if (!real_id.isEmpty()) {
        rail->RemoveButton("extension:" + real_id.toStdString());
      }
    }
  };

  // 启动时只建「启用」的扩展按钮：停用状态在 settings 里，重启后生效。
  for (const std::string& folder_value : settings.extension_folders) {
    const QString folder = QString::fromStdString(folder_value);
    if (extension_enabled(folder)) {
      add_extension_button(folder);
    }
  }

  // 把装载结果里的 id 回填进缓存，并把竖栏按钮 id 从「目录名」换成内核 id
  // （旧版 ToolOrder / HiddenTools 存的是 `extension:<Id>`）。
  // 启动批次和运行时安装都走这里。
  refresh_extension_ids = [&] {
    bool renamed = false;
    for (const grancypher::ExtensionLoadResult& result :
         extension_host.Snapshot()) {
      if (!result.ok || result.extension_id.empty()) {
        continue;
      }
      const QString folder = QString::fromStdString(result.folder);
      const QString id = QString::fromStdString(result.extension_id);
      if (extension_ids.value(folder) == id) {
        continue;
      }
      extension_ids.insert(folder, id);
      const std::string folder_id =
          "extension:" + QDir(folder).dirName().toStdString();
      const std::string real_id = "extension:" + result.extension_id;
      if (rail->SetButtonId(folder_id, real_id)) {
        for (auto& hidden : settings.hidden_tools)
          if (hidden == folder_id) hidden = real_id;
        renamed = true;
      }
      LogApp("扩展 id 已登记: " + result.folder + " → " + result.extension_id);
    }
    if (renamed) {
      rail->ApplySettings(settings);
      LogApp("扩展按钮 id 已对齐内核 id");
    }
  };

  // 扩展管理窗口（取代设置里的「扩展」页）。懒创建；关闭只是隐藏，
  // 再打开时 Reload 一次。
  open_extension_manager = [&](const QString& folder) {
    if (closing) return;
    if (window_id == 0) {
      pending_extension_manager = folder;
      return;
    }
    if (extension_manager == nullptr) {
      grancypher::ExtensionManagerCallbacks callbacks;
      // 内核分配的 id 是异步来的：每次窗口刷新时顺手回填一次。
      callbacks.extension_id = [&](const QString& target) {
        refresh_extension_ids();
        return extension_ids.value(target);
      };
      callbacks.pin_changed = [&](const QString& id, bool pinned) {
        if (!extension_ids.values().contains(id)) return;
        const std::string tool_id = "extension:" + id.toStdString();
        auto& hidden = settings.hidden_tools;
        hidden.erase(std::remove(hidden.begin(), hidden.end(), tool_id), hidden.end());
        if (!pinned) hidden.push_back(tool_id);
        rail->ApplySettings(settings);
        std::string error;
        if (!grancypher::SaveSettings(base::FilePath(settings_path), settings, &error))
          LogApp("保存扩展固定状态失败: " + error);
      };
      callbacks.save_settings = [&](QString* error) {
        std::string save_error;
        if (grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                     &save_error)) {
          return true;
        }
        if (error != nullptr) {
          *error = QString::fromStdString(save_error);
        }
        return false;
      };
      callbacks.reload_unpacked = [this](const QString& id) {
        refresh_extension_ids();
        const QString folder = extension_ids.key(id);
        if (folder.isEmpty() || !QFileInfo(QDir(folder).filePath("manifest.json")).isFile()) return;
        for (ShellWindow* instance : s_instances) {
          for (auto* view : {instance->ext_popup, instance->ext_side}) {
            if (view && QUrl(view->url()).host() == id) view->CloseView();
          }
          if (grancypher::IsTarouExtensionFolder(folder))
            grancypher::CloseTarouPopup(&instance->window);
        }
        extension_host.ReloadUnpackedAsync(extension_debug_port, folder.toStdString());
      };
      callbacks.install = [&](const QString& target, QString* error) {
        if (extension_debug_port <= 0) {
          if (error != nullptr) {
            *error = QString::fromUtf8("内核没有开启调试端点，无法装载扩展。");
          }
          return false;
        }
        add_extension_button(target);
        extension_host.InstallAsync(extension_debug_port,
                                    target.toStdString());
        // 装载在工作线程上：给内核一点时间再回填 id、重建角标轮询。
        QTimer::singleShot(2500, &window, [&] {
          refresh_extension_ids();
          if (restart_badge_watcher) {
            restart_badge_watcher();
          }
          if (extension_manager != nullptr) {
            extension_manager->Reload();
          }
        });
        return true;
      };
      callbacks.remove = [&](const QString& target) {
        const QString id = extension_ids.take(target);
        if (!id.isEmpty() && extension_debug_port > 0) {
          extension_host.UninstallAsync(extension_debug_port,
                                        id.toStdString());
        }
        remove_extension_button(target);
        if (restart_badge_watcher) {
          restart_badge_watcher();
        }
      };
      extension_manager = new grancypher::ExtensionManagerWindow(
          &settings, callbacks, &window);
    }
    extension_manager->Reload();
    if (!folder.isEmpty()) {
      extension_manager->ShowExtension(folder);
    }
    extension_manager->ShowWhenReady();
  };

  if (qEnvironmentVariableIsSet("GRANCYPHER_TOGGLE_SIDE_PANEL")) {
    QTimer::singleShot(7000, &window, [&] {
      LogApp("调试：模拟点击侧边栏开关");
      open_side_panel(QString());
    });
    // 值给 "2" 时再点一次：验证「关掉之后窗口能缩回去、布局里没留空条」。
    if (qgetenv("GRANCYPHER_TOGGLE_SIDE_PANEL") == "2") {
      QTimer::singleShot(13000, &window, [&] {
        LogApp("调试：再次点击侧边栏开关（应收起并缩窗口）");
        open_side_panel(QString());
      });
    }
  }
  // 调试：把主窗口拉到前台。侧栏/主页面没有自己的顶层窗口，自动化里
  // SetCursorPos 的悬停要先让窗口真的拿到激活，否则内核收不到鼠标移动。
  if (qEnvironmentVariableIsSet("GRANCYPHER_FOCUS_MAIN")) {
    const int delay = qgetenv("GRANCYPHER_FOCUS_MAIN").toInt();
    QTimer::singleShot(delay, &window, [&] {
      LogApp("调试：主窗口拉到前台");
      window.raise();
      window.activateWindow();
    });
  }
  // 调试：多扩展侧栏 tab。先打开侧栏，再走真实 click 路径点第二个 tab，
  // 核对页面 URL 和按下态都跟着换（无鼠标环境用 QToolButton::click）。
  if (qEnvironmentVariableIsSet("GRANCYPHER_SIDE_PANEL_TABS_TEST")) {
    QTimer::singleShot(9000, &window, [&] {
      open_side_panel(QString());
      QTimer::singleShot(2000, &window, [&] {
        QWidget* tab_host = ext_side->findChild<QWidget*>(QStringLiteral("ExtensionPanelTabs"));
        const QList<QToolButton*> tabs = tab_host ? tab_host->findChildren<QToolButton*>()
                                                : QList<QToolButton*>();
        LogApp("调试：侧栏 tab 按钮 " +
               std::to_string(tabs.size()) + " 个");
        if (tabs.size() < 2) {
          return;
        }
        LogApp("调试：点击第二个侧栏 tab");
        tabs[1]->click();
        QTimer::singleShot(2500, &window, [&] {
          const QPoint local = extension_sidebar_handle->rect().center();
          const QPoint global = extension_sidebar_handle->mapToGlobal(local);
          const int width = ext_side->width();
          const auto pane_widths = split->sizes();
          QMouseEvent press(QEvent::MouseButtonPress, local, global,
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
          QCoreApplication::sendEvent(extension_sidebar_handle, &press);
          const auto move_handle = [&](int offset) {
            const QPoint position = global + QPoint(offset, 0);
            QMouseEvent move(QEvent::MouseMove,
                             extension_sidebar_handle->mapFromGlobal(position),
                             position, Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(extension_sidebar_handle, &move);
          };
          move_handle(-64);
          const int widened_width = ext_side->width();
          const auto widened_panes = split->sizes();
          move_handle(0);
          LogApp("调试：侧栏拖动宽度 " + std::to_string(width) + " → " +
                 std::to_string(widened_width) + " → " + std::to_string(ext_side->width()) +
                 "，游戏区 " + std::to_string(pane_widths.value(0)) + " → " +
                 std::to_string(widened_panes.value(0)) + " → " +
                 std::to_string(split->sizes().value(0)));
          const bool widened = widened_width == width + 64 && widened_panes == pane_widths;
          LogApp(extension_sidebar_handle->isVisible() && widened &&
                         ext_side->width() == width && split->sizes() == pane_widths
                     ? "扩展侧边栏拖动自检 PASS" : "扩展侧边栏拖动自检 FAIL");
          LogApp("调试：切换后侧栏 URL = " + ext_side->url().toStdString());
        });
      });
    });
  }

  // 扩展管理：和 Chrome 一样放在工具段，紧挨着设置。
  extensions_button = add_rail_button(
      grancypher::SidebarSection::kTools, "extensions",
      ElaIconType::PuzzlePiece, "扩展管理", [] {});
  extensions_button->setToolTip(QString::fromUtf8("扩展程序"));
  QObject::connect(extensions_button, &QAbstractButton::clicked,
                   extensions_button, [&] {
    std::vector<grancypher::ExtensionMenuEntry> entries;
    for (const auto& folder_value : settings.extension_folders) {
      const QString folder = QString::fromStdString(folder_value);
      if (!extension_buttons.value(folder, nullptr)) continue;
      grancypher::ExtensionMenuEntry entry;
      entry.folder = folder;
      extension_tab_meta(folder, &entry.name, &entry.icon_path, &entry.version,
                         &entry.popup_path);
      entry.id = QString::fromStdString(
          "extension:" +
          extension_ids.value(folder, QDir(folder).dirName()).toStdString());
      entry.pinned =
          std::find(settings.hidden_tools.begin(), settings.hidden_tools.end(),
                    entry.id.toStdString()) == settings.hidden_tools.end();
      entry.enabled = extension_enabled(folder);
      entries.push_back(std::move(entry));
    }
    grancypher::ExtensionMenuCallbacks callbacks;
    callbacks.launch = [&](const grancypher::ExtensionMenuEntry& entry) {
      const QPoint anchor =
          rail->PopupAnchor(extensions_button,
                            grancypher::ExtensionCollectionMenu::kWidth);
      open_ext_popup(entry.folder, entry.name, entry.popup_path, anchor);
    };
    callbacks.pin_changed = [&](const grancypher::ExtensionMenuEntry& entry,
                                bool pinned) {
      const std::string id = entry.id.toStdString();
      auto& hidden = settings.hidden_tools;
      hidden.erase(std::remove(hidden.begin(), hidden.end(), id), hidden.end());
      if (!pinned) hidden.push_back(id);
      rail->ApplySettings(settings);
      std::string error;
      if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                    &error))
        LogApp("保存扩展固定状态失败: " + error);
    };
    callbacks.open_folder = [](const grancypher::ExtensionMenuEntry& entry) {
      QDesktopServices::openUrl(QUrl::fromLocalFile(entry.folder));
    };
    callbacks.manage_extension = [&](const grancypher::ExtensionMenuEntry& entry) {
      open_extension_manager(entry.folder);
    };
    callbacks.manage = [&] { open_extension_manager(QString()); };
    callbacks.relayout = [&](QWidget* popup, int width, int height) {
      popup->move(rail->PopupAnchor(extensions_button, width, height));
    };
    auto* popup = new grancypher::ExtensionCollectionMenu(
        std::move(entries), std::move(callbacks), extensions_button);
    popup->adjustSize();
    popup->move(rail->PopupAnchor(extensions_button, popup->width(),
                                  popup->height()));
    popup->show();
    popup->raise();
  });

  if (qEnvironmentVariableIsSet("GRANCYPHER_OPEN_EXTENSIONS_MENU"))
    QTimer::singleShot(1800, extensions_button, &QAbstractButton::click);

  // 设置放竖栏而不是只藏菜单里：这是每天要用的入口，藏两层菜单太深。
  settings_button = add_rail_button(grancypher::SidebarSection::kTools,
                                          "settings", ElaIconType::Gear, "设置",
                                          [] {});
  QObject::connect(settings_button, &QAbstractButton::clicked, settings_button,
                   open_settings);

  // 菜单 = 旧版的「更多」：固定最后、不参与排序、不能被隐藏。
  menu_button = add_rail_button(grancypher::SidebarSection::kTools,
                                      "menu", ElaIconType::Bars, "菜单", [] {},
                                      /*pinned_last=*/true);

  // ---- 侧栏重排 ----
  //
  // 自动裁切要跟着游戏画布走，GBF 的 Small 档画布只有 ~320 CSS px。
  // 下限取「侧栏 + 一点游戏画面」，再小游戏区就开始被挤。

  apply_sidebar = [&] {
    if (rail_bookmarks) {
      rail_bookmarks->ApplyIconSettings(settings);
      rail_bookmarks->setVisible(
          settings.bookmark_bar_mode == grancypher::BookmarkBarMode::kIntegrated &&
          rail_bookmarks->HasContent());
    }
    rail->ApplySettings(settings);
    window.SetSidebarResizeEdge(settings.sidebar_on_left ? -1 : 1);
    split->SetSidebarOnLeft(settings.sidebar_on_left);
    // 左右切换：QBoxLayout 里换一下插入位置就行，不用重建控件。
    //
    // 竖栏挂在横向根布局上，贯通整页高度；书签栏/游戏区那一列独立排在
    // 它旁边，所以交汇处永远是竖栏，扩展侧边栏只影响中间那一列。
    root->removeWidget(rail);
    root->insertWidget(settings.sidebar_on_left ? 0 : root->count(), rail);
    if (ext_side->is_open() && is_tarou_panel(ext_side->url()))
      place_extension_sidebar(true);
    window.setMinimumWidth(settings.sidebar_width + kMinGameWidth + 2);
  };

  // 拖完分隔条立刻落盘：这是用户的布局偏好，不该等下次退出才存。
  rail->SetWeightsChangedCallback(
      [&](const std::map<grancypher::SidebarSection, double>& weights) {
        settings.sidebar_section_weights = weights;
        std::string save_error;
        if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                      &save_error)) {
          LogApp("保存侧栏分段失败: " + save_error);
        }
      });

  // 拖动图标排序同样立刻落盘：顺序和「图标管理」窗口的上下箭头改的是
  // 同一份 ToolOrder / NavigationOrder，两处必须只有一个真源。
  rail->SetOrderChangedCallback(
      [&](grancypher::SidebarSection section,
          const std::vector<std::string>& visible, const std::string& source,
          const std::string& target, bool after) {
        std::vector<std::string>& order =
            section == grancypher::SidebarSection::kNavigation
                ? settings.navigation_order
                : settings.tool_order;
        // settings 里可能还有旧版才认识的 id（accounts / split / …）：
        // 在原始列表上做同样的移动，不拿竖栏顺序整个覆盖。
        for (const auto& id : visible) {
          if (std::find(order.begin(), order.end(), id) == order.end()) {
            order.push_back(id);
          }
        }
        auto source_it = std::find(order.begin(), order.end(), source);
        auto target_it = std::find(order.begin(), order.end(), target);
        if (source_it != order.end() && target_it != order.end()) {
          const int target_index =
              static_cast<int>(target_it - order.begin());
          const bool source_before = source_it < target_it;
          order.erase(source_it);
          int insert_at = target_index - (source_before ? 1 : 0) + (after ? 1 : 0);
          insert_at =
              std::clamp(insert_at, 0, static_cast<int>(order.size()));
          order.insert(order.begin() + insert_at, source);
        }
        std::string save_error;
        if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                      &save_error)) {
          LogApp("保存侧栏顺序失败: " + save_error);
        }
      });

  apply_sidebar();

  // 图标管理独立维护草稿，点击保存后写盘并重排竖栏。
  open_icon_manager = [&] {
    if (icon_manager == nullptr) {
      grancypher::IconManagerCallbacks callbacks;
      callbacks.save_settings = [&](QString* error) {
        std::string save_error;
        if (grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                     &save_error)) {
          return true;
        }
        if (error != nullptr) {
          *error = QString::fromStdString(save_error);
        }
        return false;
      };
      callbacks.apply = [&] {
        apply_sidebar();
        // 「书签区」的显隐和顺序对贴边栏、悬浮栏同样生效。
        if (apply_bookmark_bar) {
          apply_bookmark_bar();
        }
      };
      icon_manager = new grancypher::IconManagerWindow(&settings, callbacks,
                                                       &window);
    }
    icon_manager->Reload();
    icon_manager->show();
    icon_manager->raise();
    icon_manager->activateWindow();
  };

  if (qEnvironmentVariableIsSet("GRANCYPHER_OPEN_ICON_MANAGER")) {
    QTimer::singleShot(1200, &window, [&] { open_icon_manager(); });
  }

  // ---- 书签栏（Top / Bottom / Floating）----
  //
  // 三种形态共用同一份数据和同一套回调，区别只在「挂在哪」：
  //   Top / Bottom → 中央控件上下两条 BookmarkBar
  //   Floating     → 一个独立的无边框置顶小窗
  //   Integrated   → 两条都隐藏，书签图标铺进竖栏书签段
  //
  // 书签一旦被改（拖动排序、编辑、隐藏、删除）就要**立刻落盘**并让所有
  // 书签界面重建——这些操作是用户的显式意图，不该等退出程序才保存。
  navigate = [this](const std::string& url) {
    if (auto browser = grancypher::ShellWindowGameBrowser(window_id)) {
      browser->GetMainFrame()->LoadURL(url);
    }
  };

  current_url = [this]() -> std::string {
    auto browser = grancypher::ShellWindowGameBrowser(window_id);
    if (browser == nullptr) {
      return std::string();
    }
    return browser->GetMainFrame()->GetURL().ToString();
  };

  // 「收藏当前页面」。快捷键 Ctrl+D 走的是同一段逻辑，所以抽成一个 lambda。
  // 只弹轻量对话框（名称 / 网址 / 文件夹），保存后立刻落盘——不再为了存
  // 一条书签把整扇书签管理器打开。
  add_current_bookmark = [&] {
    auto browser = grancypher::ShellWindowGameBrowser(window_id);
    if (browser == nullptr) {
      return;
    }
    const std::string url = browser->GetMainFrame()->GetURL().ToString();
    if (url.empty()) {
      return;
    }
    // 名称默认优先用站点 host；只有 host 为空（about:、扩展页）才退回
    // 网址。CefFrame 没有标题接口，GetName() 是 frame name，不是标题。
    const QString host = QUrl(QString::fromStdString(url)).host();
    std::string created_id;
    if (!grancypher::ShowAddBookmarkDialog(
            &window, &store, host.isEmpty() ? url : host.toStdString(), url,
            &created_id)) {
      return;
    }
    // 与管理器 / 侧栏共用同一条落盘路径：写文件、刷新界面、同步
    // settings.json 里的书签备份。
    if (on_bookmarks_changed) {
      on_bookmarks_changed();
    }
    LogApp("已保存书签: " + url + " id=" + created_id);
  };

  // 悬浮面板。只有切到 Floating 时才创建，切走只隐藏不销毁——
  // 反复切换不该反复重建窗口（每次重建都要重新拉一遍远程图标）。

  on_bookmarks_changed = [&] {
    std::string save_error;
    if (!grancypher::SaveBookmarks(base::FilePath(bookmarks_path),
                                   store.bookmarks(), &save_error)) {
      LogApp("保存书签失败: " + save_error);
    } else {
      // settings.json 里的那份备份必须跟上，否则 bookmarks.json 损坏时
      // 回退读到的是上一次在设置页保存时的旧树。
      settings.bookmarks = store.bookmarks();
    }
    if (apply_bookmark_bar) {
      apply_bookmark_bar();
    }
  };

  // 书签管理器（C8）。懒创建；关闭只是隐藏，再打开时 Reload 一次即可。
  open_bookmark_manager = [&](const std::string& select_id) {
    if (bookmark_manager == nullptr) {
      bookmark_manager = new grancypher::BookmarkManagerWindow(
          &window, &store, &settings, &icon_cache);
      bookmark_manager->SetChangedCallback(on_bookmarks_changed);
      // A5：管理器跟着主窗口的透明度走（旧版 RefreshAppearance 也刷这扇窗）。
      grancypher::TrackWindowOpacity(bookmark_manager);
      grancypher::ApplyWindowOpacity(bookmark_manager, settings.window_opacity);
    }
    bookmark_manager->Reload();
    if (!select_id.empty()) {
      bookmark_manager->SelectBookmark(select_id);
    }
    bookmark_manager->show();
    bookmark_manager->raise();
    bookmark_manager->activateWindow();
  };
  // 旧版右键「编辑书签」就是打开管理器并选中该条。
  grancypher::SetBookmarkEditHandler(
      [&](const std::string& id) { open_bookmark_manager(id); });
  grancypher::SetBookmarkManagerHandler(
      [&] { open_bookmark_manager(std::string()); });
  grancypher::SetBookmarkAddHandler(add_current_bookmark);

  // ---- 侧栏书签段 ----
  //
  // 只有 Integrated 形态才显示这一段：书签图标直接铺在书签段，点一下导航；
  // 段高装不下时把剩余条目录进星标菜单。Top / Bottom / Floating 已经有
  // 自己的书签入口，整段隐藏（不是只留一颗星标），否则同一批书签会出现
  // 两次，而且侧栏会多出一段格格不入的「空书签区」。
  rail_bookmarks = new grancypher::SidebarBookmarks(rail);
  rail_bookmarks->ApplyIconSettings(settings);
  rail_bookmarks->SetStore(&store);
  rail_bookmarks->SetIconCache(&icon_cache);
  rail_bookmarks->SetNavigateCallback(navigate);
  rail_bookmarks->SetCurrentUrlCallback(current_url);
  rail_bookmarks->SetChangedCallback(on_bookmarks_changed);
  rail_bookmarks->SetAddCallback(add_current_bookmark);
  rail_bookmarks->SetPopupAnchor(
      [&](const QRect& rect, int menu_width, int menu_height) {
        return rail->PopupAnchorForRect(rect, menu_width, menu_height);
      });
  rail->SetSectionContent(grancypher::SidebarSection::kBookmarks,
                          rail_bookmarks);
  // 调试：无鼠标环境下直接打开书签管理器（截图核对用）。
  if (qEnvironmentVariableIsSet("GRANCYPHER_OPEN_BOOKMARK_MANAGER")) {
    LogApp("调试：1.2s 后打开书签管理器");
    QTimer::singleShot(1200, &window, [&] {
      LogApp("调试：定时器触发，开始创建书签管理器");
      open_bookmark_manager(std::string());
      LogApp("调试：书签管理器已 show");
    });
    QTimer::singleShot(2600, &window, [&] {
      if (bookmark_manager == nullptr) {
        LogApp("调试：管理器为空");
        return;
      }
      LogApp("调试：状态 visible=" +
             std::to_string(bookmark_manager->isVisible() ? 1 : 0) +
             " hidden=" + std::to_string(bookmark_manager->isHidden() ? 1 : 0) +
             " winId=" + std::to_string(static_cast<long long>(
                 bookmark_manager->winId())) +
             " pos=" + std::to_string(bookmark_manager->x()) + "," +
             std::to_string(bookmark_manager->y()) + " size=" +
             std::to_string(bookmark_manager->width()) + "x" +
             std::to_string(bookmark_manager->height()));
      // 沙箱里合成鼠标消息进不了非激活窗口，选中/草稿/拖动只能从应用内驱动。
      if (qEnvironmentVariableIsSet("GRANCYPHER_BM_SELFTEST")) {
        bookmark_manager->RunSelfTest();
      }
      // 窗口始终保持左右排；最小尺寸 820×600（书签管理器构造函数里定的布局下限），
      // 缩到 520 会被顶回最小宽度，高度 760 没被最小值挡住所以原样。
      // 放到独立的 6s 定时器里：探针要先量默认尺寸，再等这次缩窗。
      if (qEnvironmentVariableIsSet("GRANCYPHER_BM_NARROW")) {
        QTimer::singleShot(3400, bookmark_manager, [bm = bookmark_manager] {
          if (bm == nullptr) {
            return;
          }
          bm->resize(520, 760);
          LogApp("调试：管理器缩到最小 size=" + std::to_string(bm->width()) +
                 "x" + std::to_string(bm->height()));
        });
      }
      // 自定义文字图标是模态对话框，截图核对版式用。
      if (qEnvironmentVariableIsSet("GRANCYPHER_BM_TEXTICON")) {
        LogApp("调试：打开自定义文字图标对话框");
        bookmark_manager->OpenTextIconEditor();
        LogApp("调试：自定义文字图标对话框已关闭");
      }
    });
  }

  // 调试：无鼠标环境下打开「收藏当前页面」对话框（截图核对版式用）。
  // 模态 exec 会停在对话框里，外部截图后关掉窗口即可正常退出。
  if (qEnvironmentVariableIsSet("GRANCYPHER_OPEN_ADD_BOOKMARK")) {
    QTimer::singleShot(1500, &window, [&] {
      LogApp("调试：打开收藏当前页面对话框");
      add_current_bookmark();
      LogApp("调试：收藏当前页面对话框已关闭");
    });
  }

  wire_bar = [&](grancypher::BookmarkBar* bar, bool popup_below) {
    bar->SetStore(&store);
    bar->SetIconCache(&icon_cache);
    bar->SetNavigateCallback(navigate);
    bar->SetAddCallback(add_current_bookmark);
    bar->SetCurrentUrlCallback(current_url);
    bar->SetChangedCallback(on_bookmarks_changed);
    // 星标 = 完整书签菜单（收藏入口 + 全部书签 + 管理书签…）。
    // 之前这里没接回调，点星标毫无反应。
    bar->SetMenuCallback(
        [&, bar, popup_below](const QRect& anchor) {
          grancypher::ShowBookmarkOverflowMenu(
              bar,
              [bar, anchor, popup_below](const QSize& size) {
                // anchor 已经是屏幕坐标，只有栏自身的原点需要换算。
                // 别把 anchor.left() 再塞进 mapToGlobal：那会把栏的
                // 窗口偏移叠加两次，菜单横向弹出去一大截。
                QPoint point = bar->mapToGlobal(QPoint(0, 0));
                point.setX(anchor.left());
                point.setY(point.y() + (popup_below ? bar->height() : 0));
                if (!popup_below) {
                  point.ry() -= size.height();
                }
                return point;
              },
              &store, 0, navigate);
        });
  };
  // 顶部栏的菜单往下弹、底部栏往上弹，别弹出窗口外面。
  top_bar->SetPopupBelow(true);
  bottom_bar->SetPopupBelow(false);
  wire_bar(top_bar, true);
  wire_bar(bottom_bar, false);

  apply_bookmark_bar = [&] {
    const grancypher::BookmarkBarMode mode = settings.bookmark_bar_mode;
    const bool top = mode == grancypher::BookmarkBarMode::kTop;
    const bool bottom = mode == grancypher::BookmarkBarMode::kBottom;
    const bool floating_mode = mode == grancypher::BookmarkBarMode::kFloating;

    for (grancypher::BookmarkBar* bar : {top_bar, bottom_bar}) {
      bar->SetScale(settings.bookmark_bar_scale);
      bar->SetDisplay(settings.bookmark_embedded_display);
      bar->SetMaxRows(settings.bookmark_embedded_max_rows);
      bar->SetDragReorderEnabled(settings.bookmark_drag_reorder_enabled);
      bar->ApplyIconSettings(settings);
      bar->Reload();
    }
    top_bar->setVisible(top);
    bottom_bar->setVisible(bottom);

    const bool integrated =
        mode == grancypher::BookmarkBarMode::kIntegrated;
    rail_bookmarks->SetShowItems(integrated);
    rail_bookmarks->SetDragReorderEnabled(settings.bookmark_drag_reorder_enabled);
    rail_bookmarks->Reload();
    // 非聚合模式整段消失：书签栏 / 悬浮栏已经显示同一批书签，侧栏再留
    // 一颗星标（或一条空段）只会让人以为布局错了。
    rail_bookmarks->setVisible(integrated && rail_bookmarks->HasContent());
    rail->RefreshSections();
    LogApp(std::string("书签段: ") +
           (integrated ? "显示（聚合模式）" : "隐藏（书签栏有自己的入口）"));

    if (floating_mode) {
      // Create the tool window once the native owner has its final startup frame.
      if (!window.isVisible() && floating == nullptr) return;
      if (floating == nullptr) {
        floating = new grancypher::FloatingBookmarks(&window);
        floating->SetStore(&store);
        floating->SetIconCache(&icon_cache);
        floating->SetSettings(&settings);
        floating->SetNavigateCallback(navigate);
        floating->SetAddCallback(add_current_bookmark);
        floating->SetCurrentUrlCallback(current_url);
        floating->SetChangedCallback(on_bookmarks_changed);
        floating->SetSettingsChangedCallback([&] {
          std::string save_error;
          if (!grancypher::SaveSettings(base::FilePath(settings_path),
                                        settings, &save_error)) {
            LogApp("保存悬浮书签栏位置失败: " + save_error);
          }
        });
        floating_follower = std::make_unique<WindowFollower>(
            &window, [&] {
              if (floating != nullptr && floating->isVisible()) {
                floating->Reposition();
              }
            }, [&] { if (floating) floating->FollowOwnerNative(); });
        // A5：悬浮书签栏也跟着主窗口透明度（旧版同样刷这扇窗）。
        grancypher::TrackWindowOpacity(floating);
        grancypher::ApplyWindowOpacity(floating, settings.window_opacity);
      }
      floating->Reload();
      if (!floating->isVisible()) floating->show();
      floating->SetAlwaysOnTop(settings.window_always_on_top);
    } else if (floating != nullptr) {
      floating->hide();
      window.setProperty("GrancypherBookmarkDockSpan", QRect());
    }
    grancypher::RefreshTarouPopupDocking(&window);
  };
  apply_bookmark_bar();
  LogApp(std::string("书签栏形态已应用，模式 = ") +
         std::to_string(static_cast<int>(settings.bookmark_bar_mode)));

  window.addCentralWidget(page);
  // 容器栈的第 0 项是 Ela 自己的导航中心页，addCentralWidget 只追加不切换，
  // 不显式选一下的话显示的是那张空页面。
  window.setCurrentStackIndex(1);

  // 在创建浏览器前监听游戏宽度，为侧栏保留尺寸信息。
  game_fit.Attach(&window, viewport, split);
  window.SetWindowDragHandlers([this] { game_fit.OnWindowDragStarted(); },
      [this](bool width_changed) { game_fit.OnWindowDragFinished(width_changed); });
  ext_side->SetBeforeRevealHandler([&] {
    body->activate();
    const bool tarou = is_tarou_panel(ext_side->url());
    const bool left = tarou &&
        settings.tarou_sidebar_side == grancypher::TarouSidebarSide::kLeft;
    const QRect before(window.pos(), window.size());
    auto pane_widths = split->sizes();
    const int fixed_width = split->width() -
        std::accumulate(pane_widths.cbegin(), pane_widths.cend(), 0);
    int games_width = fixed_width;
    for (int i = 0; i < split->count(); ++i) {
      if (!tarou) {
        pane_widths[i] = std::max(pane_widths[i],
                                 game_fit.RequiredPaneWidthDip(split->widget(i)));
      }
      games_width += pane_widths[i];
    }
    const int needed = before.width() - split->width() + games_width +
                       ext_side->width() + extension_sidebar_handle->width();
    if (!window.isMinimized() && !window.isMaximized() && !window.isFullScreen()) {
      window.resize(needed, before.height());
      int x = left ? before.right() + 1 - window.width() : before.x();
      if (const QScreen* screen = window.screen()) {
        const QRect work = screen->availableGeometry();
        x = std::clamp(x, work.left(), std::max(work.left(),
                                               work.right() + 1 - window.width()));
      }
      window.move(x, before.y());
      record_sidebar_frame_change(before);
    }
    extension_sidebar_handle->show();
    ext_side->show();
    body->activate();
    split->setSizes(pane_widths);
    LogApp("侧边栏预留游戏宽度 " + std::to_string(games_width) +
           "，窗口目标宽度 " + std::to_string(needed));
  });

  ext_side->SetClosedHandler([&] {
    extension_sidebar_handle->hide();
    const bool expanded = sidebar_before_expand.isValid();
    const QRect restore = without_extension_sidebar(QRect(window.pos(), window.size()));
    sidebar_before_expand = {};
    sidebar_after_expand = {};
    if (!closing && expanded && !window.isMinimized() &&
        !window.isMaximized() && !window.isFullScreen()) {
      body->activate();
      window.resize(restore.size());
      if (window.pos() != restore.topLeft()) window.move(restore.topLeft());
    }
    if (!closing) TrackNormalGeometry();
    LogApp("扩展侧边栏已关闭");
  });

  // FedCM 账户确认弹窗：出现时临时撑宽窗口，关闭后恢复。旧版语义见
  // IdentityDialogController 的注释。
  identity_dialog.Attach(&window, &game_fit);
  callbacks.identity_dialog = [this](int pane, bool visible) {
    identity_dialog.SetVisible(pane, visible);
  };

  // ---- 系统菜单 ----
  grancypher::ui::PolishPopupMenu(&menu);

  icons_action = menu.addAction(QString::fromUtf8("图标管理…"));
  // Update commands remain available to startup checks and the About window,
  // without adding a second update entry to the More menu.
  update_action = new QAction(QString::fromUtf8("检查更新"), &window);
  skip_update_action =
      new QAction(QString::fromUtf8("跳过此版本"), &window);
  skip_update_action->setVisible(false);
  release_page_action =
      new QAction(QString::fromUtf8("查看发布说明"), &window);
  release_page_action->setVisible(false);
  menu.addSeparator();
  theme_action = menu.addAction(QString::fromUtf8("切换明暗主题"));
  // L1：Debug 模式与旧版 MoreFlyout 一致——写在 profile 的 Logs/debug.log，
  // 用 debug.enabled 标记跨重启保持，菜单文字随当前状态切换。
  debug_action = menu.addAction(QString::fromUtf8("开启 Debug 模式"));
  // 旧版 MoreFlyout 里静态声明的两项之一就是它（另一项是「关于」）：内核
  // DevTools，和 F12 同一个入口。位置排在「关于」前面，不照抄旧版的第一项，
  // 因为这份菜单上面全是本壳自己的日常动作。
  devtools_action = menu.addAction(QString::fromUtf8("开发者工具"));
  // Toolbar actions only enter More when the rail runs out of room.
  // Rebuild directly in the menu on every opening, as in legacy MoreFlyout.
  QObject::connect(&menu, &QMenu::aboutToShow, &window, [this] {
    for (QAction* action : overflow_actions) {
      menu.removeAction(action);
      delete action;
    }
    overflow_actions.clear();
    const auto overflow = rail->OverflowToolIds();
    for (const auto& id : overflow) {
      auto* action = new QAction(rail->ToolTitle(id), &menu);
      if (id == "always-on-top" || id == "split") {
        action->setCheckable(true);
        action->setChecked(id == "always-on-top" ? settings.window_always_on_top
                                                 : secondary_viewport != nullptr);
      }
      QObject::connect(action, &QAction::triggered, &window,
                       [this, id] { rail->ClickTool(id); });
      menu.insertAction(icons_action, action);
      overflow_actions.push_back(action);
    }
    if (!overflow.empty())
      overflow_actions.push_back(menu.insertSeparator(icons_action));
  });

  menu.addSeparator();
  about_action =
      menu.addAction(QString::fromUtf8("关于 Grancypher"));
  close_action = menu.addAction(QString::fromUtf8("关闭窗口"));

  QObject::connect(icons_action, &QAction::triggered, &window,
                   open_icon_manager);

  QObject::connect(theme_action, &QAction::triggered, &window, [] {
    ElaSkybound::setMode(ElaSkybound::mode() == ElaSkybound::Mode::Dawn
                             ? ElaSkybound::Mode::Dusk
                             : ElaSkybound::Mode::Dawn);
  });
  // Isolated UI probes can exercise the same menu action without global input.
  if (qEnvironmentVariableIsSet("GRANCYPHER_THEME_TOGGLE_TEST")) {
    QTimer::singleShot(6000, &window, [this] { theme_action->trigger(); });
  }
  // 菜单弹出时刷新 Debug 项：标记文件可能被手动删除，或另一个实例刚改过。
  QObject::connect(&menu, &QMenu::aboutToShow, &window, [this] {
    debug_action->setText(QString::fromUtf8(
        grancypher::DebugLogEnabled() ? "关闭 Debug 模式" : "开启 Debug 模式"));
  });
  QObject::connect(debug_action, &QAction::triggered, &window,
                   [&] {
    const auto message = [&](const char* source) {
      return QString::fromStdString(
          grancypher::Localize(source, settings.language));
    };
    if (!grancypher::DebugLogEnabled()) {
      if (!grancypher::SetDebugLogEnabled(true)) {
        ElaMessageBar::warning(ElaMessageBarType::TopRight, "Debug",
                               message("无法写入配置目录。"), 5000, &window);
        return;
      }
      LogApp("Debug 模式已开启");
      ElaMessageBar::success(
          ElaMessageBarType::TopRight, "Debug",
          message("Debug 模式已开启，将持续记录到手动关闭。"), 5000, &window);
      return;
    }

    const QString path = QString::fromStdWString(grancypher::DebugLogPath());
    if (!grancypher::SetDebugLogEnabled(false)) {
      ElaMessageBar::warning(ElaMessageBarType::TopRight, "Debug",
                             message("无法写入配置目录。"), 5000, &window);
      return;
    }
    LogApp("Debug 模式已关闭");
    QMessageBox box(&window);
    box.setWindowTitle(message("Debug 模式已关闭"));
    box.setText(message("Debug 日志已保存于：") + QStringLiteral("\n") + path);
    QPushButton* open_file =
        box.addButton(message("打开文件"), QMessageBox::AcceptRole);
    QPushButton* open_folder =
        box.addButton(message("打开所在文件夹"), QMessageBox::ActionRole);
    box.addButton(message("关闭"), QMessageBox::RejectRole);
    box.exec();
    if (box.clickedButton() == open_file) {
      QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    } else if (box.clickedButton() == open_folder) {
      QDesktopServices::openUrl(
          QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    }
  });
  // 开发者工具：结果日志由 cef_host 的开关函数打（那边才知道内核到底开没开）。
  QObject::connect(devtools_action, &QAction::triggered, &window, [&] {
    grancypher::ToggleShellWindowDevTools(window_id);
  });
  // 排查用：无鼠标环境里走真实菜单动作打开 Debug 模式（=on 且当前未开启）。
  // 关闭方向会弹确认框，自动化里不触发，由单测覆盖。
  {
    const std::string mode =
        qEnvironmentVariable("GRANCYPHER_DEBUG_TOGGLE").toStdString();
    if (mode == "on") {
      QTimer::singleShot(6000, &window, [this] {
        if (grancypher::DebugLogEnabled()) {
          return;
        }
        LogApp("调试：触发 Debug 模式开关（开启）");
        debug_action->trigger();
      });
    }
  }
  QObject::connect(close_action, &QAction::triggered, &window,
                   [&] { window.close(); });

  // ---- 检查更新（K1）/ 下载安装（K2）----
  //
  // 检查只发一次 GET；有新版本时菜单项变成「下载并更新」，点开后才下载。
  // 下载完成先校验长度与 SHA-256，便携包再按 core 规则解压；确认安装时
  // 写 plan.json + ApplyUpdate.ps1，脚本等本进程退出后替换文件并重启。
  update_service = new grancypher::UpdateService(&window);
  update_test_mode =
      qEnvironmentVariable("GRANCYPHER_UPDATE_TEST").toStdString();

  reset_update_entry = [&] {
    if (startup_update_prompt) {
      startup_update_prompt->close();  // 跳过/清空后提示窗口不能继续挂着。
    }
    has_pending_release = false;
    pending_release = grancypher::AppRelease();
    update_action->setText(QString::fromUtf8("检查更新"));
    update_action->setEnabled(true);
    skip_update_action->setVisible(false);
    release_page_action->setVisible(false);
  };

  show_pending_entry = [&] {
    const std::string version =
        grancypher::FormatAppVersion(pending_release.version);
    const QString text =
        (pending_release.has_asset ? grancypher::Tr("下载并更新 {0}")
                                   : grancypher::Tr("查看新版本 {0}"))
            .replace(QStringLiteral("{0}"), QString::fromStdString(version));
    update_action->setText(text);
    update_action->setEnabled(true);
    skip_update_action->setVisible(true);
    release_page_action->setVisible(true);
  };

  // 下载进度窗口。不用模态对话框：下载期间用户仍可切配置 / 看日志，
  // 取消走 UpdateService::CancelDownload（它不发「失败」回调）。
  begin_update_download = [&] {
    if (!has_pending_release || !pending_release.has_asset ||
        update_service->downloading()) {
      return;
    }
    if (startup_update_prompt) {
      startup_update_prompt->close();
    }
    const std::string version =
        grancypher::FormatAppVersion(pending_release.version);
    LogApp("菜单：下载并更新 " + version);
    update_action->setEnabled(false);
    update_action->setText(QString::fromUtf8("正在下载更新…"));

    auto* dialog = new grancypher::ShellDialog(&window);
    dialog->setWindowTitle(QString::fromUtf8("下载更新"));
    dialog->setIsFixedSize(true);
    dialog->resize(440, 190);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    auto* dialog_layout = new QVBoxLayout(dialog);
    dialog_layout->setContentsMargins(24, 12, 24, 16);
    dialog_layout->setSpacing(12);
    auto* status = new ElaText(QString::fromUtf8("正在下载更新…"), 13, dialog);
    auto* bar = new ElaProgressBar(dialog);
    bar->setMinimum(0);
    bar->setMaximum(1000);
    bar->setValue(0);
    auto* cancel = new ElaPushButton(QString::fromUtf8("取消"), dialog);
    dialog_layout->addWidget(status);
    dialog_layout->addWidget(bar);
    dialog_layout->addWidget(cancel, 0, Qt::AlignRight);
    dialog->show();

    auto active = std::make_shared<bool>(true);
    const QPointer<grancypher::ShellDialog> dialog_guard(dialog);
    QObject::connect(cancel, &QAbstractButton::clicked, dialog,
                     [&, active, dialog_guard] {
                       if (!dialog_guard) {
                         return;
                       }
                       if (*active) {
                         *active = false;
                         update_service->CancelDownload();
                         if (has_pending_release) {
                           show_pending_entry();
                         }
                       }
                       dialog_guard->close();
                     });
    // 直接点标题栏的 X 也要取消；否则下载继续跑但界面上没有任何入口。
    // 以 update_service 作接收者：它先于对话框析构时连接自动断开，不会用到悬垂指针。
    QObject::connect(dialog, &QObject::destroyed, update_service,
                     [&, active] {
                       if (*active) {
                         *active = false;
                         update_service->CancelDownload();
                         if (has_pending_release) {
                           show_pending_entry();
                         }
                       }
                     });

    update_service->DownloadAsync(
        pending_release, settings.accelerate_update_downloads,
        [dialog_guard, bar, status](qint64 received, qint64 total) {
          if (!dialog_guard) {
            return;
          }
          bar->setValue(total > 0
                            ? static_cast<int>(received * 1000 / total)
                            : 0);
          status->setText(
              QString::fromUtf8("正在下载更新… %1 / %2 MB")
                  .arg(received / (1024.0 * 1024.0), 0, 'f', 1)
                  .arg(total / (1024.0 * 1024.0), 0, 'f', 1));
        },
        [&, active, dialog_guard, bar, status, cancel](
            grancypher::UpdateDownloadResult result) {
          if (!*active) {
            return;  // 已经取消，回调是收尾路径。
          }
          *active = false;
          if (!dialog_guard) {
            return;
          }
          if (result.status ==
              grancypher::UpdateDownloadResult::Status::kFailed) {
            bar->hide();
            status->setText(QString::fromUtf8("更新失败：") +
                            QString::fromStdString(result.error));
            cancel->setText(QString::fromUtf8("关闭"));
            if (has_pending_release) {
              show_pending_entry();
            }
            return;
          }
          dialog_guard->close();
          LogApp("更新包已就绪：" + result.package_path.toStdString());

          // 启动更新脚本后由事件循环等 ready.flag（最多 10 秒），不阻塞
          // UI；否则拉 PowerShell 慢的时候整个窗口会假死。
          const auto start_apply = [this, result] {
            std::string save_error;
            if (!grancypher::SaveSettings(base::FilePath(settings_path),
                                          settings, &save_error)) {
              LogApp("安装前保存设置失败: " + save_error);
            }
            update_service->StartApply(
                result.package_path, result.payload_root, result.installer,
                QString::fromStdString(profile_name),
                [this](const grancypher::UpdateApplyResult& applied) {
                  if (!applied.started) {
                    QMessageBox::warning(
                        &window, QString::fromUtf8("安装更新失败"),
                        QString::fromStdString(applied.error));
                    LogApp("启动更新失败: " + applied.error);
                    if (has_pending_release) {
                      show_pending_entry();
                    }
                    return;
                  }
                  LogApp("更新脚本已就绪，关闭主窗口");
                  window.close();
                });
          };

          if (update_test_mode == "apply") {
            if (qEnvironmentVariable("GRANCYPHER_UPDATE_TARGET").isEmpty()) {
              LogApp("调试：apply 测试需要 GRANCYPHER_UPDATE_TARGET");
              return;
            }
            start_apply();
            return;
          }
          if (update_test_mode == "download") {
            LogApp("调试：更新包已就绪（仅下载测试）");
            return;
          }

          // 安装前二次确认（旧版是 ContentDialog「关闭并更新 / 稍后」）。
          QMessageBox confirm(&window);
          confirm.setWindowTitle(QString::fromUtf8("安装更新"));
          confirm.setText(QString::fromUtf8(
              "更新包已校验。安装将关闭当前程序，完成后重新打开当前账户。"
              "请先关闭其他账户窗口。"));
          QPushButton* install_button = confirm.addButton(
              QString::fromUtf8("关闭并更新"), QMessageBox::AcceptRole);
          confirm.addButton(QString::fromUtf8("稍后"),
                            QMessageBox::RejectRole);
          confirm.exec();
          if (confirm.clickedButton() != install_button) {
            LogApp("用户推迟安装更新");
            if (has_pending_release) {
              show_pending_entry();
            }
            return;
          }
          start_apply();
        });
  };

  // 启动检查发现新版本时提示一次。旧版 WebView2 在启动时弹 ContentDialog，
  // 重写版原来只改菜单，新版本很容易被忽略。这里用非模态窗口，不拦首屏；
  // 关掉后菜单入口和「跳过此版本」仍然有效。
  show_startup_update_prompt = [&] {
    if (!has_pending_release) {
      return;
    }
    if (startup_update_prompt) {
      startup_update_prompt->show();
      startup_update_prompt->raise();
      startup_update_prompt->activateWindow();
      return;
    }
    const std::string version =
        grancypher::FormatAppVersion(pending_release.version);
    LogApp("启动检查：弹出新版本提示 " + version);

    auto* dialog = new grancypher::ShellDialog(&window);
    startup_update_prompt = dialog;
    dialog->setObjectName(QStringLiteral("startupUpdatePrompt"));
    dialog->setWindowTitle(grancypher::Tr("发现新版本"));
    dialog->setWindowModality(Qt::NonModal);
    dialog->setIsFixedSize(true);
    dialog->setAttribute(Qt::WA_DeleteOnClose);

    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(24, 12, 24, 14);
    layout->setSpacing(8);
    auto* heading = new ElaText(
        grancypher::Tr("发现新版本 {0}")
            .replace(QStringLiteral("{0}"), QString::fromStdString(version)),
        15, dialog);
    auto* body = new ElaText(
        grancypher::Tr("现在更新会关闭并重新打开当前程序。"), 13, dialog);
    auto* later_hint =
        new ElaText(grancypher::Tr("也可以稍后从菜单更新。"), 13, dialog);
    layout->addWidget(heading);
    layout->addWidget(body);
    layout->addWidget(later_hint);
    layout->addSpacing(4);

    auto* actions = new QHBoxLayout();
    actions->setContentsMargins(0, 0, 0, 0);
    actions->setSpacing(8);
    actions->addStretch(1);
    auto* later = new ElaPushButton(grancypher::Tr("稍后"), dialog);
    auto* update = new ElaPushButton(update_action->text(), dialog);
    for (ElaPushButton* button : {later, update}) {
      button->setMinimumWidth(96);
      button->setProperty("_grancypher_i18n_autosize", true);
    }
    update->setProperty("skyboundPrimary", true);
    update->setDefault(true);
    actions->addWidget(later);
    actions->addWidget(update);
    layout->addLayout(actions);

    constexpr int kPromptWidth = 460;
    dialog->setFixedSize(kPromptWidth, layout->totalSizeHint().height());
    dialog->move(window.frameGeometry().center() -
                 QPoint(dialog->width() / 2, dialog->height() / 2));

    const QPointer<grancypher::ShellDialog> guard(dialog);
    QObject::connect(later, &QAbstractButton::clicked, dialog, [guard] {
      if (guard) {
        guard->close();
      }
    });
    QObject::connect(update, &QAbstractButton::clicked, dialog, [&, guard] {
      if (guard) {
        guard->close();
      }
      if (!has_pending_release) {
        return;
      }
      if (pending_release.has_asset) {
        begin_update_download();
      } else {
        navigate(pending_release.page_url);
        LogApp("打开更新发布页: " + pending_release.page_url);
      }
    });
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
  };

  run_update_check = [&](bool manual) {
    if (update_service->busy()) {
      return;
    }
    update_action->setEnabled(false);
    update_action->setText(QString::fromUtf8("正在检查更新…"));
    update_service->CheckAsync([&, manual](grancypher::UpdateCheckResult result) {
      update_action->setEnabled(true);
      if (result.status == grancypher::UpdateCheckResult::Status::kFailed) {
        // 启动检查保持安静，手动检查必须反馈失败原因。
        if (manual) QMessageBox::warning(&window, grancypher::Tr("检查更新"),
            grancypher::Tr("检查更新失败：") + QString::fromStdString(result.error));
        update_action->setText(QString::fromUtf8("检查更新"));
        return;
      }
      if (result.status ==
          grancypher::UpdateCheckResult::Status::kNoUpdate) {
        reset_update_entry();
        if (manual) QMessageBox::information(&window, grancypher::Tr("检查更新"),
            grancypher::Tr("当前已是最新版本。"));
        return;
      }
      const std::string version =
          grancypher::FormatAppVersion(result.release.version);
      if (!manual && grancypher::IsSkippedUpdate(
              settings.skipped_startup_update_version, result.release.version)) {
        LogApp("检查更新：新版本 " + version + " 已被用户跳过");
        reset_update_entry();
        return;
      }
      pending_release = result.release;
      has_pending_release = true;
      show_pending_entry();
      LogApp("检查更新：提示新版本 " + version +
             (pending_release.has_asset ? "（可下载）" : "（无匹配资产）"));
      if (manual) {
        QMessageBox prompt(&window);
        prompt.setWindowTitle(grancypher::Tr("检查更新"));
        prompt.setText(update_action->text());
        auto* proceed = prompt.addButton(update_action->text(), QMessageBox::AcceptRole);
        prompt.addButton(grancypher::Tr("稍后"), QMessageBox::RejectRole);
        prompt.exec();
        if (prompt.clickedButton() == proceed) {
          if (pending_release.has_asset) begin_update_download();
          else navigate(pending_release.page_url);
        }
      } else {
        // 探针用的临时配置目录默认不弹：提示窗口会挡住自动化断言。
        // 验证时显式设 GRANCYPHER_SHOW_UPDATE_PROMPT=1。
        const QString profile_path =
            QDir::cleanPath(QString::fromStdWString(profile_directory));
        const bool throwaway_profile = profile_path.startsWith(
            QDir::cleanPath(QDir::tempPath()) + QLatin1Char('/'),
            Qt::CaseInsensitive);
        if (!throwaway_profile ||
            qEnvironmentVariableIsSet("GRANCYPHER_SHOW_UPDATE_PROMPT")) {
          show_startup_update_prompt();
        }
      }
      if ((update_test_mode == "download" || update_test_mode == "apply") &&
          !debug_auto_triggered) {
        debug_auto_triggered = true;
        QTimer::singleShot(500, &window, [&] { update_action->trigger(); });
      }
    });
  };

  QObject::connect(update_action, &QAction::triggered, &window, [&] {
    if (has_pending_release) {
      if (pending_release.has_asset) {
        begin_update_download();
      } else {
        navigate(pending_release.page_url);
        LogApp("打开更新发布页: " + pending_release.page_url);
      }
      return;
    }
    LogApp("菜单：检查更新");
    run_update_check(true);
  });

  // K4：「关于 Grancypher」窗口。和旧版一样单实例：已开着就置顶激活，
  // 菜单刚查到的新版本直接带进去（AboutButton_OnClick 的 ShowRelease）。
  QObject::connect(about_action, &QAction::triggered, &window, [&] {
    if (about_window != nullptr) {
      about_window->SetAlwaysOnTop(settings.window_always_on_top);
      about_window->show();
      about_window->raise();
      about_window->activateWindow();
      return;
    }
    grancypher::AboutWindow::Hooks hooks;
    hooks.set_check_for_updates = [&](bool checked) -> std::string {
      settings.check_for_updates_on_startup = checked;
      std::string save_error;
      if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                    &save_error)) {
        return save_error;
      }
      LogApp(std::string("关于窗口：启动时检查更新 = ") +
             (checked ? "开" : "关"));
      return {};
    };
    hooks.save_settings = [&]() -> bool {
      std::string save_error;
      if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                    &save_error)) {
        LogApp("关于窗口保存设置失败: " + save_error);
        return false;
      }
      return true;
    };
    hooks.close_for_update = [&] { window.close(); };
    hooks.profile_name = [&] { return QString::fromStdString(profile_name); };
    auto* about = new grancypher::AboutWindow(
        &window, &settings, update_service, std::move(hooks));
    about_window = about;
    if (has_pending_release) {
      about->ShowRelease(pending_release);
    }
    LogApp("菜单：打开关于窗口");
    about->show();
    about->raise();
    about->activateWindow();
  });
  // 排查用：无鼠标环境里自动打开「关于」窗口。
  if (qEnvironmentVariableIsSet("GRANCYPHER_ABOUT")) {
    QTimer::singleShot(3000, &window, [this] {
      LogApp("调试：打开关于窗口");
      about_action->trigger();
    });
  }

  QObject::connect(release_page_action, &QAction::triggered, &window, [&] {
    if (!has_pending_release) {
      return;
    }
    navigate(pending_release.page_url);
    LogApp("打开更新发布页: " + pending_release.page_url);
  });

  QObject::connect(skip_update_action, &QAction::triggered, &window, [&] {
    if (!has_pending_release) {
      return;
    }
    settings.skipped_startup_update_version =
        grancypher::FormatAppVersion(pending_release.version);
    std::string save_error;
    if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                  &save_error)) {
      LogApp("保存跳过版本失败: " + save_error);
    }
    LogApp("已跳过版本 " + settings.skipped_startup_update_version);
    reset_update_entry();
  });

  // 启动检查（设置项默认开）。推迟一点，先让首屏和小图标出来。
  if (settings.check_for_updates_on_startup || update_test_mode == "download" ||
      update_test_mode == "apply" || update_test_mode == "manual") {
    QTimer::singleShot(3000, &window, [&] {
      LogApp("启动检查更新");
      run_update_check(update_test_mode == "manual");
    });
  }
  // 更新日志：版本更新后的第一次打开弹出。勾了「下次更新前不再弹出」才记下
  // 当前版本，否则每次启动都弹。探针用的临时配置目录不弹——那里每次都是全
  // 新配置，弹窗会挡住所有探测流程；验证时显式设 GRANCYPHER_SHOW_CHANGELOG=1。
  {
    const QString profile_path =
        QDir::cleanPath(QString::fromStdWString(profile_directory));
    const bool throwaway_profile = profile_path.startsWith(
        QDir::cleanPath(QDir::tempPath()) + QLatin1Char('/'),
        Qt::CaseInsensitive);
    if (!qEnvironmentVariableIsSet("GRANCYPHER_NO_CHANGELOG") &&
        (qEnvironmentVariableIsSet("GRANCYPHER_SHOW_CHANGELOG") ||
         (!throwaway_profile &&
          settings.changelog_seen_version != grancypher::kAppVersion))) {
      QTimer::singleShot(1200, &window, [&] {
        if (!grancypher::ShowChangelogWindow(&window, true)) return;
        settings.changelog_seen_version = grancypher::kAppVersion;
        std::string error;
        if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                      &error)) {
          LogApp("保存更新日志已读版本失败: " + error);
        }
      });
    }
  }
  // 无鼠标环境下验证「跳过此版本」落盘。
  if (update_test_mode == "skip") {
    QTimer::singleShot(6000, &window, [&] {
      LogApp("调试：跳过此版本");
      skip_update_action->trigger();
    });
    QTimer::singleShot(7000, &window, [&] {
      LogApp("调试：跳过后的值 = " +
             settings.skipped_startup_update_version);
    });
  }
  QObject::connect(menu_button, &QAbstractButton::clicked, menu_button, [&] {
    const QSize menu_size = menu.sizeHint();
    menu.popup(rail->PopupAnchor(menu_button, menu_size.width(), menu_size.height()));
  });
  // 调试：无鼠标环境下弹一次菜单，核对「更多工具」里有没有溢出项。
  if (qEnvironmentVariableIsSet("GRANCYPHER_RAIL_MENU")) {
    QTimer::singleShot(3000, &window, [&] {
      LogApp("调试：模拟点击竖栏菜单按钮");
      menu_button->click();
    });
  }

  // 键盘输入直接进游戏：视口拿到焦点，CEF 会把输入转发给渲染进程。
  viewport->setFocusPolicy(Qt::StrongFocus);

  // 启动一律普通态显示：上次是最大化的话也只回到上次的尺寸和位置
  // （策略见 window_state.h 第 4 条）。最大化矩形夹到工作区，
  // 登记要赶在窗口可能最大化之前，细节见 maximize_bounds.h。
  grancypher::TrackMaximizeClampWindow(&window);
  // Complete native chrome, opacity and layout while hidden. The first visible
  // frame should already have the final margins and material.
  window.ensurePolished();
  if (window.layout()) window.layout()->activate();
  grancypher::ApplyCustomWindowFrame(&window);
  // A5：窗口整体透明度。0.35–1.0 和旧版一致；低于 1.0 时 Qt 会给主窗口加
  // WS_EX_LAYERED 并走 LWA_ALPHA（细节和验证边界见 window_opacity.h）。
  grancypher::TrackWindowOpacity(&window);
  grancypher::ApplyWindowOpacity(&window, settings.window_opacity);
  window.show();
  // Restore z-order after Qt has completed its native show operation.
  if (apply_always_on_top) apply_always_on_top();
  // Native frame setup and topmost flags can recreate the owner's HWND and
  // hide owned tool windows. Build the floating layout against the final frame.
  if (settings.bookmark_bar_mode == grancypher::BookmarkBarMode::kFloating)
    apply_bookmark_bar();
  // 先让 Qt 跑完首次布局，viewport 才有真实尺寸——内核窗口的初始 bounds
  // 就从这里来，早一步拿到的是 0x0。
  QCoreApplication::processEvents();

  // 排查用：GRANCYPHER_SETTINGS_PAGE=外观 时，启动后自动打开设置并跳到
  // 那一页。模态对话框会挡住后面的流程，只用于截图核对。
  {
    // 排查用：GRANCYPHER_LOG_TOPLEVELS=1 时记录顶层窗口的显隐。
    if (qEnvironmentVariableIsSet("GRANCYPHER_LOG_TOPLEVELS")) {
      static TopLevelShowLogger top_level_logger(qApp);
      qApp->installEventFilter(&top_level_logger);
      LogApp("调试：顶层窗口显隐日志已开启");
    }
    wchar_t page_flag[64] = {};
    if (::GetEnvironmentVariableW(L"GRANCYPHER_SETTINGS_PAGE", page_flag, 64) > 0) {
      const QString page = QString::fromWCharArray(page_flag);
      QTimer::singleShot(1200, &window, [&, page] {
        open_settings_page(page);
      });
    }
  }

  // 调试开关：GRANCYPHER_DUMP_WIDGETS=1 时把可见控件树打进日志。
  // 定位「不知道是谁画的」这类问题很有效（当初那个绿色小标签就是靠它找到的）。
  {
    wchar_t dump_flag[4] = {};
    if (::GetEnvironmentVariableW(L"GRANCYPHER_DUMP_WIDGETS", dump_flag, 4) > 0) {
      auto dump = [&](const char* tag) {
        LogApp(std::string("---- 控件树 ") + tag + " ----");
        for (QWidget* child : window.findChildren<QWidget*>()) {
          if (child == nullptr || !child->isVisible()) {
            continue;
          }
          const QRect box = child->geometry();
          // 窗口内绝对坐标：自动化点按需要它，相对坐标还要自己爬父链。
          const QPoint global = child->mapTo(&window, QPoint(0, 0));
          QWidget* owner = child->parentWidget();
          LogApp(std::string(child->metaObject()->className()) + " [" +
                 child->objectName().toUtf8().constData() + "] parent=" +
                 (owner == nullptr ? "null"
                                   : owner->metaObject()->className()) +
                 " " + std::to_string(box.x()) + "," +
                 std::to_string(box.y()) + " " + std::to_string(box.width()) +
                 "x" + std::to_string(box.height()) + " global=" +
                 std::to_string(global.x()) + "," +
                 std::to_string(global.y()));
        }
      };
      dump("show 后");
      QTimer::singleShot(400, &window, [dump] { dump("400ms"); });
      QTimer::singleShot(1200, &window, [dump] { dump("1200ms"); });
    }
  }

  // 调试开关：GRANCYPHER_TEST_MESSAGEBAR=1 时主动弹一条消息条，
  // 用来确认 vendor 里的屏蔽是否真的生效（应该完全看不到）。
  {
    wchar_t bar_flag[4] = {};
    if (::GetEnvironmentVariableW(L"GRANCYPHER_TEST_MESSAGEBAR", bar_flag, 4) >
        0) {
      ElaMessageBar::success(ElaMessageBarType::TopRight,
                             QString::fromUtf8("测试"),
                             QString::fromUtf8("这条消息条不应该出现"), 5000,
                             nullptr);
      LogApp("已主动弹出一条测试消息条（应被屏蔽）");
    }
  }



  // GPU 探测：虚拟机 / 远程桌面一般建不出 D3D11 硬件设备，内核的 GPU 进程
  // 会反复崩溃并退回软件渲染（cef_internal.log 里是 "Failed to create
  // shared context for virtualization"），网页加载和游戏画面都会很慢。
  // 不要静默改用户设置：先问一句；选「是」才关掉硬件加速。
  {
    wchar_t gpu_env[8] = {};
    const DWORD gpu_env_len =
        ::GetEnvironmentVariableW(L"GRANCYPHER_DISABLE_GPU", gpu_env, 8);
    const bool disabled_by_env = gpu_env_len > 0 && gpu_env[0] == L'1';
    if (settings.hardware_acceleration_enabled && !disabled_by_env &&
        !HasUsableHardwareGpu()) {
      LogApp("GPU 探测：当前环境没有可用的 D3D11 硬件设备");
      const auto answer = QMessageBox::question(
          &window, QString::fromUtf8("硬件加速不可用"),
          QString::fromUtf8(
              "当前环境没有可用的显卡硬件加速（常见于虚拟机或远程桌面）。\n"
              "继续开启时，内核会反复重启 GPU 进程并退回软件渲染，"
              "网页加载和游戏画面会明显变慢。\n\n是否关闭硬件加速？"),
          QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes);
      if (answer == QMessageBox::Yes) {
        settings.hardware_acceleration_enabled = false;
        // 落盘：否则下次启动还会问一遍。写失败只影响体验，不拦启动。
        std::string save_error;
        if (grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                     &save_error)) {
          LogApp("用户选择关闭硬件加速，已写入配置");
        } else {
          LogApp("用户选择关闭硬件加速，写入配置失败: " + save_error);
        }
      } else {
        LogApp("用户选择保留硬件加速");
      }
    }
  }

}

bool ShellWindow::Start(const grancypher::CefHostConfig& new_config) {
  config = new_config;
  if (activate_event) {
    activation_notifier = new QWinEventNotifier(activate_event, &window);
    QObject::connect(activation_notifier, &QWinEventNotifier::activated, &window, [] {
      if (auto* owner = ShellWindow::ActiveInstance()) {
        auto& target = owner->window;
        if (target.isMinimized()) target.showNormal();
        else if (!target.isVisible()) target.show();
        target.raise(); target.activateWindow();
        const HWND hwnd = reinterpret_cast<HWND>(target.winId());
        ::SetForegroundWindow(hwnd); ::FlashWindow(hwnd, TRUE);
        if (owner->activate_ack) ::SetEvent(owner->activate_ack);
        LogApp("收到激活请求，窗口已调到前台");
      }
    });
  }

  std::string error;

  // 网页弹窗（window.open）：交给外壳自绘的独立顶层窗口承载，与旧版
  // BrowserPopupWindow 对齐。弹窗 browser 仍由 CEF 创建，window.opener /
  // postMessage 不受影响；这里只提供窗口。必须在建 browser 之前装好——
  // GBF 的登录确认窗是首个页面里点出来的。
  {
    grancypher::PopupWindowHost popup_host;
    popup_host.create =
        [](const grancypher::PopupWindowRequest& request)
        -> HWND {
      ShellWindow* owner = ActiveInstance();
      for (ShellWindow* instance : s_instances)
        if (request.window != 0 && instance->window_id == request.window) owner = instance;
      if (!owner) return nullptr;
      grancypher::PopupWindowOptions options;
      options.tarou_panel = owner->is_tarou_panel(QString::fromStdString(request.url));
      options.tarou_group_with_main_window = owner->settings.tarou_group_with_main_window;
      if (options.tarou_panel) {
        for (ShellWindow* instance : s_instances) {
          if (instance->ext_side && instance->ext_side->is_open() &&
              instance->is_tarou_panel(instance->ext_side->url()))
            instance->ext_side->CloseView();
        }
        const auto owner_id = owner->window_id;
        if (options.tarou_group_with_main_window) {
          options.set_tarou_always_on_top = [owner_id](bool enabled) {
            for (ShellWindow* instance : s_instances) {
              if (instance->window_id != owner_id) continue;
              instance->set_always_on_top(enabled);
              break;
            }
          };
        }
        options.tarou_docking = [owner_id] {
          grancypher::TarouPopupDockState state;
          for (ShellWindow* instance : s_instances) {
            if (instance->window_id != owner_id) continue;
            state.mode = instance->settings.tarou_dock_mode;
            state.auto_flip = instance->settings.auto_flip_docked_panels;
            if (instance->settings.bookmark_bar_mode == grancypher::BookmarkBarMode::kFloating &&
                instance->settings.bookmark_float_docked && instance->floating &&
                instance->floating->isVisible()) {
              // Owner native events reach filters in reverse installation order.
              // Move the inner panel first so Tarou never briefly loses its gap.
              instance->floating->FollowOwnerNative();
              state.bookmarks = instance->floating->DockSpan();
            }
            break;
          }
          return state;
        };
      }
      auto resolved = request;
      resolved.window = owner->window_id;
      const bool always_on_top = owner->settings.window_always_on_top &&
          (!options.tarou_panel || options.tarou_group_with_main_window);
      return grancypher::CreatePopupWindow(&owner->window, resolved,
          always_on_top, std::move(options));
    };
    popup_host.show = [](HWND host_window, int browser_id) {
      grancypher::ShowPopupWindow(host_window);
      grancypher::LogApp("网页弹窗 browser id=" + std::to_string(browser_id) +
                         " 已挂到宿主窗口");
    };
    popup_host.set_title = [](HWND host_window, const std::string& title) {
      grancypher::SetPopupWindowPageTitle(host_window, title);
    };
    popup_host.destroy = [](HWND host_window) {
      grancypher::DestroyPopupWindow(host_window);
    };
    popup_host.extension_style_script = [](const std::string& address) -> std::string {
      const QString url = QString::fromStdString(address);
      auto* owner = ActiveInstance();
      if (!owner || !owner->is_tarou_panel(url)) return {};
      return owner->tarou_panel_style_script(QUrl(url));
    };
    popup_host.loaded = [](HWND host_window) { grancypher::FinishPopupWindowLoading(host_window); };
    // 弹窗几何记忆（settings.json 里旧版就有的 TarouWindowSizes）。
    // 太郎每次开窗口栏都报 360x800，用户摆好一次之后不该每次都重摆。
    popup_host.restore_geometry =
        [](grancypher::ShellWindowId window_id, const std::string& key,
               const grancypher::PopupWindowGeometry& requested) {
          ShellWindow* owner = window_id == 0 ? ActiveInstance() : nullptr;
          for (ShellWindow* instance : s_instances)
            if (instance->window_id == window_id) owner = instance;
          if (!owner) return requested;
          const auto& settings = owner->settings;
          const auto found = settings.tarou_window_sizes.find(key);
          if (found == settings.tarou_window_sizes.end() ||
              found->second.width <= 0 || found->second.height <= 0) {
            return requested;
          }
          grancypher::PopupWindowGeometry remembered = requested;
          remembered.width = found->second.width;
          remembered.height = found->second.height;
          // 旧条目只有 Width/Height：位置没记过就照旧按请求尺寸居中。
          if (found->second.x.has_value() && found->second.y.has_value()) {
            remembered.has_position = true;
            remembered.x = *found->second.x;
            remembered.y = *found->second.y;
          }
          return remembered;
        };
    popup_host.remember_geometry =
        [](grancypher::ShellWindowId window_id, const std::string& key,
               const grancypher::PopupWindowGeometry& geometry) {
          ShellWindow* owner = window_id == 0 ? ActiveInstance() : nullptr;
          for (ShellWindow* instance : s_instances)
            if (instance->window_id == window_id) owner = instance;
          if (!owner) return;
          auto& settings = owner->settings;
          grancypher::PopupWindowSize size;
          size.width = geometry.width;
          size.height = geometry.height;
          size.x = geometry.x;
          size.y = geometry.y;
          settings.tarou_window_sizes[key] = size;
          grancypher::LogApp("记住弹窗 " + key + " 的几何 " +
                             std::to_string(geometry.width) + "x" +
                             std::to_string(geometry.height) + " @ " +
                             std::to_string(geometry.x) + "," +
                             std::to_string(geometry.y));
          std::string error;
          if (!grancypher::SaveSettings(base::FilePath(owner->settings_path), settings,
                                        &error)) {
            LogApp("弹窗几何写入配置失败: " + error);
          }
        };
    grancypher::SetPopupWindowHost(std::move(popup_host));
  }

  window_id = grancypher::CreateShellWindowBrowser(
      viewport->native_handle(), viewport->pixel_bounds(), config, &error);
  if (window_id == 0) {
    LogApp("创建内核失败: " + error);
    QMessageBox::critical(nullptr, QString::fromUtf8("创建内核失败"),
                          QString::fromStdString(error));
    return false;
  }
  LogApp("外壳窗口已创建: id=" + std::to_string(window_id));
  window.InstallEdgeHitTest();
  // 从这一行起本窗口的上报只走自己的控制器，不再和别的窗口抢那一个全局
  // 观察者槽（原因见 BindShellWindow 的注释）。
  viewport->SetShellWindow(window_id);
  game_fit.BindShellWindow(window_id);

  if (pending_extension_manager) {
    auto folder = std::exchange(pending_extension_manager, std::nullopt);
    QTimer::singleShot(0, &window, [this, folder = std::move(*folder)] {
      open_extension_manager(folder);
    });
  } else if (qEnvironmentVariableIsSet("GRANCYPHER_OPEN_EXTENSION_MANAGER")) {
    // 探针也等 CEF 启动后才排队。
    const bool details = qEnvironmentVariable("GRANCYPHER_OPEN_EXTENSION_MANAGER") ==
                         QStringLiteral("details");
    QTimer::singleShot(1200, &window, [this, details] {
      const QString folder = details && !settings.extension_folders.empty()
          ? QString::fromStdString(settings.extension_folders.front()) : QString();
      open_extension_manager(folder);
    });
  }

  grancypher::SetGameAudioMuted(settings.mute_game_windows);

  // ---- 双视图（A12）实现 ----
  //
  // 旧版语义（MainWindow.xaml.cs SetSplitView / SetSplitWidths）：
  //   * SplitButton 左键开/关；StartInSplitView 记录上次状态；
  //   * 两栏等宽、分隔条 8 DIP，拖动时每栏最小 min(120, 总宽/2)；
  //   * 右键「交换左右窗口 / 关闭左窗口 / 关闭右窗口」；
  //   * 关掉一侧后 StartInSplitView 置 false。
  //
  // 这里的两栏是**两个独立 browser**（副窗格见 cef_host.h），不是把一个
  // 页面切两半：各自导航、各自登录流程，共享同一个 profile。

  const auto remove_closed_pane = [this](BrowserViewport* old) {
    QTimer::singleShot(0, old, [this, old] {
      // Keep the outer edge of the surviving pane, even after swapping sides.
      const bool keep_right_edge = split->indexOf(old) == 0;
      // Reserve the surviving pane's current width before QSplitter gives it
      // the whole slot. The asynchronous page fit can refine the result later.
      if (!closing && !secondary_viewport && split->count() == 2 &&
          settings.auto_fit_game && settings.auto_fit_after_split_close &&
          !window.isMinimized() && !window.isMaximized() && !window.isFullScreen()) {
        const int chrome_width = window.width() - split->width();
        const int target = std::max(window.minimumWidth(), chrome_width + viewport->width());
        ResizeGameWindowWidth(&window, target, keep_right_edge);
        // The native frame has resized, but Qt can defer the child layout.
        // Apply the new slot width before hiding the old pane.
        split->resize(target - chrome_width, split->height());
      }
      old->hide();
      old->setParent(nullptr);
      old->deleteLater();
      split->UpdatePaneMinimums();
      if (!closing && !secondary_viewport && split->count() == 1) {
        // The promoted browser may still have the old half-width bounds.
        // Give it the full splitter slot before requesting a CSS measurement.
        split->setSizes({split->width()});
        grancypher::ResizeShellWindowBrowser(window_id, viewport->pixel_bounds());
        game_fit.RequestFitAfterSplit(keep_right_edge);
      }
    });
  };

  // 副窗格销毁回调：等 CEF 窗口真的没了再删 Qt 控件（否则会毁掉内核窗口
  // 的父 HWND）。退出程序时也会走到，注意只做清理不做逻辑。
  callbacks.secondary_closed = [&, remove_closed_pane] {
    split_open = false;
    // 副窗格的测量不能留到下一次开分屏：新窗格的视口尺寸可能完全不同。
    game_fit.SetSecondaryViewport(nullptr);
    if (secondary_viewport == nullptr) {
      return;
    }
    BrowserViewport* old = secondary_viewport;
    secondary_viewport = nullptr;
    sync_address_bars();
    if (active_pane == 1) {
      active_pane = 0;
      grancypher::SetShellWindowActivePane(window_id, 0);
    }
    // QSplitter 没有 removeWidget：setParent(nullptr) 才是把它从 splitter
    // 里摘出去的方式。这一句和删除都推迟到事件循环——回调正跑在 CEF 的
    // OnBeforeClose 里，此时重挂原生子窗口不安全。
    remove_closed_pane(old);
    LogApp("副窗格已移除，回到单窗口");
  };

  // 主窗格销毁回调：只处理「关闭某一侧时关的是主窗格」这一条路径。
  callbacks.primary_closed = [&, remove_closed_pane] {
    browsers_closed = true;
    if (closing) {
      // 整窗关闭：通知 WinMain 把对象从窗口表里摘掉并回收。
      if (notify_closed) {
        notify_closed();
      }
      return;
    }
    if (!promote_in_progress) {
      return;
    }
    promote_in_progress = false;
    if (pending_old_primary != nullptr) {
      BrowserViewport* old = pending_old_primary;
      pending_old_primary = nullptr;
      remove_closed_pane(old);
    }
    LogApp("旧主窗格已销毁，副窗格接管");
  };

  grancypher::SetShellWindowCallbacks(window_id, callbacks);

  persist_split_flag = [&](bool value) {
    settings.start_in_split_view = value;
    std::string save_error;
    if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                  &save_error)) {
      LogApp("保存双视图状态失败: " + save_error);
    }
  };

  open_secondary_pane = [&](bool restoring) -> bool {
    if (secondary_viewport != nullptr) {
      return true;
    }
    if (split->count() > 1 || grancypher::ShellWindowHasSecondary(window_id)) {
      LogApp("副窗格还在关闭中，稍后再试");
      return false;
    }
    const int original_window_width = window.width();
    const int original_game_width = viewport->width();
    const int pane_width = restoring
        ? std::max(1, (original_game_width - split->handleWidth()) / 2)
        : std::max(original_game_width, game_fit.RequiredPaneWidthDip(viewport));
    auto* second = new BrowserViewport(center);
    second->SetShellWindow(window_id);
    second->SetSecondary(true);
    split->insertWidget(settings.split_view_new_pane_on_left ? 0 : 1, second);
    second->show();
    secondary_viewport = second;

    split->setSizes({pane_width, pane_width});
    split->UpdatePaneMinimums();
    game_fit.SetSecondaryViewport(second, restoring);

    std::string split_error;
    if (!grancypher::CreateShellWindowSecondary(window_id,
                                                second->native_handle(),
                                                second->pixel_bounds(), config,
                                                &split_error)) {
      LogApp("打开副窗格失败: " + split_error);
      second->hide();
      second->setParent(nullptr);
      second->deleteLater();
      secondary_viewport = nullptr;
      game_fit.SetSecondaryViewport(nullptr);
      split->UpdatePaneMinimums();
      return false;
    }
    split_open = true;
    if (!restoring && !window.isMinimized() && !window.isMaximized() && !window.isFullScreen()) {
      const int extra_width = 2 * pane_width + split->handleWidth() - original_game_width;
      ResizeGameWindowWidth(&window, original_window_width + extra_width,
                            settings.split_view_new_pane_on_left, /*keep_on_screen=*/true);
    }
    split->setSizes({pane_width, pane_width});
    grancypher::ResizeShellWindowBrowser(window_id, viewport->pixel_bounds());
    grancypher::ResizeShellWindowSecondary(window_id, second->pixel_bounds());
    sync_address_bars();
    LogApp("双视图已开启");
    return true;
  };

  close_secondary_pane = [&] {
    if (!split_open) {
      return;
    }
    // 先置 false 再等异步销毁：这期间不允许再开，避免旧回调把新控件删掉。
    split_open = false;
    grancypher::CloseShellWindowSecondary(window_id);
    persist_split_flag(false);
    LogApp("正在关闭副窗格");
  };

  toggle_split = [&] {
    if (split_open) {
      close_secondary_pane();
      return;
    }
    if (open_secondary_pane(/*restoring=*/false)) {
      persist_split_flag(true);
    } else {
      persist_split_flag(false);
    }
  };

  swap_split_panes = [&] {
    if (!split_open || split->count() < 2) {
      return;
    }
    // insertWidget 会把已有控件从原位置移走，另一栏自动补位。
    split->insertWidget(0, split->widget(1));
    sync_address_bars();
    LogApp("已交换左右窗口");
  };

  close_split_side = [&](bool right) {
    if (!split_open || split->count() < 2) {
      return;
    }
    QWidget* target = split->widget(right ? 1 : 0);
    if (target == nullptr) {
      return;
    }
    if (target == secondary_viewport) {
      close_secondary_pane();
      return;
    }

    // 关的是主窗格：让内核把副窗格提升为主窗格，外壳同步换角色。
    // 旧主窗格的 Qt 控件必须等 OnBeforeClose 之后才能删——CEF 窗口还是
    // 它的原生子窗口。
    BrowserViewport* old_primary = viewport;
    BrowserViewport* survivor = secondary_viewport;
    split_open = false;
    promote_in_progress = true;
    pending_old_primary = old_primary;
    grancypher::ClosePrimaryShellWindowAndPromoteSecondary(window_id);

    viewport = survivor;
    secondary_viewport = nullptr;
    viewport->SetSecondary(false);
    active_pane = 0;
    grancypher::SetShellWindowActivePane(window_id, 0);
    pane_state[0] = pane_state[1];
    // 提升后的浏览器原本是副窗格：旧的测量属于已经销毁的主窗格，必须换掉。
    game_fit.SetSecondaryViewport(nullptr);
    game_fit.SetPrimaryViewport(viewport);
    sync_address_bars();

    persist_split_flag(false);
    LogApp("正在关闭主窗格，副窗格将接管");
  };

  // 启动恢复：上次退出时处于双视图。窗口已经 show() 过，几何可以直接量。
  if (settings.start_in_split_view) {
    // 推迟一拍：让主 browser 的 CreateBrowser 先发出去，再发副窗格，
    // 两个 OnAfterCreated 的先后顺序才是确定的。
    QTimer::singleShot(0, &window, [&] {
      if (open_secondary_pane(/*restoring=*/true)) {
        persist_split_flag(true);
      }
    });
    LogApp("按 StartInSplitView 恢复双视图");
  }

  // 调试：无鼠标环境下跑一遍分屏的开启 / 交换 / 关闭。走的是和按钮、
  // 右键菜单完全相同的函数，不另开路径。
  if (qEnvironmentVariableIsSet("GRANCYPHER_SPLIT_TEST")) {
    const std::string mode =
        qEnvironmentVariable("GRANCYPHER_SPLIT_TEST").toStdString();
    QTimer::singleShot(3000, &window, [&] {
      LogApp("调试：点击双视图开关");
      split_button->click();
    });
    if (mode == "cycle" || mode == "swap") {
      QTimer::singleShot(6000, &window, [&] {
        LogApp("调试：交换左右窗口");
        swap_split_panes();
      });
    }
    if (mode == "cycle" || mode == "close-right") {
      QTimer::singleShot(7500, &window, [&] {
        LogApp("调试：关闭右窗口");
        close_split_side(/*right=*/true);
      });
    }
    if (mode == "close-left") {
      QTimer::singleShot(7500, &window, [&] {
        LogApp("调试：关闭左窗口");
        close_split_side(/*right=*/false);
      });
    }
    if (mode == "minwidth") {
      // 把左栏往 10 DIP 拖，验证 min(120, 总宽/2) 的钳制。
      QTimer::singleShot(6000, &window, [&] {
        const int total = split->width();
        split->setSizes({10, total - 10});
        LogApp("调试：把左栏拖到 10，实际 " + std::to_string(split->sizes()[0]) +
               " / " + std::to_string(split->sizes()[1]) + "（总宽 " +
               std::to_string(total) + "，下限 " +
               std::to_string(std::min(120, total / 2)) + "）");
      });
    }
    QTimer::singleShot(9500, &window, [&] {
      LogApp(std::string("调试：分屏状态 secondary=") +
             (secondary_viewport != nullptr ? "有" : "无") + " 主browser=" +
             (grancypher::CurrentBrowser()
                  ? std::to_string(grancypher::CurrentBrowser()->GetIdentifier())
                  : "无"));
    });
  }
  // ---- 扩展加载 ----
  //
  // CEF 156 没有 CEF 层的扩展 API，--load-extension 已经失效，只能走 CDP 的
  // Extensions.loadUnpacked（见 docs/09-extension-loading.md）。这条路要求
  // 内核的 remote-debugging 端点已经起来，所以挂在「主框架加载完成」回调上，
  // 而不是用定时器猜时间。
  // 声明在「地址工具栏」那一节之前：扩展图标的点击回调要查已装载扩展的 id。
  // 扩展角标轮询。生命周期跟本函数走，app.exec() 返回后自动 Stop()，
  // 不会让工作线程碰已经拆掉的地址栏。
  // 动态图标只在第一次换上时记一行，避免每 3 秒刷屏。

  // 当前要装的扩展：停用的不装（重启后生效的语义，见 app_settings.h）。
  preferences_watch = new grancypher::ExtensionPreferencesWatch(
      QString::fromStdWString(profile_directory), &window,
      [this](const grancypher::ExtensionPreferencesWatch::Snapshots& snapshots) {
    bool changed = false;
    for (const auto& snapshot : snapshots) {
      QDir root(snapshot.root);
      const auto& installed = snapshot.installed;
      QStringList active_folders;
      for (auto it = installed.begin(); it != installed.end(); ++it) {
        const QString id = it.key();
        const auto entry = it.value().toObject();
        const int location = entry.value(QStringLiteral("location")).toInt();
        if (location == 5 || location == 10) continue; // Built-in components.
        const QString relative = QDir::fromNativeSeparators(entry.value(QStringLiteral("path")).toString());
        if (relative.isEmpty()) continue;
        const QString canonical_folder = QDir::cleanPath(QDir::isAbsolutePath(relative) ? relative : root.filePath(relative));
        QString folder = canonical_folder;
        for (const auto& configured : settings.extension_folders) {
          const QString existing = QString::fromStdString(configured);
          if (QDir::cleanPath(QDir::fromNativeSeparators(existing)).compare(canonical_folder, Qt::CaseInsensitive) == 0) {
            folder = existing;
            break;
          }
        }
        if (!entry.value("_grancypherManifestExists").toBool()) continue;
        active_folders.push_back(folder);
        registry_extension_roots.insert(folder, root.absolutePath());
        auto& disabled = settings.disabled_extension_folders;
        const std::string path = folder.toStdString();
        const bool enabled = entry.value(QStringLiteral("disable_reasons")).toArray().isEmpty();
        const bool was_disabled = std::find(disabled.begin(), disabled.end(), path) != disabled.end();
        if (enabled == was_disabled) {
          disabled.erase(std::remove(disabled.begin(), disabled.end(), path), disabled.end());
          if (!enabled) disabled.push_back(path);
          if (enabled) add_extension_button(folder); else remove_extension_button(folder);
          changed = true;
        }
        if (extension_ids.value(folder) == id) continue;
        extension_ids.insert(folder, id);
        if (std::find(settings.extension_folders.begin(), settings.extension_folders.end(), folder.toStdString()) == settings.extension_folders.end())
          settings.extension_folders.push_back(folder.toStdString());
        if (extension_enabled(folder)) add_extension_button(folder);
        rail->SetButtonId("extension:" + QDir(folder).dirName().toStdString(), "extension:" + id.toStdString());
        changed = true;
      }
      for (auto it = settings.extension_folders.begin(); it != settings.extension_folders.end();) {
        const QString folder = QString::fromStdString(*it);
        if ((folder.startsWith(root.absolutePath() + QStringLiteral("/")) || registry_extension_roots.value(folder) == root.absolutePath()) && !active_folders.contains(folder)) {
          remove_extension_button(folder);
          extension_ids.remove(folder);
          it = settings.extension_folders.erase(it);
          changed = true;
        } else ++it;
      }
    }
    if (changed) {
      rail->ApplySettings(settings);
      std::string error;
      grancypher::SaveSettings(base::FilePath(settings_path), settings, &error);
      if (restart_badge_watcher) restart_badge_watcher();
      if (extension_manager) extension_manager->Reload();
    }
  });
  sync_store_extensions = [this] { preferences_watch->Request(); };

  enabled_extension_folders = [&] {
    std::vector<std::string> folders;
    for (const std::string& folder : settings.extension_folders) {
      if (extension_enabled(QString::fromStdString(folder)) &&
          !QString::fromStdString(folder).contains(QStringLiteral("/Extensions/"))) {
        folders.push_back(folder);
      }
    }
    return folders;
  };

  // 启动角标轮询。扩展管理里装卸扩展后要按新的 id 列表重来一遍，所以做成可
  // 重入的：列表变了才 Stop+Start，没变只是踢一轮（页面导航也走这里）。
  start_badge_watcher = [&] {
    std::vector<std::string> extension_ids_for_badges;
    std::map<std::string, std::string> side_panel_paths;
    QHash<QString, QString> id_to_folder;
    for (const std::string& folder : settings.extension_folders) {
      const QString path = QString::fromStdString(folder);
      if (!extension_enabled(path)) {
        continue;
      }
      const QString id = extension_id_for(path);
      if (id.isEmpty()) {
        continue;
      }
      extension_ids_for_badges.push_back(id.toStdString());
      side_panel_paths[id.toStdString()] =
          grancypher::FindExtensionPanelPage(path).toStdString();
      id_to_folder.insert(id, path);
    }
    if (extension_ids_for_badges.empty()) {
      if (!badge_watcher.polled_extension_ids().empty()) {
        badge_watcher.Stop();
      }
      LogApp("扩展角标：没有已装载的扩展，跳过轮询");
      return;
    }
    // 列表没变就只踢一下，不重开线程。以前每次页面加载完都 Stop+Start 一遍，
    // 等于让 UI 线程每次导航都等工作线程收尾一回，而盯的扩展一个都没变。
    if (badge_watcher.polled_extension_ids() == extension_ids_for_badges) {
      badge_watcher.KickNow();
      return;
    }
    badge_watcher.Stop();
    badge_watcher.Start(
        config.remote_debugging_port, std::move(extension_ids_for_badges),
        [this, id_to_folder](std::vector<grancypher::ExtensionBadgeInfo> badges) {
          // 回调在工作线程上：只做一次队列投递，不碰任何 Qt 控件。
          QMetaObject::invokeMethod(
              &window,
              [this, id_to_folder, badges = std::move(badges)]() mutable {
                for (const grancypher::ExtensionBadgeInfo& badge : badges) {
                  const QString id =
                      QString::fromStdString(badge.extension_id);
                  // 竖栏按钮按目录登记；id → 目录的映射由轮询启动时建好。
                  const QString folder = id_to_folder.value(id);
                  if (folder.isEmpty()) {
                    continue;
                  }
                  if (!extension_enabled(folder)) continue;
                  const QString prefix = QStringLiteral("chrome-extension://") +
                                         id + QStringLiteral("/");
                  for (const std::string& request : badge.side_panel_urls) {
                    const QString url = QString::fromStdString(request);
                    if (url.startsWith(prefix)) open_side_panel(folder, false, url);
                  }
                  grancypher::ExtensionActionButton* target =
                      extension_buttons.value(folder, nullptr);
                  if (target == nullptr) {
                    continue;
                  }
                  // 读不到 action 状态的那一路（offscreen 这类后台页）只带侧栏
                  // 请求回来，照它擦角标就等于替扩展把数字清了。留着上一次的。
                  if (!badge.answered) {
                    continue;
                  }
                  target->SetBadge(
                      QString::fromStdString(badge.text),
                      QColor(badge.red, badge.green, badge.blue));
                  // data URL 直接解成像素；SW 已经把选档、读文件、PNG 编码
                  // 都做完了，这里不碰扩展目录。
                  const std::string& url = badge.icon_data_url;
                  const size_t comma = url.find(',');
                  if (comma != std::string::npos &&
                      target->property("GrancypherActionIconData").toString().toStdString() != url) {
                    QPixmap icon;
                    if (icon.loadFromData(QByteArray::fromBase64(
                            QByteArray::fromStdString(url.substr(comma + 1))))) {
                      target->SetActionIcon(icon);
                      target->setProperty("GrancypherActionIconData", QString::fromStdString(url));
                      if (!dynamic_icon_applied.contains(folder)) {
                        dynamic_icon_applied.insert(folder);
                        LogApp("扩展动态图标已应用: " + folder.toStdString());
                      }
                    }
                  }
                }
              },
              Qt::QueuedConnection);
        }, 1000, std::move(side_panel_paths));
  };
  restart_badge_watcher = [&] {
    refresh_extension_ids();
    start_badge_watcher();
  };

  // 页面加载完成 / 页面内快捷键这两个全局入口由 WinMain 注册一次，按
  // 当前活动窗口转发（见 ShellWindow::OnMainFrameLoaded）。这里只处理
  // 「扩展早就装载过、本窗口是后开的」：把内核 id 和角标接上。
  if (s_extensions_load_started) {
    QTimer::singleShot(1500, &window, [this] { RefreshAfterExtensionLoad(); });
  }


  // ---- 老板键 ----
  //
  // 全局热键必须走 Win32 的 RegisterHotKey：QShortcut 只在本进程有焦点时
  // 生效，而老板键的意义正是「焦点在别处（游戏全屏、别的窗口）也能一键
  // 藏起来」。WM_HOTKEY 由 native event filter 接，见 global_hotkey.cc。
  //
  // 注册失败要如实报错：Ctrl+Alt+字母 这类组合常被微信/QQ/输入法抢占，
  // 静默失败会让用户以为绑上了。
  // 快捷键列表里可以有多条 BossKey 绑定，所以每个实例各注册一个热键。
  toggle_window_visibility = [&] {
    if (window.isVisible()) {
      window.hide();
      LogApp("老板键：窗口已隐藏");
    } else {
      window.show();
      window.raise();
      window.activateWindow();
      LogApp("老板键：窗口已恢复");
    }
  };
  clear_boss_hotkeys = [&] {
    for (const std::unique_ptr<grancypher::GlobalHotkey>& hotkey :
         boss_hotkeys) {
      app.removeNativeEventFilter(hotkey.get());
    }
    boss_hotkeys.clear();
  };

  apply_boss_key = [&] {
    clear_boss_hotkeys();
    // 多窗口下老板键只能注册一份（RegisterHotKey 是系统级的），交给
    // WinMain 的进程级注册器；触发时作用在当前活动窗口上。
    if (rebind_boss_keys) {
      rebind_boss_keys();
      return;
    }
    const std::vector<grancypher::ShortcutBindingEntry> bindings =
        grancypher::EffectiveShortcutBindings(settings);
    for (const grancypher::ShortcutBindingEntry& binding : bindings) {
      if (binding.action != grancypher::shortcut_actions::kBossKey ||
          binding.gesture.empty()) {
        continue;
      }
      // 全局热键只有键盘形态；鼠标手势由 WH_MOUSE_LL 负责。
      if (grancypher::IsMouseGesture(binding.gesture)) {
        LogApp("老板键不支持鼠标手势: " + binding.gesture);
        continue;
      }
      auto hotkey = std::make_unique<grancypher::GlobalHotkey>();
      app.installNativeEventFilter(hotkey.get());
      std::string hotkey_error;
      if (hotkey->Register(reinterpret_cast<HWND>(window.winId()),
                           binding.gesture, toggle_window_visibility,
                           &hotkey_error)) {
        LogApp("老板键已注册: " + binding.gesture);
        boss_hotkeys.push_back(std::move(hotkey));
      } else {
        // 注册失败要如实报错：Ctrl+Alt+字母 常被微信/QQ/输入法抢占。
        LogApp("老板键注册失败: " + hotkey_error);
        app.removeNativeEventFilter(hotkey.get());
      }
    }
  };
  apply_boss_key();

  // 焦点在输入框里（地址栏等）时快捷键不触发。见 TextInputShortcutGuard。
  shortcut_guard = std::make_unique<TextInputShortcutGuard>(&app);
  app.installEventFilter(shortcut_guard.get());

  // ---- 快捷键 ----
  //
  // 两套入口指向同一组动作：
  //   * 页面内（游戏区有焦点）→ CEF 的 OnPreKeyEvent 拦，见 cef_host.cc
  //   * 窗口内（标题栏、菜单有焦点）→ Qt 的 QShortcut
  // 少一套就会出现「在游戏里能用、点一下标题栏就失灵」。
  //
  // 每次比对都读 settings 的当前值，不缓存：设置界面改完立刻生效。
  // 绑定以 ShortcutBindings 列表为准，旧式标量由
  // EffectiveShortcutBindings 现场迁移，所以老 settings.json 也能直接用。
  run_shortcut = [&](const std::string& gesture, std::optional<POINT> pointer) -> bool {
    POINT point{};
    if (pointer) point = *pointer;
    else if (!::GetCursorPos(&point)) return false;
    int pane = 0;
    ShellWindow* target = HoveredInstance(point, &pane);
    if (!target) {
      // Consume configured page gestures even without a hover target, otherwise
      // Chromium can execute its focused-page fallback (for example F5).
      const auto pressed = grancypher::NormalizeShortcutGesture(gesture);
      if (pressed == "F12") return true;
      for (const auto& binding : grancypher::EffectiveShortcutBindings(settings))
        if (binding.gesture == pressed && binding.action != grancypher::shortcut_actions::kBossKey)
          return true;
      return false;
    }
    if (target != this) return target->run_shortcut(gesture, point);
    grancypher::ActivateShellWindow(window_id);
    switch_active_pane(pane);
    grancypher::SetShellWindowActivePane(window_id, pane);
    if (gesture.empty()) {
      return false;
    }
    const std::string pressed =
        grancypher::NormalizeShortcutGesture(gesture);
    if (pressed.empty()) {
      return false;
    }
    const std::vector<grancypher::ShortcutBindingEntry> bindings =
        grancypher::EffectiveShortcutBindings(settings);
    auto browser = grancypher::ShellWindowGameBrowser(window_id);
    for (const grancypher::ShortcutBindingEntry& binding : bindings) {
      if (binding.gesture != pressed) {
        continue;
      }
      const std::string& action = binding.action;
      if (action == grancypher::shortcut_actions::kBack) {
        grancypher::ShellNavigateHistory(window_id, -1);
        return true;
      }
      if (action == grancypher::shortcut_actions::kForward) {
        grancypher::ShellNavigateHistory(window_id, 1);
        return true;
      }
      if (action == grancypher::shortcut_actions::kReload) {
        if (browser != nullptr) {
          browser->Reload();
        }
        return true;
      }
      if (action == grancypher::shortcut_actions::kHome) {
        if (browser != nullptr) {
          browser->GetMainFrame()->LoadURL(
              settings.home_url.empty() ? kHomeUrl : settings.home_url);
        }
        return true;
      }
      if (action == grancypher::shortcut_actions::kQuickAccess) {
        if (settings.quick_access_url.empty()) {
          LogApp("速达键：还没有设置速达网址");
        } else if (browser != nullptr) {
          browser->GetMainFrame()->LoadURL(settings.quick_access_url);
        }
        return true;
      }
      if (action == grancypher::shortcut_actions::kBookmark) {
        const grancypher::Bookmark* bookmark =
            binding.bookmark_id.empty()
                ? nullptr
                : store.Find(binding.bookmark_id);
        if (bookmark != nullptr && !bookmark->is_folder &&
            !bookmark->url.empty() && browser != nullptr) {
          browser->GetMainFrame()->LoadURL(bookmark->url);
        } else if (bookmark == nullptr) {
          LogApp("书签快捷键指向的书签不存在: " + binding.bookmark_id);
        }
        return true;
      }
      // 透明度三项：整窗 alpha。「增加透明度」是往下调 alpha（旧版语义）。
      if (action == grancypher::shortcut_actions::kIncreaseOpacity ||
          action == grancypher::shortcut_actions::kDecreaseOpacity ||
          action == grancypher::shortcut_actions::kToggleTransparency) {
        // 低占用模式下整窗 alpha 混合被关掉（ApplyWindowOpacity 一律按 100%
        // 生效）。快捷键要在这里直接吞掉：让它去改存的偏好，只会得到一个屏幕
        // 不动、还把用户原来的透明度值改写的结果。
        if (grancypher::LowUsageMode()) {
          LogApp("低占用模式开启中：透明度快捷键不生效");
          return true;
        }
        double next = settings.window_opacity;
        if (action == grancypher::shortcut_actions::kIncreaseOpacity) {
          next -= 0.1;
        } else if (action == grancypher::shortcut_actions::kDecreaseOpacity) {
          next += 0.1;
        } else {
          // 切换：本来就是半透明就回 100%，否则回到上次的透明值。
          next = settings.window_opacity < 1.0
                     ? 1.0
                     : (settings.last_transparent_opacity > 0.0
                            ? settings.last_transparent_opacity
                            : 0.8);
        }
        next = grancypher::ApplyWindowOpacity(&window, next);
        if (std::abs(next - settings.window_opacity) < 0.001) {
          return true;
        }
        settings.window_opacity = next;
        // 只有真正变透明时才记「上次的透明值」，否则切换键会记住 100%。
        if (next < 1.0) {
          settings.last_transparent_opacity = next;
        }
        std::string save_error;
        if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                      &save_error)) {
          LogApp("保存配置失败: " + save_error);
        }
        LogApp("窗口不透明度: " +
               std::to_string(static_cast<int>(std::lround(next * 100.0))) +
               "%");
        return true;
      }
      // BossKey 由全局热键负责，窗口内不吞键。
    }
    // F12 不在可配置的快捷键表里——旧版它也不是用户能改的绑定，而是
    // WebView2 内置的 DevTools 快捷键（AreDevToolsEnabled=true）。放在绑定
    // 循环之后，所以谁把别的动作绑到 F12 上，那条绑定优先。
    if (pressed == "F12") {
      LogApp("开发者工具：F12 触发");
      grancypher::ToggleShellWindowDevTools(window_id);
      return true;
    }
    return false;
  };
  // 页面内快捷键的全局处理函数由 WinMain 注册一次，按活动窗口分发到
  // ShellWindow::run_shortcut（见 WinMain 末尾）。

  // 排查用：GRANCYPHER_TEST_OPACITY=Alt+9 之类时走一遍真实的快捷键分发，
  // 用于无鼠标 / 无按键注入的环境验证透明度链路。
  if (const std::string test_gesture =
          qEnvironmentVariable("GRANCYPHER_TEST_OPACITY").toStdString();
      !test_gesture.empty()) {
    QTimer::singleShot(3000, &window, [this, test_gesture] {
      LogApp("调试：模拟快捷键 " + test_gesture);
      run_shortcut(test_gesture, std::nullopt);
    });
  }

  // 排查用：GRANCYPHER_CLEAR_DATA=cache|cookies|all 时启动 4 秒后走一遍
  // 真实的清除流程（设置页按钮背后调的就是同一个函数）。
  if (const std::string clear_scope =
          qEnvironmentVariable("GRANCYPHER_CLEAR_DATA").toStdString();
      !clear_scope.empty()) {
    grancypher::BrowserDataScope scope =
        grancypher::BrowserDataScope::kCache;
    if (clear_scope == "cookies") {
      scope = grancypher::BrowserDataScope::kCookies;
    } else if (clear_scope == "all") {
      scope = grancypher::BrowserDataScope::kAll;
    }
    QTimer::singleShot(8000, &window, [scope, clear_scope] {
      LogApp("调试：清除浏览器数据 " + clear_scope);
      grancypher::ClearBrowserData(
          scope, [](bool ok, const std::string& detail) {
            LogApp(std::string("调试：清除结果 ") + (ok ? "成功" : "失败") +
                   (detail.empty() ? "" : " — " + detail));
          });
    });
  }

  // 窗口内那一套。QShortcut 只在 Qt 自己收到按键时有效，所以只覆盖
  // 非游戏区；页面内那部分由上面的 handler 负责。
  add_shortcut = [&](const std::string& binding) {
    if (binding.empty()) {
      return;
    }
    const QKeySequence sequence(QString::fromStdString(binding),
                                QKeySequence::PortableText);
    if (sequence.isEmpty()) {
      return;
    }
    auto shortcut = std::make_unique<QShortcut>(sequence, &window);
    shortcut->setContext(Qt::WindowShortcut);
    const std::string gesture = binding;
    QObject::connect(shortcut.get(), &QShortcut::activated, &window,
                     [this, gesture] { run_shortcut(gesture, std::nullopt); });
    window_shortcuts.push_back(std::move(shortcut));
  };

  // ---- 鼠标快捷键（D2）----
  //
  // 右键 / 中键 / Mouse4 / Mouse5 加修饰键。游戏区是 CEF 原生子窗口，
  // Qt 收不到这些事件，Chromium 还会把侧键当成前进/后退，所以只能走
  // WH_MOUSE_LL（见 mouse_shortcut.h）。
  //
  // 钩子只在本窗口前台、且指针落在游戏区时拦截；设置对话框在前台时自动
  // 放行，用户才能在里面录制鼠标绑定。
  std::string mouse_shortcut_error;
  if (!mouse_shortcuts.Start(
          reinterpret_cast<HWND>(window.winId()), reinterpret_cast<HWND>(split->winId()),
          [&](const std::string& gesture) {
            // 回调跑在钩子线程，不能直接碰 Qt；排队回 UI 线程再执行动作。
            POINT point{};
            ::GetCursorPos(&point);
            QMetaObject::invokeMethod(
                &window,
                [this, gesture, point] { run_shortcut(gesture, point); },
                Qt::QueuedConnection);
          },
          &mouse_shortcut_error)) {
    LogApp("鼠标快捷键监听启动失败: " + mouse_shortcut_error);
  }

  // 只有 run_shortcut 认的动作才进绑定表；老板键走全局键盘热键，
  // 不能绑定鼠标。
  refresh_mouse_shortcuts = [&] {
    const std::vector<grancypher::ShortcutBindingEntry> bindings =
        grancypher::EffectiveShortcutBindings(settings);
    std::vector<std::string> gestures;
    std::string names;
    for (const grancypher::ShortcutBindingEntry& binding : bindings) {
      if (binding.action == grancypher::shortcut_actions::kBossKey ||
          binding.gesture.empty() ||
          !grancypher::IsMouseGesture(binding.gesture)) {
        continue;
      }
      // 同一手势允许出现在多条绑定里，钩子表只登记一次。
      if (std::find(gestures.begin(), gestures.end(), binding.gesture) !=
          gestures.end()) {
        continue;
      }
      gestures.push_back(binding.gesture);
      if (!names.empty()) {
        names += ", ";
      }
      names += binding.gesture;
    }
    mouse_shortcuts.SetBindings(gestures);
    if (mouse_shortcuts.running()) {
      LogApp("鼠标快捷键绑定: " + (names.empty() ? std::string("无") : names));
    }
    // 命中自检：拿视口中心做一次 WindowFromPoint，确认钩子那套
    // 「WindowFromPoint + IsChild(视口)」真的能命中 CEF 子窗口。
    // 只在有鼠标绑定时打，平时不刷日志。
    if (!gestures.empty() && mouse_shortcuts.running()) {
      const HWND viewport_handle = viewport->native_handle();
      RECT client = {};
      ::GetClientRect(viewport_handle, &client);
      POINT center = {(client.left + client.right) / 2,
                      (client.top + client.bottom) / 2};
      ::ClientToScreen(viewport_handle, &center);
      const HWND hit = ::WindowFromPoint(center);
      const bool in_game =
          hit != nullptr &&
          (hit == viewport_handle || ::IsChild(viewport_handle, hit) != 0);
      LogApp(std::string("鼠标快捷键命中自检: ") +
             (in_game ? "游戏区 ✓" : "未命中游戏区"));
    }
  };

  rebuild_shortcuts = [&] {
    window_shortcuts.clear();
    const std::vector<grancypher::ShortcutBindingEntry> bindings =
        grancypher::EffectiveShortcutBindings(settings);
    std::vector<std::string> added;
    for (const grancypher::ShortcutBindingEntry& binding : bindings) {
      // 老板键是全局热键；鼠标手势走 WH_MOUSE_LL，都不进 QShortcut。
      if (binding.action == grancypher::shortcut_actions::kBossKey ||
          binding.gesture.empty() ||
          grancypher::IsMouseGesture(binding.gesture)) {
        continue;
      }
      // 同一手势重复绑定时 QShortcut 会进入 ambiguous 状态、谁都不触发，
      // 这里按手势去重（run_shortcut 里也是第一条匹配生效）。
      if (std::find(added.begin(), added.end(), binding.gesture) !=
          added.end()) {
        continue;
      }
      added.push_back(binding.gesture);
      add_shortcut(binding.gesture);
    }
    // F12（开发者工具）不在绑定表里，页面内那一路由 OnPreKeyEvent 转发；
    // 焦点在标题栏、菜单这些 Qt 客户区时只有 QShortcut 收得到，所以这里
    // 固定挂一条。用户已经把某个动作绑到 F12 时不能再挂第二条：同一个
    // 手势有两个 QShortcut 会进入 ambiguous 状态，两边都不触发。
    if (std::find(added.begin(), added.end(), "F12") == added.end()) {
      add_shortcut("F12");
    }
    refresh_mouse_shortcuts();
  };
  rebuild_shortcuts();

  return true;
}

// ---------------------------------------------------------------------------
// ShellWindow：多窗口协作
// ---------------------------------------------------------------------------

ShellWindow::~ShellWindow() {
  s_instances.erase(std::remove(s_instances.begin(), s_instances.end(), this),
                    s_instances.end());
}

ShellWindow* ShellWindow::HoveredInstance(POINT point, int* pane) {
  if (QApplication::activeModalWidget()) return nullptr;
  const HWND foreground = ::GetForegroundWindow();
  bool shell_foreground = false;
  for (auto* instance : s_instances)
    if (!instance->closing && foreground == reinterpret_cast<HWND>(instance->window.winId()))
      shell_foreground = true;
  // Settings, address inputs and other applications retain their own input.
  if (!shell_foreground || IsTextInputWidget(QApplication::focusWidget())) return nullptr;
  const HWND hit = ::WindowFromPoint(point);
  if (!hit) return nullptr;
  for (auto* instance : s_instances) {
    if (instance->closing || !instance->window.isVisible()) continue;
    BrowserViewport* panes[] = {instance->viewport, instance->secondary_viewport};
    for (int index = 0; index < 2; ++index) {
      if (!panes[index] || !panes[index]->isVisible()) continue;
      const HWND view = panes[index]->native_handle();
      if (hit == view || ::IsChild(view, hit)) {
        *pane = index;
        return instance;
      }
    }
  }
  return nullptr;
}

ShellWindow* ShellWindow::ActiveInstance() {
  if (s_instances.empty()) {
    return nullptr;
  }
  const grancypher::ShellWindowId active = grancypher::ActiveShellWindow();
  for (ShellWindow* instance : s_instances) {
    if (instance->window_id == active) {
      return instance;
    }
  }
  return s_instances.front();
}

ShellWindow* ShellWindow::FindInstance(grancypher::ShellWindowId window_id) {
  for (ShellWindow* instance : s_instances) {
    if (instance->window_id == window_id) {
      return instance;
    }
  }
  return nullptr;
}

void ShellWindow::OnMainFrameLoaded() {
  if (s_extensions_load_started) {
    // 网页加载完了就补一轮，不用等满一个周期：start_badge_watcher 在列表没变
    // 时只是踢一下线程（连打几轮，接住扩展随后算出的新角标），有新 id 才重开。
    // 先补一次 id——装载慢过启动定时器时，以前就是靠每次导航把晚到的 id 捡回来。
    if (refresh_extension_ids) {
      refresh_extension_ids();
    }
    if (start_badge_watcher) {
      start_badge_watcher();
    }
    return;
  }
  const std::vector<std::string> folders_to_load = enabled_extension_folders();
  if (folders_to_load.empty()) {
    return;
  }
  s_extensions_load_started = true;
  LogApp("开始加载扩展 " + std::to_string(folders_to_load.size()) + " 个");
  extension_host.LoadAsync(config.remote_debugging_port, folders_to_load);
  // 装载跑在工作线程上，结果过一会儿再取——不能在这里等，UI 线程一阻塞
  // CDP 就死锁（/json/version 要回 UI 线程收 target）。
  QTimer::singleShot(2000, &window, [this] {
    for (const grancypher::ExtensionLoadResult& result :
         extension_host.Snapshot()) {
      LogApp("扩展 " + result.folder +
             (result.ok ? " 已加载: " : " 失败: ") + result.message);
    }
  });
  // 每个窗口各有一份竖栏按钮和角标：id 拿到后各自刷新。定时器挂在自己的
  // 窗口上，窗口关掉了就不会再回调。
  auto* loaded = new QTimer(&window);
  loaded->setInterval(500);
  QObject::connect(loaded, &QTimer::timeout, &window, [this, loaded] {
    if (extension_host.running()) return;
    for (ShellWindow* target : s_instances) target->RefreshAfterExtensionLoad();
    loaded->stop();
    loaded->deleteLater();
  });
  loaded->start();
}

void ShellWindow::TrackNormalGeometry() {
  if (closing || !window.isVisible() || window.isMinimized() || window.isMaximized() ||
      window.isFullScreen()) {
    return;
  }
  // Our custom non-client area fills the native outer rect. Qt's cached frame
  // margins still describe a standard Windows frame after a native resize,
  // so frameGeometry() would lose two border widths on every restart.
  const HWND handle = reinterpret_cast<HWND>(window.winId());
  // Native size notifications can arrive before Qt updates its window state.
  if (::IsZoomed(handle) || ::IsIconic(handle)) return;
  RECT rect = {};
  MONITORINFO monitor = {};
  monitor.cbSize = sizeof(monitor);
  QScreen* screen = window.screen();
  if (screen && ::GetWindowRect(handle, &rect) &&
      ::GetMonitorInfoW(::MonitorFromWindow(handle, MONITOR_DEFAULTTONEAREST), &monitor)) {
    const double scale = std::max(1u, ::GetDpiForWindow(handle)) / 96.0;
    const QPoint origin = screen->geometry().topLeft();
    last_normal_geometry = QRect(
        origin.x() + qRound((rect.left - monitor.rcMonitor.left) / scale),
        origin.y() + qRound((rect.top - monitor.rcMonitor.top) / scale),
        qRound((rect.right - rect.left) / scale),
        qRound((rect.bottom - rect.top) / scale));
  } else {
    last_normal_geometry = window.geometry();
  }
  last_normal_geometry = without_extension_sidebar(last_normal_geometry);
}

void ShellWindow::RefreshAfterExtensionLoad() {
  // 旧版 ToolOrder / HiddenTools 存的是内核 id；装载前按钮只能按目录名
  // 登记，装载后换成真 id 让用户的排序偏好重新对上。
  if (refresh_extension_ids) {
    refresh_extension_ids();
  }
  // 管理器可能在装载完成前就被打开（启动即开、或右键「管理扩展程序…」），
  // 那时卡片和详情页里还没有内核 id；拿到 id 后补刷一次。
  if (extension_manager != nullptr) {
    extension_manager->Reload();
  }
  // 角标比图标晚一步：等扩展装载完拿到 id，再交给轮询线程。没拿到 id
  // 就说明这轮装载失败/还没开始，不启动轮询（每 3 秒的一次空 HTTP 请求
  // 没必要）。
  if (start_badge_watcher) {
    start_badge_watcher();
  }
}

void ShellWindow::BeginClose() {
  if (closing) {
    return;
  }
  // Qt may recalculate native frame margins while hiding the window. Capture
  // the visible placement before close, rather than the later teardown rect.
  TrackNormalGeometry();
  closing = true;
  LogApp("关闭外壳窗口 id=" + std::to_string(window_id));
  if (window_id != 0) {
    // 先关它的网页弹窗和副窗格，再关主窗格；销毁完成触发 primary_closed，
    // 那里再通知 WinMain 回收对象。
    grancypher::CloseShellWindow(window_id);
  } else if (notify_closed) {
    notify_closed();
  }
}

void ShellWindow::Release() {
  delete preferences_watch;
  preferences_watch = nullptr;
  // 顶层对话框必须在 ~ElaWindow 之前销毁。即使已经关闭，延迟删除也可能
  // 还没处理；留给父窗口析构会让 ~QDialog 访问正在销毁的主窗口。
  delete restart_prompt.data();
  delete settings_dialog.data();
  delete profile_manager_dialog.data();
  if (icon_manager != nullptr) {
    delete icon_manager;
    icon_manager = nullptr;
  }
  if (bookmark_manager != nullptr) {
    delete bookmark_manager;
    bookmark_manager = nullptr;
  }
  if (extension_manager != nullptr) {
    delete extension_manager;
    extension_manager = nullptr;
  }
  game_fit.Detach();
  badge_watcher.Stop();
  if (activation_notifier) activation_notifier->setEnabled(false);
  if (shortcut_guard != nullptr) {
    app.removeEventFilter(shortcut_guard.get());
    shortcut_guard.reset();
  }
  // 事件过滤器存的是裸指针，必须先摘掉再销毁。
  for (const std::unique_ptr<grancypher::GlobalHotkey>& hotkey : boss_hotkeys) {
    app.removeNativeEventFilter(hotkey.get());
  }
  boss_hotkeys.clear();
}

// 窗口几何以逻辑像素存盘，与 Build() 的 setGeometry 一致。正常态矩形在
// 关闭前由 TrackNormalGeometry 从原生外框换算；关闭、最小化和最大化期间
// 继续使用缓存，避免把临时边框尺寸或最小化坐标写回配置。
void SaveShellWindowGeometry(ShellWindow* shell,
                             grancypher::AppSettings* settings) {
  if (shell == nullptr || settings == nullptr) {
    return;
  }
  const bool maximized = shell->window.isMaximized();
  const QRect rect = shell->last_normal_geometry.isValid()
                         ? shell->last_normal_geometry
                         : shell->window.geometry();
  settings->window_x = rect.x();
  settings->window_y = rect.y();
  settings->window_width = rect.width();
  settings->window_height = rect.height();
  grancypher::LogWin("已记录窗口几何 " + std::to_string(rect.x()) + "," +
                     std::to_string(rect.y()) + " " +
                     std::to_string(rect.width()) + "x" +
                     std::to_string(rect.height()) +
                     (maximized ? " (最大化中记录，存的是还原态)" : ""));
}

// ---------------------------------------------------------------------------
// 入口
// ---------------------------------------------------------------------------

int WINAPI WinMain(HINSTANCE instance,
                   HINSTANCE previous_instance,
                   LPSTR command_line,
                   int show_command) {
  (void)previous_instance;
  (void)command_line;
  (void)show_command;

  // Native portable entry point: double-clicking the executable must keep
  // profiles, cache and crash reports beside it, without requiring a launcher.
  // Do this before CEF so all child processes inherit the same data root.
  wchar_t executable_path[32768] = {};
  const DWORD executable_length = ::GetModuleFileNameW(nullptr, executable_path, 32768);
  if (executable_length > 0 && executable_length < 32768) {
    const std::wstring executable(executable_path, executable_length);
    const auto separator = executable.find_last_of(L"\\/");
    if (separator != std::wstring::npos) {
      const std::wstring directory = executable.substr(0, separator);
      const DWORD marker = ::GetFileAttributesW((directory + L"\\portable.flag").c_str());
      if (marker != INVALID_FILE_ATTRIBUTES && !(marker & FILE_ATTRIBUTE_DIRECTORY)) {
        const std::wstring local = directory + L"\\Data";
        const std::wstring app_data = local + L"\\Grancypher";
        const std::wstring crashes = app_data + L"\\CrashReports";
        ::CreateDirectoryW(local.c_str(), nullptr);
        ::CreateDirectoryW(app_data.c_str(), nullptr);
        ::CreateDirectoryW(crashes.c_str(), nullptr);
        ::SetEnvironmentVariableW(L"LOCALAPPDATA", local.c_str());
        ::SetEnvironmentVariableW(L"BREAKPAD_DUMP_LOCATION", crashes.c_str());
        ::SetEnvironmentVariableW(L"CEF_CRASH_REPORTER_SERVER_URL", nullptr);
        ::SetCurrentDirectoryW(directory.c_str());
      }
    }
  }

  // 必须在最前面。CEF 的 renderer / GPU / utility 子进程跑的是同一个 exe，
  // 靠命令行参数区分；子进程在这里就返回，不会碰到 Qt。
  const int subprocess_exit = grancypher::RunCefSubprocess(instance);
  if (subprocess_exit >= 0) {
    return subprocess_exit;
  }

  // Qt 6 在 Windows 上自己会设 DPI 感知，但显式设成 Per-Monitor V2 更稳：
  // Chromium 也是 PMv2，两边不一致的话嵌入后的画面会被 DWM 当低 DPI 拉伸。
  ::SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  // QApplication 要 argc/argv。WinMain 只给一整行字符串，自己拆。
  int argc = 0;
  LPWSTR* argv_wide = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
  std::vector<std::string> arg_storage;
  std::vector<char*> argv;
  arg_storage.reserve(static_cast<size_t>(std::max(argc, 1)));
  argv.reserve(static_cast<size_t>(std::max(argc, 1)) + 1);
  for (int i = 0; i < argc; ++i) {
    arg_storage.push_back(Narrow(argv_wide[i]));
  }
  if (argv_wide != nullptr) {
    ::LocalFree(argv_wide);
  }
  if (arg_storage.empty()) {
    arg_storage.push_back("grancypher_host.exe");
  }
  for (std::string& item : arg_storage) {
    argv.push_back(item.data());
  }
  argv.push_back(nullptr);
  int qt_argc = static_cast<int>(arg_storage.size());

  // 迁移辅助进程不建窗口，也不需要 Qt/CEF；处理完直接退出。
  if (std::find(arg_storage.begin(), arg_storage.end(), "--migrate-data") !=
      arg_storage.end()) {
    return RunDataMigration(arg_storage);
  }

  // 进程名伪装：启用时以 chrome.exe 重新拉起自己，当前进程直接退出。
  // 必须放在 CEF 子进程检测之后——renderer / GPU / utility 子进程也会执行
  // 到这里，它们不能再拉起新进程。
  {
    std::string disguise_error;
    if (grancypher::ApplyProcessDisguiseAtStartup(arg_storage,
                                                  &disguise_error)) {
      return 0;
    }
    if (!disguise_error.empty()) {
      LogApp("进程名伪装未生效: " + disguise_error);
    }
  }

  QApplication app(qt_argc, argv.data());
  app.setApplicationName(kWindowTitle);
  // 必须在创建任何 Ela 控件之前：它要初始化 ElaApplication（字体、图标字体、
  // 主题色缓存）和全局调色板，晚一步建出来的控件会停在旧配色上。
  ElaSkybound::install(app, ElaSkybound::Mode::Dawn);
  new grancypher::WindowChromeObserver(&app);

  // 应用图标：任务栏、Alt-Tab 和标题栏（ElaAppBar 直接读 windowIcon）共用。
  const QIcon app_icon(QCoreApplication::applicationDirPath() +
                       QStringLiteral("/assets/grancypher_icon.png"));
  if (!app_icon.isNull()) {
    app.setWindowIcon(app_icon);
  }

  // 滚动条统一成 Fluent 细滑块（无箭头、槽透明）。必须放在 install 之后：
  // install 会设 Fusion 样式，晚一步挂全局表才能盖住默认画法。颜色随主题取，
  // 所以明暗切换时要重建一次——setMode 内部会发 themeModeChanged。
  //
  const auto apply_scrollbar_style = [] {
    qApp->setStyleSheet(grancypher::ui::ScrollBarStyle());
    grancypher::SetGameScrollbarTheme(grancypher::ui::Dark());
  };
  apply_scrollbar_style();
  QObject::connect(eTheme, &ElaTheme::themeModeChanged, &app,
                   [apply_scrollbar_style](ElaThemeType::ThemeMode) {
                     apply_scrollbar_style();
                   });

  // ---- 配置 ----
  //
  // 旧版把「配置身份 / 显示名 / 物理目录」三件事拆开了，见 profile_manager.h。
  // 这里负责四件事：
  //   1. 用 --profile 或上次记住的配置决定本次用哪个（E3）
  //   2. 首次运行时把旧版写在程序目录里的 settings*.json 搬过来（E7）
  //   3. 拿共享租约，让别的实例知道这个配置正在用（E4）
  //   4. 后面所有路径都从 ProfileDirectory(name) 派生（E2：每配置独立数据）
  grancypher::ProfileManager profiles(
      grancypher::ProfileManager::DefaultDataDirectory(),
      grancypher::ProfileManager::DefaultProgramDirectory());

  std::string profile_error;
  std::string profile_name =
      profiles.ResolveStartupProfile(arg_storage, &profile_error);
  if (!profile_error.empty()) {
    // 旧版对**不认识**的名字不报错（原样返回，指向一个还没创建的配置），
    // 只有名字本身非法或显示名撞车才走到这里，此时已回落到上次的配置。
    LogApp("配置参数有问题: " + profile_error);
  }
  if (profile_name.empty()) {
    profile_name = grancypher::ProfileManager::kDefaultProfile;
  }

  // 迁移旧版数据。幂等（目标已存在就什么都不做），所以每次启动都能调。
  {
    const base::FilePath migrated =
        profiles.ProfileDirectory(profile_name).AppendASCII("settings.json");
    const bool will_migrate =
        !base::PathExists(migrated) &&
        base::PathExists(profiles.LegacySettingsPath(profile_name));
    std::string migrate_error;
    if (!profiles.MigrateLegacyProfile(profile_name, &migrate_error)) {
      LogApp("迁移旧版配置失败: " + migrate_error);
    } else if (will_migrate) {
      LogApp("已迁移旧版配置: " + profile_name);
    }
  }

  // E5：完成上次登记的目录迁移。必须在所有路径派生之前做——迁移成功后
  // ProfileDirectory 就指向新位置了。拿不到独占租约（还有实例在跑）时
  // 只记日志，保留待办，下次启动继续。
  if (profiles.PendingRelocation(profile_name)) {
    std::string relocation_error;
    if (profiles.TryCompletePendingRelocation(profile_name,
                                              &relocation_error)) {
      LogApp("配置目录迁移完成: " + profile_name + " → " +
             profiles.ProfileDirectory(profile_name).AsUTF8Unsafe());
    } else {
      LogApp("配置目录迁移未完成: " + relocation_error);
    }
  }

  // E5：完成上次登记的缓存目录搬移。必须赶在拿共享租约之前——完成搬移
  // 需要独占租约；晚一步会永远失败（自己持有的共享租约挡自己）。
  if (profiles.ReadLocation(profile_name).pending_cache_source) {
    std::string cache_copy_error;
    if (profiles.TryCompletePendingCacheCopy(profile_name,
                                             &cache_copy_error)) {
      LogApp("缓存目录搬移完成: " + profile_name);
    } else {
      LogApp("缓存目录搬移未完成: " + cache_copy_error);
    }
  }

  // Explicit --profile launches must not change the user's default startup
  // choice. Only the profile manager's default action writes that selection.

  // 旧版的共享租约保留（迁移辅助进程、诊断脚本都按它判断），但真正阻止
  // 同配置双开的是下面按配置目录哈希出来的命名互斥量：CEF 的 cache_path
  // 只能被一个进程打开，第二个实例硬启动只会得到 CefInitialize 失败。
  std::unique_ptr<grancypher::ProfileLease> profile_lease =
      profiles.AcquireLease(profile_name, /*exclusive=*/false, &profile_error);
  if (profile_lease == nullptr) {
    LogApp("获取配置租约失败: " + profile_error);
  }

  const std::wstring profile_directory =
      profiles.ProfileDirectory(profile_name).value();
  // L1/L2：日志从这一刻起同时写进 profile 的 Logs/。Debug 模式由
  // debug.enabled 标记决定，所以要在读设置之前就挂上——早启动阶段的消息
  // 也要进 debug.log。运行日志开关等设置读出来后再补。
  grancypher::ConfigureHostLog(profile_directory, /*runtime_enabled=*/false);
  LogApp("当前配置: " + profile_name + " → " + Narrow(profile_directory));

  // ---- 单实例 ----
  const auto startup_notice = [&profile_directory](const char* source) {
    std::string error;
    const auto saved = grancypher::LoadSettings(
        base::FilePath(profile_directory + L"\\settings.json"), &error);
    const auto language = saved ? saved->language : grancypher::AppLanguage::kSimplifiedChinese;
    const auto message = QString::fromStdString(grancypher::Localize(source, language)).toStdWString();
    ::MessageBoxW(nullptr, message.c_str(), L"Grancypher", MB_ICONINFORMATION | MB_OK);
  };
  //
  // 同一配置由一个 CEF 进程持有。再次启动时请它打开新窗口。
  const std::wstring instance_mutex_name =
      InstanceObjectName(profile_directory, L"Instance");
  const std::wstring activate_event_name =
      InstanceObjectName(profile_directory, L"Activate");
  const std::wstring activate_ack_name =
      InstanceObjectName(profile_directory, L"ActivateAck");
  const std::wstring new_window_event_name =
      InstanceObjectName(profile_directory, L"NewWindow");
  const bool new_window_launch =
      std::find(arg_storage.begin(), arg_storage.end(), "--activate") ==
      arg_storage.end();
  // 设置里的「立即重启」带 --restart 拉起新进程。这一刻旧实例正在退出，
  // 不能走「激活旧窗口」：旧窗口一旦回应，新进程就自己退出了，重启变成
  // 什么也没发生。直接等互斥量释放，再按正常流程接手。
  const bool restart_launch =
      std::find(arg_storage.begin(), arg_storage.end(), "--restart") !=
      arg_storage.end();
  HANDLE instance_mutex =
      ::CreateMutexW(nullptr, TRUE, instance_mutex_name.c_str());
  if (instance_mutex != nullptr &&
      ::GetLastError() == ERROR_ALREADY_EXISTS) {
    if (restart_launch) {
      LogApp("重启：等待旧实例退出现有配置");
      const DWORD wait_result = ::WaitForSingleObject(instance_mutex, 15000);
      if (wait_result != WAIT_OBJECT_0 && wait_result != WAIT_ABANDONED) {
        LogApp("重启：旧实例仍未退出，放弃本次启动");
        ::CloseHandle(instance_mutex);
        startup_notice("Grancypher 旧进程还没有退出，重启没有完成。\n请稍后手动打开程序。");
        return 0;
      }
      LogApp("旧实例已退出，继续启动");
    } else {
      const std::wstring& request_name =
          new_window_launch ? new_window_event_name : activate_event_name;
      if (HANDLE event = ::OpenEventW(EVENT_MODIFY_STATE, FALSE,
                                      request_name.c_str())) {
        ::SetEvent(event);
        ::CloseHandle(event);
      }
      bool activated = false;
      if (HANDLE ack =
              ::OpenEventW(SYNCHRONIZE, FALSE, activate_ack_name.c_str())) {
        activated = ::WaitForSingleObject(ack, 700) == WAIT_OBJECT_0;
        ::CloseHandle(ack);
      }
      if (activated) {
        LogApp(new_window_launch
                   ? "同一配置已有实例在运行，已请它打开新窗口"
                   : "同一配置已有实例在运行，已把它的窗口调到前台");
        ::CloseHandle(instance_mutex);
        return 0;
      }
      // 没回应：多半是旧实例正在关闭（CEF 的关闭是异步的，要几秒）。等它
      // 把目录锁放掉再接手，而不是让用户在 1 秒后重开时看到初始化失败。
      LogApp("已有实例未响应激活，等待它退出");
      const DWORD wait_result = ::WaitForSingleObject(instance_mutex, 5000);
      if (wait_result != WAIT_OBJECT_0 && wait_result != WAIT_ABANDONED) {
        LogApp("旧实例仍未退出，放弃本次启动");
        ::CloseHandle(instance_mutex);
        startup_notice("Grancypher 正在运行，但暂时无法把窗口调到前台。\n请等它完全退出后再启动。");
        return 0;
      }
      LogApp("旧实例已退出，继续启动");
    }
  }
  HANDLE activate_event = ::CreateEventW(
      nullptr, FALSE, FALSE, activate_event_name.c_str());
  HANDLE activate_ack = ::CreateEventW(
      nullptr, FALSE, FALSE, activate_ack_name.c_str());
  HANDLE new_window_event = ::CreateEventW(
      nullptr, FALSE, FALSE, new_window_event_name.c_str());

  // 这两个路径后面还要用（设置界面写盘、书签保存），提到外面。
  const std::wstring settings_path = profile_directory + L"\\settings.json";
  const std::wstring bookmarks_path = profile_directory + L"\\bookmarks.json";
  const QString welcome_marker = QString::fromStdWString(profile_directory) +
      "/welcome-pending." + QString::fromStdString(profile_name) + ".flag";
  const bool needs_welcome = !QFileInfo::exists(QString::fromStdWString(settings_path)) ||
      QFileInfo::exists(welcome_marker) || qEnvironmentVariableIsSet("GRANCYPHER_SHOW_WELCOME");

  grancypher::AppSettings settings;
  {
    std::string load_error;
    auto loaded = grancypher::LoadSettings(base::FilePath(settings_path),
                                           &load_error);
    if (loaded.has_value()) {
      settings = std::move(*loaded);
      LogApp("已读取配置: " + Narrow(settings_path));
    } else {
      LogApp("读取配置失败，使用默认值: " + load_error);
    }
  }

  // Drop missing extension entries before creating the toolbar and manager.
  auto& folders = settings.extension_folders;
  auto& disabled = settings.disabled_extension_folders;
  const auto missing = std::remove_if(folders.begin(), folders.end(),
      [&](const std::string& folder) {
        const QFileInfo manifest(
            QDir(QString::fromStdString(folder)).filePath(QStringLiteral("manifest.json")));
        if (!folder.empty() && manifest.isFile()) return false;
        disabled.erase(std::remove(disabled.begin(), disabled.end(), folder),
                       disabled.end());
        return true;
      });
  if (missing != folders.end()) {
    folders.erase(missing, folders.end());
    std::string error;
    if (!grancypher::SaveSettings(base::FilePath(settings_path), settings, &error)) {
      LogApp("清理失效扩展后保存配置失败: " + error);
    }
  }

  // 语言要在建控件之前定下来：窗口显示时事件过滤器会按当前语言翻译，
  // 晚于 Show 再切会先闪一帧中文。
  grancypher::SetRuntimeLogEnabled(settings.runtime_log_enabled);
  grancypher::InstallUiLocalization(settings.language);
  qApp->setProperty("GrancypherHighDpiOptimization", settings.high_dpi_optimization_enabled);
  if (needs_welcome) {
    QDir().mkpath(QString::fromStdWString(profile_directory));
    QFile marker(welcome_marker);
    if (marker.open(QIODevice::WriteOnly)) { marker.write("pending"); marker.close(); }
    const bool dark = settings.color_mode == grancypher::ColorMode::kDark ||
        (settings.color_mode == grancypher::ColorMode::kSystem &&
         QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark);
    ElaSkybound::setMode(dark ? ElaSkybound::Mode::Dusk : ElaSkybound::Mode::Dawn);
    grancypher::ui::ApplyAccentColor(QString::fromStdString(settings.accent_color));
    const auto result = grancypher::ShowWelcomeWindow(nullptr, settings, profiles, profile_name, true);
    if (result != grancypher::WelcomeResult::kReady) {
      ::CloseHandle(new_window_event); ::CloseHandle(activate_ack); ::CloseHandle(activate_event);
      if (instance_mutex) ::CloseHandle(instance_mutex);
      ::CoUninitialize();
      return 0;
    }
    qApp->setProperty("GrancypherHighDpiOptimization", settings.high_dpi_optimization_enabled);
    // 新装用户刚走完引导：这一版的更新日志不再弹，后续版本更新才弹。
    settings.changelog_seen_version = grancypher::kAppVersion;
    std::string changelog_error;
    if (!grancypher::SaveSettings(base::FilePath(settings_path), settings,
                                  &changelog_error)) {
      LogApp("记录更新日志已读版本失败: " + changelog_error);
    }
  }

  // E5：缓存目录。旧版 CurrentCacheDirectory = CacheDirectory 设置，留空时
  // 用 <LocalAppData>/Grancypher/Cache；托管资源与内核磁盘缓存都放在这里，
  // 默认由所有配置共用（和旧版一致）。
  const std::wstring cache_directory =
      profiles.CacheDirectory(profile_name).value();
  LogApp("缓存目录: " + Narrow(cache_directory));

  // 托管静态资源缓存（I1-I8）的配置。根目录 = <缓存目录>/ManagedResources，
  // 与旧版 GbfResourceCacheService 的布局逐字一致，旧版缓存可以直接复用。
  // 保存设置后要重新应用，所以提成 lambda。
  auto managed_cache_config = [&] {
    grancypher::ManagedCacheConfig cache;
    cache.enabled = settings.local_cache_enabled;
    cache.memory_enabled = settings.memory_cache_enabled;
    cache.memory_limit_mib = settings.memory_cache_limit_mib;
    cache.page_prefetch_enabled = settings.page_prefetch_enabled;
    cache.dependency_prefetch_enabled = settings.dependency_prefetch_enabled;
    cache.background_paused = settings.background_cache_downloads_paused;
    cache.cache_directory = cache_directory;
    return cache;
  };
  grancypher::ConfigureManagedCache(managed_cache_config());

  // 低占用模式要赶在建窗口之前落到应用属性上：材质、整窗透明度、卡片投影和
  // 地址栏动画都读它，晚了就得把已经画好的表面再刷一遍。
  grancypher::SetLowUsageMode(settings.low_usage_mode);
  LogApp(settings.low_usage_mode
             ? "低占用模式：启用（Skybound 表面、完全不透明、无投影与显隐动画）"
             : "低占用模式：关闭");

  // 明暗模式按配置应用。之前只有设置页的下拉当场切，重启又回到 Dawn——
  // 颜色项存了却不用，看起来像「改了没生效」。必须赶在建控件之前。
  {
    bool dark = settings.color_mode == grancypher::ColorMode::kDark;
    if (settings.color_mode == grancypher::ColorMode::kSystem) {
      dark = QGuiApplication::styleHints()->colorScheme() ==
             Qt::ColorScheme::Dark;
    }
    ElaSkybound::setMode(dark ? ElaSkybound::Mode::Dusk
                              : ElaSkybound::Mode::Dawn);
  }

  // 强调色同样必须赶在建控件之前铺开：之前只在设置页构造时应用，
  // 冷启动永远显示主题默认色，看起来像「设了没存住」。
  grancypher::ui::ApplyAccentColor(
      QString::fromStdString(settings.accent_color));
  // 表面参数也先落到应用上：主窗口、设置、书签管理器、关于窗口建出来时
  // 直接按同一个模式和强度挂材质，不再只有主窗口特殊。
  grancypher::ApplyShellSurface(static_cast<int>(settings.surface_mode) + 1,
                                settings.material_strength);

  // ---- 书签 ----
  std::vector<grancypher::Bookmark> bookmarks;
  {
    std::string load_error;
    auto loaded = grancypher::LoadBookmarks(base::FilePath(bookmarks_path),
                                            &load_error);
    if (loaded.has_value()) {
      bookmarks = std::move(*loaded);
      LogApp("已读取书签 " + std::to_string(bookmarks.size()) + " 条: " +
             Narrow(bookmarks_path));
    } else if (!settings.bookmarks.empty()) {
      bookmarks = settings.bookmarks;
      LogApp("已从 settings.json 读取书签 " +
             std::to_string(bookmarks.size()) + " 条");
    }
  }

  grancypher::BookmarkStore store;
  store.Reset(bookmarks);

  // F8：扩展的 chrome.bookmarks 读的是 Chromium 原生 BookmarkModel，和
  // 宿主的 BookmarkStore 本来没有关系。CEF 没有 Bookmarks CDP 域，内核也
  // 不会在运行中重读书签文件，所以镜像必须在 CEF 初始化前落盘。
  // 运行期新增/修改的书签要下次启动才对扩展可见（旧版是逐请求转发）。
  {
    std::string native_json;
    std::string native_error;
    if (grancypher::BuildNativeBookmarkMirror(store.bookmarks(), &native_json,
                                              &native_error)) {
      const base::FilePath native_path(
          profile_directory + L"\\Default\\Bookmarks");
      // 内核可能在任意时刻读这个文件；直接 WriteFile 会留下半个 JSON。
      QSaveFile mirror(QString::fromStdWString(native_path.value()));
      const qint64 size = static_cast<qint64>(native_json.size());
      if (!base::CreateDirectory(native_path.DirName()) ||
          !mirror.open(QIODevice::WriteOnly) ||
          mirror.write(native_json.data(), size) != size || !mirror.commit()) {
        LogApp("写原生书签镜像失败: " + Narrow(native_path.value()));
      } else {
        LogApp("原生书签镜像: " + std::to_string(store.bookmarks().size()) +
               " 条 → " + Narrow(native_path.value()));
      }
    } else {
      LogApp("生成原生书签镜像失败: " + native_error);
    }
  }

  // 书签图标（文字图标 / 本地图片 / 远程图片）的绘制与缓存。
  // 放在窗口之前建：书签栏和悬浮栏都会往它上面挂「下载完了重画」的观察者。
  grancypher::BookmarkIconCache icon_cache;
  grancypher::SetBookmarkMenuIconCache(&icon_cache);

  // ---- 窗口 ----
  //
  // 扩展宿主、扩展 id 缓存、调试端口是进程级的：同一份内核、同一批扩展。
  grancypher::ExtensionHost extension_host;
  QHash<QString, QString> extension_ids;
  int extension_debug_port = 0;

  // 扩展界面页一开始加载就递一条给扩展宿主：这个扩展的后台可能已经睡了，而它
  // 睁眼的第一句就是「用户现在在看哪个网页」。轮询最快也要一秒以后才碰到它，
  // 那一拍内核答的是弹窗自己，菜单上就写「没有访问此页面的权限」。
  // 原因和两条分支见 extension_badge.h 的 EnsureExtensionUiShim。
  grancypher::SetExtensionUiPageLoadingHandler(
      [&extension_host, &extension_debug_port](const std::string& ui_page_url,
                                               const std::string&
                                                   current_page_url) {
        if (extension_debug_port <= 0) {
          return;
        }
        extension_host.ShimUiPageAsync(extension_debug_port, ui_page_url,
                                       current_page_url);
      });

  auto* shell = new ShellWindow(app, settings, store, icon_cache, profiles,
                                profile_name, extension_host, extension_ids,
                                extension_debug_port, profile_directory,
                                settings_path, bookmarks_path, app_icon,
                                activate_event, activate_ack,
                                managed_cache_config);
  shell->Build();

  // ---- CEF ----
  grancypher::SetGameFitMode(settings.game_fit_mode);
  grancypher::CefHostConfig config;
  config.locale = grancypher::AppLanguageLocale(settings.language);
  config.cache_directory = profile_directory;
  config.log_file = ExecutableDirectory() + L"cef_internal.log";
  config.home_url = settings.home_url.empty() ? kHomeUrl : settings.home_url;
  config.element_dragging_enabled = settings.element_dragging_enabled;
  config.context_menus_disabled = settings.context_menus_disabled;
  config.hide_page_scrollbars = settings.hide_page_scrollbars;
  config.no_sandbox = true;
  // 图形覆盖只在开发者模式放行；默认由内核自己选后端和适配器。
  if (settings.hardware_acceleration_enabled && settings.developer_mode)
    config.graphics_adapter_id = settings.graphics_adapter_id;
  // 消息泵交给 Qt 的定时器（见文件头）。这个开关必须保持关闭：打开后
  // CEF 换掉的泵不跑 idle work，自动填充弹层点了不生效。
  config.external_message_pump = false;
  config.remote_debugging_port = grancypher::PickFreePort();
  // 扩展管理窗口的回调在 config 建好之前就定义好了，端口从这里回填。
  extension_debug_port = config.remote_debugging_port;

  wchar_t gpu_flag[8] = {};
  const DWORD gpu_len =
      ::GetEnvironmentVariableW(L"GRANCYPHER_DISABLE_GPU", gpu_flag, 8);
  config.disable_gpu = (gpu_len > 0 && gpu_flag[0] == L'1');

  // 内核开关：代理模式（H1）、UA 覆盖（H2）、图形后端（H3）
  // 全在这里拼。判断逻辑在 core/kernel_command_line，
  // 那边有单测；这里只负责把结果喂给内核。
  //
  // --user-data-dir 不传：配置数据（Cookies / localStorage）由
  // CefSettings.cache_path 指向 profile 目录，命令行再传一份会打架。
  // --disk-cache-dir 则必须传：旧版把它指向独立的缓存目录，和配置目录分开，
  // 这样「改缓存位置」不会搬走登录状态。CefSettings.cache_path 保持 profile。
  // 图形路径记一行原文，排查卡顿时先看这里是否符合预期。
  if (!settings.hardware_acceleration_enabled) {
    LogApp("图形路径: 软件渲染（硬件加速已关闭）");
  } else if (settings.developer_mode) {
    LogApp("图形路径: 开发者模式（图形后端/显卡覆盖生效）");
  } else {
    LogApp("图形路径: 内核默认（未注入图形开关）");
  }
  {
    grancypher::KernelPaths paths;
    paths.cache_dir = base::FilePath(cache_directory);
    // UA 里要的是纯 Chrome 版本号，而 CEF_VERSION 形如
    // "156.0.14+g4fa4ab5+chromium-156.0.8078.48"，取 chromium- 之后那段。
    std::string chrome_version = CEF_VERSION;
    const size_t chromium_tag = chrome_version.find("chromium-");
    if (chromium_tag != std::string::npos) {
      chrome_version = chrome_version.substr(chromium_tag + 9);
    }
    // 排查用：GRANCYPHER_NO_KERNEL_SWITCHES=1 时跳过这些开关，
    // 只保留下面的嵌入式最小集，用来定位是哪一条导致内核起不来。
    wchar_t skip_flag[4] = {};
    if (::GetEnvironmentVariableW(L"GRANCYPHER_NO_KERNEL_SWITCHES", skip_flag,
                                  4) == 0) {
      config.extra_switches =
          grancypher::BuildKernelSwitches(settings, paths, chrome_version);
    }
    for (std::string& item : grancypher::BuildEmbeddedSwitches()) {
      config.extra_switches.push_back(std::move(item));
    }
    LogApp("内核开关 " + std::to_string(config.extra_switches.size()) + " 条");
    for (const std::string& item : config.extra_switches) {
      LogApp("  " + item);
    }
  }

  LogApp("内核数据目录: " + Narrow(profile_directory));
  LogApp("调试端口: " + std::to_string(config.remote_debugging_port));

  std::string error;
  if (!grancypher::InitializeCef(instance, config, &error)) {
    LogApp("CEF 初始化失败: " + error);
    QMessageBox::critical(nullptr, QString::fromUtf8("内核初始化失败"),
                          QString::fromStdString(error));
    return 1;
  }

  // ---- 多窗口 ----
  //
  // 每个窗口一份完整的界面和浏览器，共用同一份进程状态（设置、书签、
  // 扩展、内核）。窗口表只负责两件事：找当前活动窗口、退出时统一收尾。
  // 关掉的窗口走 notify_closed → 待回收队列，事件循环下一轮再 delete：
  // 回调正跑在内核的 OnBeforeClose 里，此时销毁 Qt 控件不安全。
  std::vector<ShellWindow*> shells{shell};
  std::vector<ShellWindow*> pending_delete;

  auto active_shell = [&]() -> ShellWindow* {
    const grancypher::ShellWindowId active = grancypher::ActiveShellWindow();
    for (ShellWindow* window : shells) {
      if (window->window_id == active) {
        return window;
      }
    }
    return shells.empty() ? nullptr : shells.front();
  };

  std::function<void()> reap_closed = [&] {
    const std::vector<ShellWindow*> doomed = std::move(pending_delete);
    pending_delete.clear();
    for (ShellWindow* window : doomed) {
      window->Release();
      delete window;
    }
  };

  auto on_window_closed = [&](ShellWindow* window) {
    auto found = std::find(shells.begin(), shells.end(), window);
    if (found != shells.end()) {
      shells.erase(found);
    }
    LogApp("外壳窗口已销毁，剩余窗口 " + std::to_string(shells.size()));
    if (shells.empty()) {
      // 最后一个窗口：趁对象还没回收，把几何记进 settings，退出保存沿用。
      SaveShellWindowGeometry(window, &settings);
    }
    pending_delete.push_back(window);
    QTimer::singleShot(0, &app, [&] {
      reap_closed();
      if (shells.empty()) app.quit();
    });
  };

  // 老板键注册窗口必须是一个 **Qt** 窗口。
  //
  // 裸的 Win32 消息窗口（CreateWindowExW(L"STATIC", HWND_MESSAGE)）能注册
  // 热键、也收得到 WM_HOTKEY，但消息不经过 Qt 的窗口过程，QAbstractNativeEventFilter
  // 看不到它——实测里热键注册成功却永远不触发。挂在一个永不显示的 Qt 顶层
  // 窗口上，WM_HOTKEY 才会按 windows_generic_MSG 进过滤器链；它比任何外壳
  // 窗口活得久，开关窗口不影响热键。
  QWidget hotkey_window;
  hotkey_window.setWindowTitle(QStringLiteral("GrancypherHotkey"));
  HWND boss_window = reinterpret_cast<HWND>(hotkey_window.winId());
  grancypher::BossVisibility boss_visibility(boss_window);
  std::vector<std::unique_ptr<grancypher::GlobalHotkey>> boss_hotkeys;
  auto rebind_boss_keys = [&] {
    for (const std::unique_ptr<grancypher::GlobalHotkey>& hotkey :
         boss_hotkeys) {
      app.removeNativeEventFilter(hotkey.get());
    }
    boss_hotkeys.clear();
    if (boss_window == nullptr) {
      LogApp("老板键：热键窗口创建失败");
      return;
    }
    const std::vector<grancypher::ShortcutBindingEntry> bindings =
        grancypher::EffectiveShortcutBindings(settings);
    for (const grancypher::ShortcutBindingEntry& binding : bindings) {
      if (binding.action != grancypher::shortcut_actions::kBossKey ||
          binding.gesture.empty()) {
        continue;
      }
      // 全局热键只有键盘形态；鼠标手势由 WH_MOUSE_LL 负责。
      if (grancypher::IsMouseGesture(binding.gesture)) {
        LogApp("老板键不支持鼠标手势: " + binding.gesture);
        continue;
      }
      auto hotkey = std::make_unique<grancypher::GlobalHotkey>();
      app.installNativeEventFilter(hotkey.get());
      std::string hotkey_error;
      if (hotkey->Register(
              boss_window, binding.gesture,
              [&] {
                boss_visibility.Toggle();
                LogApp("老板键：已切换全部程序窗口的可见性");
              },
              &hotkey_error)) {
        LogApp("老板键已注册: " + binding.gesture);
        boss_hotkeys.push_back(std::move(hotkey));
      } else {
        LogApp("老板键注册失败: " + hotkey_error);
        app.removeNativeEventFilter(hotkey.get());
      }
    }
  };

  std::function<ShellWindow*(const std::string&)> create_window = [&](const std::string& url) -> ShellWindow* {
    constexpr size_t kMaxWindows = 8;
    if (shells.size() >= kMaxWindows) {
      LogApp("窗口数量已达上限，忽略新窗口请求");
      return nullptr;
    }
    auto* window = new ShellWindow(
        app, settings, store, icon_cache, profiles, profile_name,
        extension_host, extension_ids, extension_debug_port, profile_directory,
        settings_path, bookmarks_path, app_icon, activate_event, activate_ack,
        managed_cache_config);
    window->cascade_index = static_cast<int>(shells.size());
    window->open_new_window = [&] { create_window(std::string()); };
    window->notify_closed = [&, window] { on_window_closed(window); };
    window->rebind_boss_keys = rebind_boss_keys;
    window->Build();
    shells.push_back(window);
    auto window_config = config;
    if (!url.empty()) window_config.home_url = url;
    if (!window->Start(window_config)) {
      LogApp("新窗口创建失败");
      shells.pop_back();
      window->Release();
      delete window;
      return nullptr;
    }
    window->window.raise();
    window->window.activateWindow();
    LogApp("已打开新窗口，当前窗口数 " + std::to_string(shells.size()));
    return window;
  };

  grancypher::SetBookmarkOpenHandler([&](const std::string& url, bool popup) {
    if (!grancypher::IsHttpUrl(url)) return;
    if (popup) {
      auto* owner = ShellWindow::ActiveInstance();
      if (owner) grancypher::OpenShellWindowPopup(owner->window_id, url);
    } else {
      create_window(url);
    }
  });

  shell->cascade_index = 0;
  shell->open_new_window = [&] { create_window(std::string()); };
  shell->notify_closed = [&, shell] { on_window_closed(shell); };
  shell->rebind_boss_keys = rebind_boss_keys;

  // 页面加载完成 / 页面内快捷键只能注册一次，按活动窗口转发。
  grancypher::SetMainFrameLoadedCallback([] {
    if (ShellWindow* window = ShellWindow::ActiveInstance()) {
      window->OnMainFrameLoaded();
    }
  });
  grancypher::SetKeyboardShortcutHandler([](const std::string& gesture) {
    ShellWindow* window = ShellWindow::ActiveInstance();
    return window != nullptr && window->run_shortcut &&
           window->run_shortcut(gesture, std::nullopt);
  });

  if (!shell->Start(config)) {
    shell->Release();
    delete shell;
    grancypher::ShutdownCef();
    ::CoUninitialize();
    return 1;
  }

  // 网页弹窗独立显示。主窗口隐藏时，关闭弹窗也不能让 Qt 退出应用。
  app.setQuitOnLastWindowClosed(false);
  QWinEventNotifier new_window_notifier(new_window_event);
  QObject::connect(&new_window_notifier, &QWinEventNotifier::activated, &app, [&] {
    if (shells.empty()) return;
    create_window(std::string());
    if (activate_ack) ::SetEvent(activate_ack);
  });

  // CEF 的消息泵。4ms 一次：CefDoMessageLoopWork 空闲时立刻返回，忙的时候
  // 自己会做几十毫秒的活儿，不需要我们再排队。
  QTimer pump_timer;
  grancypher::PerformanceTiming pump_dispatch("cef_pump_interval");
  grancypher::PerformanceTiming pump_work("cef_pump_work");
  grancypher::PerformanceTiming::Clock::time_point last_pump;
  pump_timer.setTimerType(Qt::PreciseTimer);
  pump_timer.setInterval(4);
  QObject::connect(&pump_timer, &QTimer::timeout, [&] {
    if (!grancypher::HostLogEnabled()) {
      last_pump = {};
      grancypher::PumpCefMessageLoop();
      return;
    }
    const auto start = grancypher::PerformanceTiming::Clock::now();
    grancypher::PumpCefMessageLoop();
    pump_work.Record(start, grancypher::PerformanceTiming::Clock::now());
    if (last_pump != grancypher::PerformanceTiming::Clock::time_point{}) {
      pump_dispatch.Record(last_pump, start);
    }
    last_pump = start;
  });
  pump_timer.start();

  // 托管缓存的后台节拍：回写落盘、预取计划、后台下载、前台忙碌窗口都在
  // 这一拍里推进。1 秒一次足够——它不做逐请求的事。
  QTimer cache_timer;
  cache_timer.setInterval(1000);
  QObject::connect(&cache_timer, &QTimer::timeout,
                   [] { grancypher::ManagedCacheTick(); });
  cache_timer.start();

  // 探针用：启动时多开一个外壳窗口，用来复现「关掉第二个窗口之后，第一个
  // 窗口再也收不到游戏尺寸上报」。只有探针会设这个变量，用户侧无感。
  if (qgetenv("GRANCYPHER_PROBE_SECOND_WINDOW") == "1") {
    create_window(std::string());
  }

  const int exit_code = app.exec();
  new_window_notifier.setEnabled(false);
  grancypher::SetExtensionUiPageLoadingHandler({});
  extension_host.Stop();

  // ---- 收尾 ----
  // 先停进程级定时器。管理器是主窗口的子对象，留给 Qt 在 ~ElaWindow 里删
  // 会崩：那时 ~QDialog 仍会走 setVisible(false) → isActiveWindow()，风格
  // 插件已经退出，用旧版二进制也能复现。趁事件循环和 QStyle 都还在，先
  // 显式删掉（ShellWindow::Release）。
  pump_timer.stop();
  pump_dispatch.Report();
  pump_work.Report();
  cache_timer.stop();

  // notify_closed 排队、但事件循环停下前来不及回收的窗口。
  reap_closed();

  // 几何取当前活动窗口：它最接近用户最后看到的样子。最后一个窗口关闭时
  // on_window_closed 已经记过一次，这里只在还有窗口时补记。
  ShellWindow* geometry_source = active_shell();

  for (ShellWindow* window : shells) {
    window->Release();
  }
  // 关浏览器是异步的，要一直泵到 OnBeforeClose 把 browser 放掉为止，
  // 否则 CefShutdown 会在还有 browser 活着的时候被调用。
  for (ShellWindow* window : shells) {
    if (window->window_id != 0 && !window->browsers_closed) {
      grancypher::CloseShellWindow(window->window_id);
    }
  }
  for (int i = 0; i < 400; ++i) {
    bool any_open = grancypher::HasPendingAuxBrowserClosures();
    for (ShellWindow* window : shells) {
      if (window->window_id != 0 && !window->browsers_closed) {
        any_open = true;
        break;
      }
    }
    if (!any_open) {
      break;
    }
    grancypher::PumpCefMessageLoop();
    ::Sleep(10);
  }
  // 泵的过程中最后一批窗口可能刚好关完（闭环回调排队待回收）。事件循环
  // 已经停了，那个 0ms 定时器不会再来，这里补收一次。
  reap_closed();
  // 缓存服务比内核先停：它会 Cancel 在途的 CefURLRequest，必须在 CEF
  // 关掉之前丢掉这些引用。
  grancypher::ShutdownManagedCache();

  // 退出保存也走一次迁移，保证磁盘上的快捷键永远是列表形态
  // （与旧版 SaveAsync → Normalize 的行为一致）。
  grancypher::MigrateLegacyShortcutBindings(&settings);
  grancypher::AppSettings saved = settings;
  if (geometry_source != nullptr) {
    SaveShellWindowGeometry(geometry_source, &saved);
  }
  {
    std::string save_error;
    if (!grancypher::SaveSettings(base::FilePath(settings_path), saved,
                                  &save_error)) {
      LogApp("保存设置失败: " + save_error);
    }
  }
  // 角标轮询线程在 CDP 结果里用 CEF 的 CefValue/CefDictionaryValue 解析，
  // 必须在 ShutdownCef 之前停掉：晚一步收尾就会撞上 CEF 的 shutdown
  // checker（STATUS_BREAKPOINT）。Release 里已经逐个停过。
  grancypher::ShutdownCef();
  for (ShellWindow* window : shells) {
    delete window;
  }
  shells.clear();
  ::CloseHandle(new_window_event);
  ::CloseHandle(activate_ack);
  ::CloseHandle(activate_event);
  if (instance_mutex != nullptr) {
    ::CloseHandle(instance_mutex);
  }

  LogApp("已退出");
  ::CoUninitialize();
  return exit_code;
}
