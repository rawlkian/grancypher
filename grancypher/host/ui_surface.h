// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳统一的「表面」画法：窗口底、卡片、分栏、投影。
//
// 为什么单独抽出来：设置、书签管理器、地址栏、竖栏各自 paintEvent 里
// 重复写一遍渐变和描边，很容易一半窗口有光影、一半是纯色。这里只放
// 画法，不放控件；配色一律从 Ela 主题取，浅色/深色不用写两套。
//
// 设计底线（来自 docs/10-rewrite-status.md 的界面约定）：
//   * 圆角和发丝边框由 Win32 圆角 + 覆盖控件统一画（见 shell_frame.h）；
//   * 渐变幅度很小，只做「上亮下暗」的环境光，不做彩色玻璃；
//   * 卡片投影很淡，暗色主题才加深，避免发灰。

#ifndef GRANCYPHER_HOST_UI_SURFACE_H_
#define GRANCYPHER_HOST_UI_SURFACE_H_

#include <algorithm>
#include <cmath>
#include <functional>
#include <algorithm>
#include <vector>

#include <QtCore/QPointer>
#include <QtCore/QString>
#include <QtGui/QColor>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPalette>
#include <QtWidgets/QAbstractScrollArea>
#include <QtWidgets/QApplication>
#include <QtWidgets/QGraphicsDropShadowEffect>
#include <QtWidgets/QFrame>
#include <QtWidgets/QWidget>

#include <ElaTheme.h>
#include <ElaSkyboundPaint.h>
#include <ElaAppBar.h>

#include "grancypher/host/low_usage.h"

namespace grancypher {
namespace ui {

inline ElaThemeType::ThemeMode Mode() {
  return eTheme->getThemeMode();
}

inline bool Dark() {
  return Mode() == ElaThemeType::Dark;
}

inline QColor Role(ElaThemeType::ThemeColor role) {
  // 不能写 ElaThemeColor(Mode(), role)：宏会把第二个参数拼成
  // ElaThemeType::role，变量名会被当成枚举名。
  return eTheme->getThemeColor(Mode(), role);
}

// ---------------------------------------------------------------------------
// 统一表面模型
// ---------------------------------------------------------------------------
//
// 整个程序只有一层「窗口表面」：标题栏、书签栏、竖栏、设置页、书签管理器
// 和关于窗口都画在它上面，不再各自铺一块颜色。纯色时由 ElaWindow /
// PaintWindowBackdrop 画同一条 WindowBase 渐变；材质生效时表面让出透明像素，
// 由 DWM 在窗口背后铺系统材质。卡片是唯一允许比表面高一层的元素。
//
// 层级 alpha 照旧版 AppearanceService.ApplyBackdrop：
//   Mica / MicaAlt：app 0、chrome 40、card 165
//   Acrylic：app 10、chrome 40、card 96
// 材质强度按 255 - (255 - base) * strength 缩放；100% 才是完整材质。
//
// 亚克力的三个数比旧版低：旧版走 WinUI 控制器，强度 100% 时 TintOpacity 是
// 0（等于不要系统着色），而公开 DWM 属性只能选材质、调不了它的默认着色，
// 那层默认着色已经在吃透明度了。照旧版的 18/75/145 再叠一层，磨砂就被压平，
// 看起来和 Skybound 没差。栏和卡片这两层各砍掉约一半。

enum class SurfaceLayer { kApp, kChrome, kCard };

inline int SurfaceDwmMode() {
  const QVariant value =
      qApp != nullptr ? qApp->property("GrancypherSurfaceMode") : QVariant();
  const int mode = value.toInt();
  return mode >= 1 && mode <= 4 ? mode : 1;
}

inline double SurfaceStrength() {
  const QVariant value =
      qApp != nullptr ? qApp->property("GrancypherMaterialStrength") : QVariant();
  const double strength = value.toDouble();
  return strength >= 0.0 && strength <= 1.0 ? strength : 1.0;
}

// 仅当这个窗口自己成功挂上系统材质时才返回 true。原生材质被拒绝
// （分层窗口 / 无框 / 旧系统）时属性为 false，画法退回不透明渐变。
inline bool MaterialActive(const QWidget* widget) {
  const QWidget* top = widget != nullptr ? widget->window() : nullptr;
  return top != nullptr &&
         top->property("GrancypherNativeBackdrop").toBool();
}

inline bool MaterialActive(QPainter& painter) {
  return MaterialActive(dynamic_cast<const QWidget*>(painter.device()));
}

inline int LayerAlpha(SurfaceLayer layer) {
  const int mode = SurfaceDwmMode();
  if (mode == 1) {
    return 255;
  }
  int base = 0;
  if (mode == 3) {  // Acrylic
    base = layer == SurfaceLayer::kApp ? 10
           : layer == SurfaceLayer::kChrome ? 40
                                            : 96;
  } else {  // Mica / MicaAlt
    base = layer == SurfaceLayer::kApp ? 0
           : layer == SurfaceLayer::kChrome ? 40
                                            : 165;
  }
  const int scaled = static_cast<int>(
      std::lround(255.0 - (255.0 - base) * SurfaceStrength()));
  return std::clamp(scaled, 0, 255);
}

// 强调色改变时不能只刷 Ela 的颜色表：QSS、QPalette 和自绘控件各自缓存了
// 颜色。这里给它们一个统一的重算入口。
//
// 钩子带 owner（QPointer）：设置窗口每次打开都会重建，用裸 this 捕获会在
// 下一次换强调色时踩到已经析构的对象。
struct AccentChangedHook {
  QPointer<QObject> owner;
  std::function<void()> apply;
};

inline std::vector<AccentChangedHook>& AccentChangedHooks() {
  static std::vector<AccentChangedHook> hooks;
  return hooks;
}

inline void AttachAccentChangedHook(QObject* owner, std::function<void()> hook) {
  if (owner == nullptr || !hook) {
    return;
  }
  AccentChangedHooks().push_back(AccentChangedHook{owner, std::move(hook)});
}

inline QColor MixColor(const QColor& base, const QColor& accent, double amount) {
  const double k = std::clamp(amount, 0.0, 1.0);
  const auto mix = [k](int from, int to) {
    return static_cast<int>(std::lround(from * (1.0 - k) + to * k));
  };
  return QColor(mix(base.red(), accent.red()), mix(base.green(), accent.green()),
                mix(base.blue(), accent.blue()), base.alpha());
}

inline double RelativeLuminance(const QColor& color) {
  const auto linear = [](double channel) {
    return channel <= 0.04045 ? channel / 12.92
                              : std::pow((channel + 0.055) / 1.055, 2.4);
  };
  return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) +
         0.0722 * linear(color.blueF());
}

inline double ContrastRatio(const QColor& a, const QColor& b) {
  const double la = RelativeLuminance(a);
  const double lb = RelativeLuminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

// 强调色直接拿来做图标墨色时，浅色主题下（例如默认浅蓝在 #ECECEC 上）
// 对比度还不到 2:1，侧栏图标会发灰看不清。这里保持色相不动，只把墨色
// 朝黑（浅底）或白（深底）压到至少 |min_contrast|:1；本来够清楚的保持原样。
inline QColor ReadableAccentInk(const QColor& accent, const QColor& background,
                                double min_contrast = 4.5) {
  if (!accent.isValid() || !background.isValid() ||
      ContrastRatio(accent, background) >= min_contrast) {
    return accent;
  }
  const QColor black(0, 0, 0, accent.alpha());
  const QColor white(255, 255, 255, accent.alpha());
  const QColor target = ContrastRatio(black, background) >=
                                ContrastRatio(white, background)
                            ? black
                            : white;
  double low = 0.0;
  double high = 1.0;
  QColor best = MixColor(accent, target, 1.0);
  for (int i = 0; i < 20; ++i) {
    const double mid = (low + high) / 2.0;
    const QColor candidate = MixColor(accent, target, mid);
    if (ContrastRatio(candidate, background) >= min_contrast) {
      best = candidate;
      high = mid;
    } else {
      low = mid;
    }
  }
  return best;
}

// 强调色接入，比例照旧版 AppearanceService.Apply：
//   * Primary 三档 = 强调色本身 / lighter(112) / darker(112)；
//   * 窗口底、中央栈底 4%，竖栏与卡片 12%，标题栏 16% 混入强调色；
//   * 悬停 / 按下在当前灰度上混 18%（浅色）或 25%（深色）。
// 只动这些角色，文字 / 边框 / 菜单保持主题原样，避免整屏发花。
// 每次都从 ElaSkybound::install 时的原始色重算，反复切换强调色不会叠加偏色。
inline void ApplyAccentColor(const QString& hex) {
  QColor accent(hex);
  if (!accent.isValid()) {
    accent = QColor(0x88, 0xAE, 0xE0);  // kDefaultAccentColor
  }
  struct Base {
    QColor window_base;
    QColor central_stack;
    QColor basic_base;
    QColor basic_base_deep;
    QColor basic_hover;
    QColor basic_press;
    QColor basic_hover_alpha;
    QColor basic_press_alpha;
  };
  const auto capture = [](ElaThemeType::ThemeMode mode) {
    return Base{eTheme->getThemeColor(mode, ElaThemeType::WindowBase),
                eTheme->getThemeColor(mode, ElaThemeType::WindowCentralStackBase),
                eTheme->getThemeColor(mode, ElaThemeType::BasicBase),
                eTheme->getThemeColor(mode, ElaThemeType::BasicBaseDeep),
                eTheme->getThemeColor(mode, ElaThemeType::BasicHover),
                eTheme->getThemeColor(mode, ElaThemeType::BasicPress),
                eTheme->getThemeColor(mode, ElaThemeType::BasicHoverAlpha),
                eTheme->getThemeColor(mode, ElaThemeType::BasicPressAlpha)};
  };
  // 第一次调用发生在建控件之前，拿到的就是 install() 写入的原始调色板。
  static const Base light_base = capture(ElaThemeType::Light);
  static const Base dark_base = capture(ElaThemeType::Dark);
  for (ElaThemeType::ThemeMode mode :
       {ElaThemeType::Light, ElaThemeType::Dark}) {
    const Base& base = mode == ElaThemeType::Light ? light_base : dark_base;
    const double hover_mix = mode == ElaThemeType::Light ? 0.18 : 0.25;
    eTheme->setThemeColor(mode, ElaThemeType::PrimaryNormal, accent);
    eTheme->setThemeColor(mode, ElaThemeType::PrimaryHover,
                          accent.lighter(112));
    eTheme->setThemeColor(mode, ElaThemeType::PrimaryPress,
                          accent.darker(112));
    eTheme->setThemeColor(mode, ElaThemeType::WindowBase,
                          MixColor(base.window_base, accent, 0.04));
    eTheme->setThemeColor(mode, ElaThemeType::WindowCentralStackBase,
                          MixColor(base.central_stack, accent, 0.04));
    eTheme->setThemeColor(mode, ElaThemeType::BasicBase,
                          MixColor(base.basic_base, accent, 0.12));
    eTheme->setThemeColor(mode, ElaThemeType::BasicBaseDeep,
                          MixColor(base.basic_base_deep, accent, 0.12));
    eTheme->setThemeColor(mode, ElaThemeType::BasicHover,
                          MixColor(base.basic_hover, accent, hover_mix));
    eTheme->setThemeColor(mode, ElaThemeType::BasicPress,
                          MixColor(base.basic_press, accent, hover_mix));
    // Ela 的图标按钮、列表项、菜单项悬停读的是 *Alpha 这两支（例如
    // ElaIconButton 的 _pLightHoverColor）。只改 BasicHover 的话，竖栏
    // 工具段这类按钮的悬停底色会一直是主题原色，不跟强调色走。
    eTheme->setThemeColor(mode, ElaThemeType::BasicHoverAlpha,
                          MixColor(base.basic_hover_alpha, accent, hover_mix));
    eTheme->setThemeColor(mode, ElaThemeType::BasicPressAlpha,
                          MixColor(base.basic_press_alpha, accent, hover_mix));
  }
  QApplication* app = qobject_cast<QApplication*>(QApplication::instance());
  if (app != nullptr) {
    // 标题栏颜色写死在 vendor 里，用一个应用级属性传过去（ElaAppBar 读）。
    app->setProperty("GrancypherAccentColor", accent);
    // 调色板也得跟着重算：选中文字、输入框高亮、原生控件（消息框、菜单的
    // 文字选择）读的是 QPalette，不会跟 Ela 的颜色表走。
    QPalette palette = app->palette();
    palette.setColor(QPalette::Window, Role(ElaThemeType::WindowBase));
    palette.setColor(QPalette::Base, Role(ElaThemeType::BasicBase));
    palette.setColor(QPalette::Button, Role(ElaThemeType::BasicBase));
    palette.setColor(QPalette::WindowText, Role(ElaThemeType::BasicText));
    palette.setColor(QPalette::Text, Role(ElaThemeType::BasicText));
    palette.setColor(QPalette::ButtonText, Role(ElaThemeType::BasicText));
    palette.setColor(QPalette::PlaceholderText,
                     Role(ElaThemeType::BasicTextNoFocus));
    palette.setColor(QPalette::Highlight, Role(ElaThemeType::PrimaryNormal));
    palette.setColor(QPalette::HighlightedText,
                     Role(ElaThemeType::BasicTextInvert));
    palette.setColor(QPalette::Disabled, QPalette::WindowText,
                     Role(ElaThemeType::BasicTextDisable));
    palette.setColor(QPalette::Disabled, QPalette::Text,
                     Role(ElaThemeType::BasicTextDisable));
    palette.setColor(QPalette::Disabled, QPalette::ButtonText,
                     Role(ElaThemeType::BasicTextDisable));
    app->setPalette(palette);
    for (QWidget* widget : QApplication::allWidgets()) {
      if (widget == nullptr) {
        continue;
      }
      // 标题栏的图标和标题文字是 ElaAppBar 内部控件，宿主只能通过它自己的
      // 入口重刷；普通控件 update() 即可。
      if (auto* app_bar = qobject_cast<ElaAppBar*>(widget)) {
        app_bar->refreshGrancypherAccent();
      }
      widget->update();
    }
  }
  // 自绘 / 缓存了 QSS 的控件各自重算颜色（列表悬停色、菜单皮肤、地址栏）。
  std::vector<AccentChangedHook>& hooks = AccentChangedHooks();
  for (size_t index = 0; index < hooks.size();) {
    if (hooks[index].owner.isNull()) {
      hooks.erase(hooks.begin() + static_cast<std::ptrdiff_t>(index));
      continue;
    }
    hooks[index].apply();
    ++index;
  }

  // 明暗切换后角色是一整套新颜色，调色板和 QSS 都得按新模式重算一次。
  // 只挂一次，热路径上不重复 connect。
  static bool theme_hooked = false;
  static QString last_accent = accent.name();
  last_accent = accent.name();
  if (!theme_hooked && QApplication::instance() != nullptr) {
    theme_hooked = true;
    QObject::connect(
        eTheme, &ElaTheme::themeModeChanged, QApplication::instance(),
        [](ElaThemeType::ThemeMode) { ApplyAccentColor(last_accent); });
  }
}

// 窗口底色。纯色时和 ElaWindow 用同一条渐变（上亮 3%），保证主窗口和
// 设置 / 书签管理器 / 关于窗口是同一块表面；材质生效时只留一层很淡的
// 主题色，其余像素交给 DWM 的系统材质。
inline void PaintWindowBackdrop(QPainter& painter, const QRect& rect) {
  if (MaterialActive(painter)) {
    // 背板必须显式清成透明：透明窗口的 backing store 会留着上一帧像素，
    // 不清的话拖动窗口会拖出一条残影。
    painter.save();
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillRect(rect, Qt::transparent);
    painter.restore();
    const int alpha = LayerAlpha(SurfaceLayer::kApp);
    if (alpha > 0) {
      QColor tint = Role(ElaThemeType::WindowBase);
      tint.setAlpha(alpha);
      painter.fillRect(rect, tint);
    }
    return;
  }
  const QColor base = Role(ElaThemeType::WindowBase);
  QLinearGradient gradient(rect.topLeft(), rect.bottomLeft());
  gradient.setColorAt(0.0, base.lighter(103));
  gradient.setColorAt(1.0, base);
  painter.fillRect(rect, gradient);
}

// 栏（标题栏下的一条工具区 / 竖栏 / 书签栏）。不再自己铺底色：所有这些
// 栏目都应该和窗口是同一块表面，铺色会让侧栏和标题栏之间出现一条色差。
inline void PaintBar(QPainter& painter, const QRect& rect, bool bottom_line) {
  if (!bottom_line) {
    return;
  }
  QColor line = Role(ElaThemeType::BasicBorder);
  line.setAlpha(Dark() ? 120 : 70);
  painter.setPen(line);
  painter.drawLine(rect.left(), rect.bottom(), rect.right(), rect.bottom());
}

// 卡片。表面上的唯一一层「抬起来」的元素：纯色主题用 Skybound surface
// （自带内侧高光），材质生效时用半透明的卡片层，让底下的系统材质透出来。
//
// context 给挂了投影的控件用：QGraphicsEffect 会把控件先画进 pixmap，
// 那时 painter.device() 已经不是控件，查不到材质状态，只能由调用方把
// this 传进来。
inline void PaintCard(QPainter& painter, const QRectF& rect,
                      qreal radius = 10.0, const QWidget* context = nullptr) {
  QColor border = Role(ElaThemeType::BasicBorder);
  border.setAlpha(Dark() ? 170 : 120);
  const bool material =
      context != nullptr ? MaterialActive(context) : MaterialActive(painter);
  if (!material) {
    ElaSkyboundPaint::surface(painter, rect,
                              Role(ElaThemeType::BasicBase), border, radius);
    return;
  }
  QColor fill = Role(ElaThemeType::BasicBase);
  fill.setAlpha(LayerAlpha(SurfaceLayer::kCard));
  painter.save();
  painter.setRenderHint(QPainter::Antialiasing);
  painter.setPen(QPen(border, 1));
  painter.setBrush(fill);
  painter.drawRoundedRect(rect, radius, radius);
  painter.setPen(QPen(QColor(255, 255, 255, Dark() ? 18 : 90), 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawRoundedRect(rect.adjusted(1, 1, -1, -1),
                          std::max(0.0, radius - 1.0),
                          std::max(0.0, radius - 1.0));
  painter.restore();
}

// 给卡片挂一层很淡的投影，并按低占用模式挂/摘。
//
// 投影不是免费的：QGraphicsEffect 会把控件先画进一张中间 pixmap，再做一次
// 20px 高斯模糊——那张 pixmap 和模糊结果都占内存，控件每重画一次都要重来。
// 设置窗口一屏十来张卡片，这是外壳里最贵的一笔自绘。低占用模式要把它摘掉，
// 摘掉之后还得能装回去，所以登记一份控件表，两个方向都由表驱动。
inline std::vector<QPointer<QWidget>>& CardShadowWidgets() {
  static std::vector<QPointer<QWidget>> widgets;
  return widgets;
}

inline QColor CardShadowColor() {
  return Dark() ? QColor(0, 0, 0, 110) : QColor(44, 67, 81, 26);
}

// effect 会被摘掉重建，所以颜色只按「此刻挂在控件上的那个」来查，
// 不在闭包里攥着裸指针。
inline void ApplyCardShadowColor(QWidget* widget) {
  if (widget == nullptr) {
    return;
  }
  if (auto* effect =
          qobject_cast<QGraphicsDropShadowEffect*>(widget->graphicsEffect())) {
    effect->setColor(CardShadowColor());
  }
}

inline void SetCardShadow(QWidget* widget, bool enabled) {
  if (widget == nullptr) {
    return;
  }
  QGraphicsEffect* current = widget->graphicsEffect();
  if (enabled) {
    if (current != nullptr) {
      return;
    }
    auto* effect = new QGraphicsDropShadowEffect(widget);
    effect->setBlurRadius(20);
    effect->setOffset(0, 3);
    effect->setColor(CardShadowColor());
    widget->setGraphicsEffect(effect);
    return;
  }
  if (current == nullptr) {
    return;
  }
  // setGraphicsEffect(nullptr) 会**当场** delete 掉原来那个 effect（6.8 实测：
  // 摘一屏投影的那次调用里就打出 6 条析构日志）。所以这里不能再攥着 current
  // 做任何事——用它构造 QPointer 或 deleteLater 都是读已释放的内存，之前
  // 「兜一层再 deleteLater」正是这么把进程打崩的（0xc0000005）。
  widget->setGraphicsEffect(nullptr);
}

inline void AttachCardShadow(QWidget* widget) {
  if (widget == nullptr) {
    return;
  }
  std::vector<QPointer<QWidget>>& widgets = CardShadowWidgets();
  const bool known = std::any_of(widgets.begin(), widgets.end(),
                                 [widget](const QPointer<QWidget>& tracked) {
                                   return tracked.data() == widget;
                                 });
  if (!known) {
    widgets.emplace_back(widget);
    QObject::connect(eTheme, &ElaTheme::themeModeChanged, widget,
                     [widget](ElaThemeType::ThemeMode) {
                       ApplyCardShadowColor(widget);
                     });
  }
  SetCardShadow(widget, !LowUsageMode());
}

// 模式切换后刷新所有已经建好的卡片（「应用」按钮那条路径）。新窗口不用管：
// AttachCardShadow 建的时候就按当前模式决定挂不挂。
inline void RefreshCardShadows() {
  std::vector<QPointer<QWidget>>& widgets = CardShadowWidgets();
  const bool enabled = !LowUsageMode();
  for (size_t index = 0; index < widgets.size();) {
    QWidget* widget = widgets[index].data();
    if (widget == nullptr) {
      widgets.erase(widgets.begin() + static_cast<ptrdiff_t>(index));
      continue;
    }
    SetCardShadow(widget, enabled);
    ++index;
  }
}

// 滚动条：细滑块、无箭头、轨道透明。
//
// 为什么不再用 Qt 默认画法：Fusion 给滚动条画了上下箭头和方角轨道，和上面
// 这套「薄描边 + 圆角卡片」放一起像两个时代的程序。这里用 QSS 统一成
// Fluent 的细滑块（12px 槽、6px 滑块、3 圆角），颜色从主题取；明暗切换时
// 由 qt_main.cc 里 themeModeChanged 的 lambda 重建一次。
//
// 只写 QScrollBar 选择器，不碰其它控件——避免全局样式表把 Ela 自己的
// 按控件 QSS 盖掉。
inline QString ScrollBarStyle() {
  const auto tint = [](const QColor& color, int alpha) {
    QColor mixed = color;
    mixed.setAlpha(alpha);
    return mixed.name(QColor::HexArgb);
  };
  const QString handle =
      tint(Role(ElaThemeType::BasicBaseLine), Dark() ? 135 : 150);
  const QString hover =
      tint(Role(ElaThemeType::BasicBorderHover), Dark() ? 170 : 200);
  const QString press =
      tint(Role(ElaThemeType::PrimaryNormal), Dark() ? 200 : 220);
  return QString(
             "QScrollBar:vertical{background:transparent;width:12px;"
             "margin:2px 0 2px 0;}"
             "QScrollBar::handle:vertical{background:%1;min-height:36px;"
             "border-radius:3px;margin:0 3px;}"
             "QScrollBar::handle:vertical:hover{background:%2;}"
             "QScrollBar::handle:vertical:pressed{background:%3;}"
             "QScrollBar::add-line:vertical,QScrollBar::sub-line:vertical{"
             "height:0;width:0;background:transparent;border:none;}"
             "QScrollBar::add-page:vertical,QScrollBar::sub-page:vertical{"
             "background:transparent;}"
             "QScrollBar:horizontal{background:transparent;height:12px;"
             "margin:0 2px 0 2px;}"
             "QScrollBar::handle:horizontal{background:%1;min-width:36px;"
             "border-radius:3px;margin:3px 0;}"
             "QScrollBar::handle:horizontal:hover{background:%2;}"
             "QScrollBar::handle:horizontal:pressed{background:%3;}"
             "QScrollBar::add-line:horizontal,QScrollBar::sub-line:horizontal{"
             "height:0;width:0;background:transparent;border:none;}"
             "QScrollBar::add-page:horizontal,QScrollBar::sub-page:horizontal{"
             "background:transparent;}")
      .arg(handle, hover, press);
}

// 让滚动区露出父亲的底色（窗口渐变），并把滚动条样式交还给 Ela。
inline void MakeScrollTransparent(QAbstractScrollArea* area) {
  if (area == nullptr) {
    return;
  }
  area->setFrameShape(QFrame::NoFrame);
  QWidget* viewport = area->viewport();
  if (viewport != nullptr) {
    viewport->setAutoFillBackground(false);
    viewport->setAttribute(Qt::WA_TranslucentBackground, true);
  }
  area->setStyleSheet(
      "QScrollArea{background:transparent;border:none;}"
      "QScrollArea > QWidget > QWidget{background:transparent;}");
}

}  // namespace ui
}  // namespace grancypher

#endif  // GRANCYPHER_HOST_UI_SURFACE_H_
