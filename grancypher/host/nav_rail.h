// Copyright 2026 Grancypher. All rights reserved.
//
// 侧栏（竖排导航栏）。
//
// ===========================================================================
// 为什么要单独一个类
// ===========================================================================
//
// 旧版 Grancypher 的竖栏不是「一列按钮」，而是**三个可调段**：
//
//     ┌──────────┐
//     │  书签段  │  常驻书签图标（BookmarkBarMode = Integrated 时）
//     ├──────────┤  ← 6px 分隔条，可以拖
//     │  工具段  │  设置、菜单、扩展按钮
//     ├──────────┤  ← 6px 分隔条，可以拖
//     │  导航段  │  后退 / 前进 / 刷新 / 主页
//     └──────────┘
//
// 段与段的上下顺序（`SidebarSectionOrder`）、每段占的高度比例
// （`SidebarSectionWeights`）、整条栏的宽度（`SidebarWidth`，按 34 为基准
// 等比缩放）都写在 settings.json 里，用户可以改。旧版实现在
// `MainWindow.Sidebar.cs` + `Services/SidebarLayoutPolicy.cs`。
//
// 这套东西塞在 qt_main.cc 里会有 400 多行，而且和 CEF 完全无关，
// 所以拆出来单独一个文件。
//
// ===========================================================================
// 布局算法
// ===========================================================================
//
// 不用 QVBoxLayout 的 stretch：Qt 的 stretch 是「先把每个控件的最小尺寸
// 给足，剩下的空间按 stretch 分」，段高不等于 weight 的比例，拖动分隔条
// 时像素位置和鼠标对不上，手感是「拖着拖着跳一下」。
//
// 这里在 resizeEvent 里手工算几何：
//   1. 可用高度 = 总高 - 上下边距 - 分隔条总高
//   2. 按 weight 分；某段分到的高度小于它的内容高度就钉在内容高度，
//      把剩下的空间按 weight 再分给其余段（最多两轮，只有三段）
//   3. 依次 setGeometry
//
// 拖动分隔条时把像素差值换算回 weight（相邻两段的 weight 之和不变），
// 再走一遍上面的算法，所以分隔条始终跟着鼠标走。

#ifndef GRANCYPHER_HOST_NAV_RAIL_H_
#define GRANCYPHER_HOST_NAV_RAIL_H_

#include <functional>
#include <map>
#include <string>
#include <vector>

#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtCore/QString>
#include <QtWidgets/QWidget>

#include <ElaWidgetToolsDef.h>

#include "grancypher/core/app_settings.h"

class ElaIconButton;

namespace grancypher {

// 侧栏按钮目录。竖栏（nav_rail.cc）和图标管理窗口都从这里取
// id、文案、图标和所属段，避免几处各维护一份字符串。
//
// 后缀约定与旧版一致：
//   navigation:xxx  导航段（后退 / 前进 / 刷新 / 主页）
//   其它            工具段（地址栏 / 扩展侧边栏 / 设置 / 菜单）
// `menu` 不在目录里：它是「更多」按钮，固定最后且不可隐藏。
struct SidebarItemInfo {
  const char* id;
  const char* label;
  SidebarSection section;
  ElaIconType::IconName icon;
};

inline constexpr char kBookmarkMenuIconId[] = "bookmarks:menu";
inline constexpr char kAddBookmarkIconId[] = "bookmarks:add";

const std::vector<SidebarItemInfo>& SidebarItemCatalog();

// 注意：这个类**故意没有 Q_OBJECT**。它不用信号槽，也不需要 tr()，
// 加了就得在 build_qt.sh 的 HOST_MOC_HEADERS 里多登记一条。真要加信号
// 再说，别为了「看起来规范」付出一个 moc 依赖。
class NavRail : public QWidget {
 public:
  explicit NavRail(QWidget* parent = nullptr);
  ~NavRail() override;

  // 往指定段加一个按钮。|id| 是写进 ToolOrder / NavigationOrder 的稳定标识；
  // |pinned_last| 的按钮（菜单）不参与排序、不能被隐藏，总是排在段末。
  // 返回的按钮已经设好 Fluent 图标、尺寸和 tooltip，调用方只需要接 clicked。
  ElaIconButton* AddButton(SidebarSection section,
                           const std::string& id,
                           ElaIconType::IconName icon,
                           const QString& tip,
                           const std::function<void()>& action,
                           bool pinned_last = false);

  // 外部建好的按钮（扩展图标要自绘图标和角标，不能用 Fluent 字体）。
  // 调用方负责点击信号；这里只做尺寸/悬停/排序登记。
  ElaIconButton* AddPreparedButton(SidebarSection section,
                                   const std::string& id,
                                   ElaIconButton* button,
                                   const QString& tip,
                                   bool pinned_last = false);

  // 竖栏按钮的像素尺寸，按 SidebarWidth 缩放。扩展按钮自己建控件时要用。
  int ButtonPixelSize() const;
  int IconPixelSize() const;

  // 改登记 id。扩展按钮先按目录名登记（扩展还没装载完时也能显示），
  // 装载后换成内核分配的真实扩展 id——旧版 ToolOrder 里存的是后者，
  // 不改过来用户的排序/隐藏设置对不上。改完调用方要重跑 ApplySettings。
  bool SetButtonId(const std::string& old_id, const std::string& new_id);

  // 移除一个按钮并销毁控件。扩展被卸载时用；布局和溢出状态会立刻重算。
  bool RemoveButton(const std::string& id);

  // 按设置重排：宽度、分段顺序、各段权重、是否允许拖动分隔条，
  // 以及工具 / 导航按钮的顺序、显隐和工具段的「更多」溢出。
  // 启动时调一次，设置界面关掉后再调一次。
  void ApplySettings(const AppSettings& settings);

  // 拖动分隔条结束后回调，把新权重交给调用方写回 settings.json。
  // 只在拖动结束时触发，拖动过程中不写盘。
  void SetWeightsChangedCallback(
      std::function<void(const std::map<SidebarSection, double>&)> callback);

  // 拖动按钮排序后回调，把「哪个按钮挪到了哪个按钮前/后」交给调用方
  // 落盘。之所以不直接给最终列表：settings.json 里可能还有旧版才认识的
  // id（accounts / split 等），在原始列表上做同样的移动才能原样保留它们。
  // |visible| 是竖栏当前能显示的完整顺序，settings 里从没写过顺序时用它做底。
  void SetOrderChangedCallback(
      std::function<void(SidebarSection, const std::vector<std::string>&,
                         const std::string&, const std::string&, bool)>
          callback);

  // 当前实际宽度（可能是缩放后的值，与 settings 里存的一致）。
  int rail_width() const { return rail_width_; }

  // 竖栏靠哪一边。只影响分隔线的位置——真正的左右重排由外层布局做
  // （见 qt_main.cc 的 apply_sidebar）。
  void SetOnLeft(bool on_left);

  // 弹出菜单贴哪一侧。竖栏在右时菜单往左弹，在左时往右弹。
  QPoint PopupAnchor(const QWidget* button, int menu_width, int menu_height = 0) const;

  // 同上，但锚点是一个全局矩形（书签段的每一行不是独立按钮）。
  QPoint PopupAnchorForRect(const QRect& global_rect, int menu_width,
                            int menu_height = 0) const;

  // 给某一段放一个自定义内容控件（书签段用）。控件会填满整段可用高度，
  // 段的最小高度取控件的 minimumSizeHint；段内不再摆图标按钮。
  void SetSectionContent(SidebarSection section, QWidget* widget);

  // 自定义内容控件被外部显隐后调用：重新判断哪些段还有内容并重新分配高度。
  void RefreshSections();

  // 工具段因高度不足被收进「更多」的按钮 id，按 ToolOrder 顺序。
  // 只包含溢出项；被 HiddenTools 隐藏的不会出现（旧版口吻：隐藏即移除）。
  std::vector<std::string> OverflowToolIds() const;

  // 取目录里的中文名；未知 id 返回 id 本身。
  QString ToolTitle(const std::string& id) const;

  // 由「更多」菜单触发：等价于点一下那个按钮。
  void ClickTool(const std::string& id);

 protected:
  void paintEvent(QPaintEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;
  // 监视按钮的按下/移动/松开，实现「直接把图标拖到新位置」。
  // 旧版是 XAML 的 CanDrag/AllowDrop（MainWindow.Tools.cs），语义一致：
  // 只在同一段内排序、SidebarLayoutLocked 时禁用、「更多」不参与。
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  class Section;
  class Divider;

  struct RailButton {
    std::string id;
    SidebarSection section = SidebarSection::kTools;
    QString title;
    ElaIconButton* button = nullptr;
    bool pinned_last = false;
  };

  Section* SectionFor(SidebarSection which) const;
  int Scaled(int base) const;
  std::vector<Section*> VisibleSections() const;
  std::vector<std::string> KnownIds(SidebarSection which) const;
  RailButton* FindButton(const std::string& id) const;
  void ApplyButtonOrder();
  void ApplyOverflow(int capacity);
  void Relayout();
  void ApplyButtonMetrics();
  // 图标颜色跟随强调色：ElaIconButton 的图标色是缓存的属性，不能靠 update()
  // 自动刷新，强调色改变时要逐个重设。
  void ApplyButtonAccent();

  void BeginDrag(Divider* divider, int global_y);
  void UpdateDrag(Divider* divider, int global_y);
  void EndDrag(Divider* divider);

  RailButton* ButtonAtGlobal(const QPoint& global) const;
  void MoveItem(SidebarSection section, const std::string& source,
                const std::string& target, bool after);

  Section* sections_[3] = {nullptr, nullptr, nullptr};
  Divider* dividers_[2] = {nullptr, nullptr};
  std::vector<RailButton> buttons_;
  std::vector<SidebarSection> order_;
  std::map<SidebarSection, double> weights_;
  std::function<void(const std::map<SidebarSection, double>&)> on_weights_;
  std::function<void(SidebarSection, const std::vector<std::string>&,
                     const std::string&, const std::string&, bool)>
      on_order_;

  std::vector<std::string> tool_order_;
  std::vector<std::string> navigation_order_;
  std::vector<std::string> hidden_tools_;
  std::vector<std::string> overflow_tools_;

  // 拖动状态。start_upper_ / start_lower_ 是按下那一刻两段的实际高度，
  // 不是权重——用像素做基准，鼠标走多少像素分隔条就走多少。
  Divider* drag_divider_ = nullptr;
  int drag_start_y_ = 0;
  int drag_start_upper_ = 0;
  int drag_start_lower_ = 0;

  // 按钮拖动状态。按下只记录候选，移动超过系统拖动阈值才算开始拖，
  // 否则普通点击会被吞掉。
  RailButton* drag_button_ = nullptr;
  QPoint drag_press_global_;
  bool drag_button_active_ = false;
  RailButton* drop_target_ = nullptr;
  bool drop_after_ = false;

  bool locked_ = false;
  bool on_left_ = false;
  int rail_width_ = 34;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_NAV_RAIL_H_
