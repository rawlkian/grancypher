// Floating capsule address field with one go button. Bounds follow the game viewport.
#ifndef GRANCYPHER_HOST_ADDRESS_BAR_H_
#define GRANCYPHER_HOST_ADDRESS_BAR_H_

#include <functional>
#include <string>
#include <utility>

#include <QtCore/QPointer>
#include <QtGui/QColor>
#include <QtWidgets/QWidget>

#include <ElaWidgetToolsDef.h>

#include "grancypher/core/app_settings.h"
#include "grancypher/host/cef_host.h"

class QHBoxLayout;
class QParallelAnimationGroup;
class ElaIconButton;
class QLineEdit;

namespace grancypher {

// 三档高度。菜单里按这三个值来，不做连续滑杆——内嵌形态下连续值会把游戏区
// 高度带成小数，画面缩放反而更容易糊。
constexpr int kAddressBarCompact = 30;
constexpr int kAddressBarStandard = 36;
constexpr int kAddressBarRoomy = 44;

// 地址框宽度档位。0 = 自适应（撑满剩余空间）。
constexpr int kAddressBarWidthAuto = 0;
constexpr int kAddressBarWidthNarrow = 320;
constexpr int kAddressBarWidthMedium = 480;
constexpr int kAddressBarWidthWide = 640;

// 工具栏的可调项。一个结构体而不是四个独立参数：它们总是一起落盘、
// 一起回调，拆开以后每加一项都要改三处签名。
struct AddressBarOptions {
  int height = kAddressBarStandard;
  // Legacy field kept for shell_ui.json compatibility; capsule always hides navigation.
  bool navigation_visible = false;
  // 地址框最大宽度；0 = 自适应。
  int address_width = kAddressBarWidthAuto;
  // Legacy field; capsule always keeps the address input visible.
  bool address_visible = true;
};

class AddressBar : public QWidget {
 public:
  // |settings| 由调用方持有，工具栏只读（扩展目录列表、主页地址）。
  explicit AddressBar(QWidget* parent, AppSettings* settings);

  // 内核状态变了就调这个：刷新地址文字、前进/后退按钮可用性。
  //
  // 用户在输入框里有焦点时不覆盖文字——否则一边打字一边被导航事件抢走
  // 光标，根本没法输入。
  void ApplyState(const BrowserState& state);
  void SetNavigateHandler(std::function<void(const std::string&)> handler) {
    on_navigate_ = std::move(handler);
  }

  // 扩展图标已经搬到竖栏（见 host/extension_action_button.h），地址栏只负责
  // 导航和网址，不再持有扩展按钮。

  // 用户在菜单里改了选项。**形态切换由调用方做**（只有它知道布局位置和
  // 锚点），其余项本类当场生效。
  void SetOptionsChangedHandler(
      std::function<void(const AddressBarOptions&)> handler);

  // 应用一组选项。不会切换形态（那要重排布局）。
  void ApplyOptions(const AddressBarOptions& options);
  const AddressBarOptions& options() const { return options_; }

  // 高度。越界值会被夹到 [28, 56]。
  void SetBarHeight(int height);
  int bar_height() const { return options_.height; }

  // 贴到游戏视口顶部。|anchor| 是游戏区控件，工具栏宽度取它的宽度。
  // 必须在视口建好之后调用一次；不调用时工具栏保持隐藏。
  void AttachTo(QWidget* anchor);

  // 显隐。悬浮形态下带推入推出 + 淡入淡出；|animate| = false 用于启动时
  // 恢复状态（不播动画）。显隐状态以 bar_visible() 为准——隐藏动画播完
  // 窗口才真正 hide()。
  void SetBarVisible(bool visible, bool animate = true);
  bool bar_visible() const { return visible_target_; }

  // Optional external menu for height/width; no settings button on the capsule.
  // 公开出来也方便调试开关和将来的快捷键直接触发。
  void OpenOptionsMenu();

 protected:
  // 输入框拿到焦点时全选（Chrome 的行为：点一下地址栏就能整段重输）；
  // 主窗口移动 / 缩放 / 从隐藏恢复时跟住游戏区顶部。
  bool eventFilter(QObject* watched, QEvent* event) override;
  // Transparent corners and an antialiased capsule surface.
  void paintEvent(QPaintEvent* event) override;

 private:
  void BuildUi();
  void SubmitAddress();
  // 导航按钮的显隐、地址框宽度、地址框显隐。ApplyOptions 内部用。
  void ApplyAddressWidth(int width);
  // 悬浮窗口的目标几何：视口左上角 + 视口宽度。
  QRect TargetGeometry() const;
  // 把悬浮窗口对齐到锚点顶部。
  void Reposition();
  // 显隐动画：推入推出 + 淡入淡出。
  void RunVisibilityAnimation(bool visible);
  void StopVisibilityAnimation();
  void UpdateColors();
  AppSettings* settings_ = nullptr;
  QLineEdit* address_ = nullptr;
  ElaIconButton* go_ = nullptr;
  std::function<void(const AddressBarOptions&)> on_options_changed_;
  std::function<void(const std::string&)> on_navigate_;

  AddressBarOptions options_;
  QPointer<QWidget> anchor_;
  // 「想让它显示吗」——动画途中 isHidden() 不能反映这个意图。
  bool visible_target_ = true;
  QParallelAnimationGroup* visibility_animation_ = nullptr;
  // A5：窗口整体透明度的基准值。显隐动画的淡入终点、以及「恢复可见」时的
  // 完全不透明状态都用它，主窗口调到 60% 时悬浮工具栏也是 60%。
  double base_opacity_ = 1.0;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_ADDRESS_BAR_H_
