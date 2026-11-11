// Copyright 2026 Grancypher. All rights reserved.
// Windows shell chrome and non-layered Qt/CEF backdrop controller.
#ifndef GRANCYPHER_HOST_NATIVE_BACKDROP_PROBE_H_
#define GRANCYPHER_HOST_NATIVE_BACKDROP_PROBE_H_

#include <windows.h>
#include <dwmapi.h>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <vector>
#include <QtCore/QPointer>
#include <QtCore/QByteArray>
#include <QtCore/QAbstractNativeEventFilter>
#include <QtCore/QTimer>
#include <QtGui/QWindow>
#include <QtWidgets/QApplication>
#include <QtWidgets/QWidget>
#include <ElaTheme.h>
#include "grancypher/host/host_log.h"
#include "grancypher/host/low_usage.h"
#include "grancypher/host/maximize_bounds.h"
#include "grancypher/host/shell_frame.h"

namespace grancypher {

struct ShellSurfaceChangedHook {
  QPointer<QObject> owner;
  std::function<void()> apply;
};
inline std::vector<ShellSurfaceChangedHook>& ShellSurfaceChangedHooks() {
  static std::vector<ShellSurfaceChangedHook> hooks;
  return hooks;
}
inline void AttachShellSurfaceChangedHook(QObject* owner, std::function<void()> apply) {
  if (owner && apply) ShellSurfaceChangedHooks().push_back({owner, std::move(apply)});
}
inline void NotifyShellSurfaceChanged() {
  auto& hooks = ShellSurfaceChangedHooks();
  for (size_t i = 0; i < hooks.size();) {
    if (hooks[i].owner.isNull()) {
      hooks.erase(hooks.begin() + i);
      continue;
    }
    hooks[i++].apply();
  }
}

// Keep the native frame for DWM's antialiased outline, corners and shadow.
// ElaAppBar owns the client layout and hit testing, but does not paint a second
// outline over the system's frame.
inline void ApplyWindowChrome(QWidget* window) {
  const HWND hwnd = reinterpret_cast<HWND>(window->winId());
  // 原生边框样式保住了，最大化时窗口矩形也会盖到任务栏上（成因见
  // maximize_bounds.h）。每次刷新外观顺手把顶层 HWND 登记一遍，
  // Qt 重建过 HWND 的情况（WinIdChange）也走这里。
  TrackMaximizeClampWindow(window);
  const COLORREF no_border = 0xfffffffe;  // DWMWA_COLOR_NONE.
  const int rounded_corners = 2;         // DWMWCP_ROUND, system antialiasing.
  const bool dark = eTheme->getThemeMode() == ElaThemeType::Dark;
  const BOOL dark_frame = dark;
  DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(20),
                        &dark_frame, sizeof(dark_frame));
  const bool custom_frame = window->property("GrancypherCustomFrame").toBool();
  const COLORREF outline = RGB(
      eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::BasicBorderDeep).red(),
      eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::BasicBorderDeep).green(),
      eTheme->getThemeColor(eTheme->getThemeMode(), ElaThemeType::BasicBorderDeep).blue());
  if (custom_frame) {
    // The old WinUI shell keeps the system border without its caption. Let DWM
    // composite the outer contour instead of disabling non-client rendering.
    const int own_non_client = 2;  // DWMNCRP_ENABLED.
    DwmSetWindowAttribute(hwnd, static_cast<DWMWINDOWATTRIBUTE>(2),
                          &own_non_client, sizeof(own_non_client));
  }
  // Remove the actual Windows caption layer, not the Qt frame flag. Qt's
  // raster backend can still use non-layered BitBlt with WS_THICKFRAME intact.
  // Painting over a native caption (or fixing its color) hides the material.
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  if (custom_frame && (style & WS_CAPTION)) {
    SetWindowLongPtrW(hwnd, GWL_STYLE, style & ~static_cast<LONG_PTR>(WS_CAPTION));
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE |
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
  }
  // COLOR_DEFAULT lets Windows paint the active system accent across the
  // extended client frame. COLOR_NONE keeps our caption's backdrop visible.
  const COLORREF caption = custom_frame ? 0xfffffffe
      : dark ? RGB(32, 49, 61) : RGB(244, 248, 247);
  const HRESULT caption_result = DwmSetWindowAttribute(
      hwnd, static_cast<DWMWINDOWATTRIBUTE>(35), &caption, sizeof(caption));
  const HRESULT border_result = DwmSetWindowAttribute(
      hwnd, static_cast<DWMWINDOWATTRIBUTE>(34),
      custom_frame ? &outline : &no_border, sizeof(COLORREF));
  const HRESULT corner_result = DwmSetWindowAttribute(
      hwnd, static_cast<DWMWINDOWATTRIBUTE>(33), &rounded_corners, sizeof(rounded_corners));
  window->setProperty("GrancypherRoundedFrame", SUCCEEDED(corner_result));
  window->update();
  if (!HostLogEnabled()) return;
  char status[128];
  snprintf(status, sizeof(status), "custom-frame border=0x%08lx corners=0x%08lx",
           static_cast<unsigned long>(border_result), static_cast<unsigned long>(corner_result));
  AppendLogLine("frame", status);
  snprintf(status, sizeof(status), "rounded=1 caption=0x%08lx rgb=%06lx",
           static_cast<unsigned long>(caption_result), static_cast<unsigned long>(caption));
  AppendLogLine("frame", status);
}

inline void ApplyCustomWindowFrame(QWidget* window) {
  ApplyWindowChrome(window);
  const HWND hwnd = reinterpret_cast<HWND>(window->winId());
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
               SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                   SWP_FRAMECHANGED);
}

class NativeBackdropProbe;
inline void EnsureShellBackdrop(QWidget* window, bool test_messages = false);
inline void RefreshShellBackdrops();

// 逼 DWM 重建这块窗口的系统背景。
//
// DWM 只在窗口建立 backdrop 的那一次读材质类型（属性 38）和深浅模式
// （属性 20）；之后再改，属性读回来是新值，画面却仍是旧的那块。实测：
// 建窗时就挂 Mica 的深色表面是 (32,32,32)，运行中从纯色切到 Mica 是
// (243,243,243)——浅色材质。SWP_FRAMECHANGED、隐藏再显示都扭不出来，
// 只有把 WS_CAPTION 加上再摘掉（等价于重新建一次非客户区）才会重算。
// 用户看到的「关掉设置窗口重开才刷新」就是这个：新窗口建的时候已经是
// 新材质了。
inline void RebuildDwmBackdrop(HWND hwnd) {
  const UINT flags = SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                     SWP_FRAMECHANGED;
  const LONG_PTR style = GetWindowLongPtrW(hwnd, GWL_STYLE);
  SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_CAPTION);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, flags);
  // 第二次写要基于「此刻」的样式，只摘掉 WS_CAPTION。加样式位会让 Qt / Ela
  // 在 WM_STYLECHANGED 里自己改一遍窗口样式，拿第一次的快照回写会把它们刚
  // 设的位抹掉。
  SetWindowLongPtrW(hwnd, GWL_STYLE,
                    GetWindowLongPtrW(hwnd, GWL_STYLE) &
                        ~static_cast<LONG_PTR>(WS_CAPTION));
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, flags);
}

// 参与统一表面模型的外壳窗口：主窗口、设置、书签管理器、关于。
// 悬浮书签栏 / 地址栏 / 菜单是独立形状的轻量弹层，不挂系统材质。
inline bool HasShellChromeWindowType(QWidget* window) {
  const auto type = window->windowType();
  return type == Qt::Window || type == Qt::Dialog ||
         (type == Qt::Tool && window->property("GrancypherShellWindow").toBool());
}

inline bool IsShellWindow(QWidget* window) {
  if (window == nullptr || !window->isWindow()) {
    return false;
  }
  if (!window->property("GrancypherShellWindow").toBool()) {
    return false;
  }
  if (!HasShellChromeWindowType(window)) {
    return false;
  }
  return !window->windowFlags().testFlag(Qt::FramelessWindowHint);
}

// Apply native antialiased corners consistently to regular shell windows.
// Capsule tools and menus keep their own independently shaped surfaces.
class WindowChromeObserver : public QObject {
 public:
  explicit WindowChromeObserver(QObject* parent) : QObject(parent) {
    qApp->installEventFilter(this);
    connect(eTheme, &ElaTheme::themeModeChanged, this, [this] {
      for (auto* widget : QApplication::topLevelWidgets()) Queue(widget);
      // 明暗切换不改材质模式，但表面颜色换了；让每个外壳窗口重挂一次，
      // 同时刷新它自己的 paintEvent。
      RefreshShellBackdrops();
    });
  }
 protected:
  bool eventFilter(QObject* object, QEvent* event) override {
    if (event->type() == QEvent::Show || event->type() == QEvent::WinIdChange)
      Queue(qobject_cast<QWidget*>(object));
    return false;
  }
 private:
  void Queue(QWidget* widget) {
    if (!widget || !widget->isWindow() || !widget->isVisible()) return;
    if (!HasShellChromeWindowType(widget)) return;
    QTimer::singleShot(0, widget, [widget] {
      if (!widget->isVisible()) return;
      ApplyWindowChrome(widget);
      EnsureShellBackdrop(widget);
    });
  }
};

// WM_APP message is deliberately available only in an opted-in test instance.
// wParam: 1=None, 2=Mica, 3=Desktop Acrylic, 4=Mica Alt.
class NativeBackdropProbe : public QObject, public QAbstractNativeEventFilter {
 public:
  static constexpr UINT kSwitchMessage = WM_APP + 0x3D0;
  explicit NativeBackdropProbe(QWidget* window, int mode, bool test_messages = false)
      : QObject(window), window_(window), mode_(mode), test_messages_(test_messages) {
    module_ = LoadLibraryW(L"dwmapi.dll");
    if (module_) {
      set_ = reinterpret_cast<SetFn>(GetProcAddress(module_, "DwmSetWindowAttribute"));
      extend_ = reinterpret_cast<ExtendFn>(GetProcAddress(module_, "DwmExtendFrameIntoClientArea"));
    }
    // Qt 6.8's Windows raster path uses BitBlt for a framed top-level even
    // with an alpha surface. Ela handles NCCALCSIZE while retaining that frame.
    // Never combine this experiment with FramelessWindowHint or opacity < 1.
    window_->setAttribute(Qt::WA_TranslucentBackground);
    window_->installEventFilter(this);
    qApp->installNativeEventFilter(this);
  }
  ~NativeBackdropProbe() override {
    qApp->removeNativeEventFilter(this);
    if (module_) FreeLibrary(module_);
  }
  void SetMode(int mode) {
    if (mode < 1 || mode > 4) return;
    if (mode_ == mode && has_applied_ &&
        applied_key_ == mode * 2 + (eTheme->getThemeMode() == ElaThemeType::Dark ? 1 : 0)) return;
    mode_ = mode;
    Apply();
  }
  // 测试实例才认 WM_APP 切换消息；应用级开关让窗口在更早的
  // ApplyShellSurface 里就被登记时也能拿到同一设置。
  void SetTestMessages(bool enabled) { test_messages_ = enabled; }
  void Apply() {
    const bool dark = eTheme->getThemeMode() == ElaThemeType::Dark;
    const HWND hwnd = reinterpret_cast<HWND>(window_->winId());
    const bool theme_changed = has_applied_ &&
        (applied_key_ % 2) != (dark ? 1 : 0);
    ApplyWindowChrome(window_);
    const bool layered = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
    const bool framed = !window_->windowFlags().testFlag(Qt::FramelessWindowHint);
    HRESULT result = E_NOTIMPL;
    const bool safe = !layered && framed && set_ && extend_;
    if (safe) {
      const MARGINS margins = mode_ == 1 ? MARGINS{0, 0, 0, 0}
                                         : MARGINS{-1, -1, -1, -1};
      result = extend_(hwnd, &margins);
      if (SUCCEEDED(result)) result = set_(hwnd, 38, &mode_, sizeof(mode_));
    }
    const bool active = safe && SUCCEEDED(result) && mode_ != 1;
    if (!active && set_ && extend_) {
      const int none = 1;
      const MARGINS margins{0, 0, 0, 0};
      set_(hwnd, 38, &none, sizeof(none));
      extend_(hwnd, &margins);
    }
    // 材质或深浅模式在运行中变了：光改属性不会重画，必须让 DWM 重建背景。
    // 首帧不做（建窗时挂的材质本来就对，白白闪一下边框）。
    // 切**回**纯色同样要重建：DWM 建立 backdrop 之后不再读属性 38，只把边距
    // 归零、类型写成 None，那块已经在跑的磨砂并不会停（低占用模式要的正是
    // 让它停下来）。深浅变化则不需要：纯色时表面是 Qt 自己铺的。
    const int key = mode_ * 2 + (dark ? 1 : 0);
    const bool had_material = has_applied_ && (applied_key_ / 2) != 1;
    bool rebuilt = false;
    if (has_applied_ && key != applied_key_ && (active || had_material)) {
      RebuildDwmBackdrop(hwnd);
      rebuilt = true;
    }
    if (theme_changed) {
      // Complete the theme signal and DWM material rebuild first. Cycling the
      // immersive flag inside that callback leaves acrylic's old tint cached.
      QTimer::singleShot(50, this, [this] {
        const HWND target = reinterpret_cast<HWND>(window_->winId());
        const BOOL opposite = eTheme->getThemeMode() != ElaThemeType::Dark;
        DwmSetWindowAttribute(target, static_cast<DWMWINDOWATTRIBUTE>(20),
                              &opposite, sizeof(opposite));
        ApplyWindowChrome(window_);
        SetWindowPos(target, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE |
                         SWP_FRAMECHANGED);
        window_->update();
      });
    }
    applied_key_ = key;
    has_applied_ = true;
    window_->setProperty("GrancypherNativeBackdrop", active);
    window_->update();
    for (auto* child : window_->findChildren<QWidget*>()) child->update();
    if (!HostLogEnabled()) return;
    // 要能点名：主窗口、设置、书签管理器、网页弹窗共用这一套画法，只报
    // mode/active 分不清是哪扇被拒了材质（layered 通常来自窗口整体透明度）。
    const QByteArray label = !window_->objectName().isEmpty()
                                 ? window_->objectName().toUtf8()
                                 : QByteArray(window_->metaObject()->className());
    const QByteArray title = window_->windowTitle().toUtf8();
    char line[512];
    snprintf(line, sizeof(line),
             "hwnd=0x%llx %s title=%s mode=%d active=%d layered=%d framed=%d "
             "alpha=%d opa=%.2f hr=0x%08lx rebuild=%d",
             static_cast<unsigned long long>(
                 reinterpret_cast<uintptr_t>(hwnd)),
             label.constData(), title.constData(), mode_, active, layered, framed,
             window_->windowHandle() && window_->windowHandle()->format().hasAlpha(),
             window_->windowOpacity(), static_cast<unsigned long>(result),
             rebuilt);
    AppendLogLine("material", line);
  }
 protected:
  bool eventFilter(QObject* target, QEvent* event) override {
    if (target == window_ && (event->type() == QEvent::Show ||
                              event->type() == QEvent::WinIdChange)) Schedule();
    return false;
  }
  bool nativeEventFilter(const QByteArray&, void* message, qintptr* result) override {
    const auto* msg = static_cast<MSG*>(message);
    if (msg->hwnd != reinterpret_cast<HWND>(window_->effectiveWinId())) return false;
    if (test_messages_ && msg->message == kSwitchMessage && msg->wParam >= 1 && msg->wParam <= 4) {
      SetMode(static_cast<int>(msg->wParam));
      *result = 1;
      return true;
    }
    if (msg->message == WM_STYLECHANGED || msg->message == WM_DWMCOMPOSITIONCHANGED || msg->message == WM_THEMECHANGED ||
        msg->message == WM_SETTINGCHANGE) Schedule();
    return false;
  }
 private:
  void Schedule() {
    if (pending_) return;
    pending_ = true;
    QTimer::singleShot(0, this, [this] { pending_ = false; Apply(); });
  }
  using SetFn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
  using ExtendFn = HRESULT(WINAPI*)(HWND, const MARGINS*);
  QWidget* window_;
  int mode_;
  HMODULE module_ = nullptr;
  SetFn set_ = nullptr;
  ExtendFn extend_ = nullptr;
  bool pending_ = false;
  bool test_messages_ = false;
  // 上一次真正交给 DWM 的（材质, 深浅）组合；用它判断是否需要重建背景，
  // 也用来挡住重建自身触发的 WM_STYLECHANGED 回流。
  bool has_applied_ = false;
  int applied_key_ = 0;
};

// 应用级表面参数：模式 1/2/3/4（纯色 / Mica / 亚克力 / Mica Alt）。
// 所有外壳窗口此后都按同一个值挂 DWM 材质，不再只有主窗口特殊。
inline int ShellSurfaceMode() {
  const QVariant value = qApp != nullptr
                             ? qApp->property("GrancypherSurfaceMode")
                             : QVariant();
  const int mode = value.toInt();
  return mode >= 1 && mode <= 4 ? mode : 1;
}

inline NativeBackdropProbe* ShellBackdropProbe(QWidget* window) {
  if (window == nullptr) {
    return nullptr;
  }
  return static_cast<NativeBackdropProbe*>(
      window->property("GrancypherBackdropProbe").value<QObject*>());
}

inline bool ShellTestMessages() {
  return qApp != nullptr &&
         qApp->property("GrancypherTestMessages").toBool();
}

inline void EnsureShellBackdrop(QWidget* window, bool test_messages) {
  if (!IsShellWindow(window)) {
    return;
  }
  // 所有外壳窗口都补上和主窗口一样的圆角/发丝边框；ElaDialog 自己没有。
  EnsureShellFrame(window);
  const bool enable_messages = test_messages || ShellTestMessages();
  if (NativeBackdropProbe* probe = ShellBackdropProbe(window)) {
    probe->SetTestMessages(enable_messages);
    return;
  }
  auto* probe =
      new NativeBackdropProbe(window, ShellSurfaceMode(), enable_messages);
  window->setProperty("GrancypherBackdropProbe",
                      QVariant::fromValue<QObject*>(probe));
  // 构造函数只登记事件；立刻按当前模式挂一次，窗口显示前后表现一致。
  probe->SetMode(ShellSurfaceMode());
}

inline void RefreshShellBackdrops() {
  for (QWidget* window : QApplication::topLevelWidgets()) {
    if (!IsShellWindow(window)) {
      continue;
    }
    if (NativeBackdropProbe* probe = ShellBackdropProbe(window)) {
      // SetMode 内部会重跑 Apply，顺带重查 WS_EX_LAYERED：
      // 透明度回到 100% 之后材质能自己回来。
      probe->SetMode(ShellSurfaceMode());
    }
  }
  NotifyShellSurfaceChanged();
}

inline void ApplyShellSurface(int dwm_mode, double strength) {
  // 低占用模式：系统材质整层摘掉。写进应用级属性的也是纯色，之后新建的窗口
  // 在 EnsureShellBackdrop 里读到同一个值，不必再各自去看设置里的材质。
  if (LowUsageMode()) {
    dwm_mode = 1;
  }
  if (dwm_mode < 1 || dwm_mode > 4) {
    dwm_mode = 1;
  }
  if (!(strength >= 0.0 && strength <= 1.0)) {
    strength = 1.0;
  }
  if (qApp == nullptr) {
    return;
  }
  const bool changed = qApp->property("GrancypherSurfaceMode").toInt() != dwm_mode ||
      qApp->property("GrancypherMaterialStrength").toDouble() != strength;
  qApp->setProperty("GrancypherSurfaceMode", dwm_mode);
  qApp->setProperty("GrancypherMaterialStrength", strength);
  for (QWidget* window : QApplication::topLevelWidgets()) {
    if (!IsShellWindow(window)) {
      continue;
    }
    EnsureShellBackdrop(window);
    if (NativeBackdropProbe* probe = ShellBackdropProbe(window)) {
      probe->SetMode(dwm_mode);
    }
    if (changed) {
      window->update();
      for (QWidget* child : window->findChildren<QWidget*>()) {
        if (child->isVisible()) child->update();
      }
    }
  }
  if (changed) NotifyShellSurfaceChanged();
}
}  // namespace grancypher
#endif
