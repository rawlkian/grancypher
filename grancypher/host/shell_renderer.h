// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳的 Direct2D 渲染器。
//
// 职责边界：
//   * 只画「外壳自己的像素」——外框、标题栏、工具栏、书签栏、侧栏、游戏区底色。
//   * 不画游戏画面。游戏画面是内核子窗口，由 Chromium 自己渲染，
//     我们不碰它的像素，也不做 DWM 合成，纯 Win32 父子窗口关系。
//
// 布局结构见 shell_theme.h 顶部那张图。
//
// 素材（Grancypher Minimal）把「底板」和「图标」拆成了两套图：
//   toolbar_button.png        32x30 圆角底板（常态）
//   caption_button_hover.png  浅蓝底板（悬停）
//   icon_back.png             28x28 细线图标
// 所以按钮 = 底板九宫格 + 图标居中叠加，悬停只换底板，图标不动。
// 这比上一版「把整个按钮画进一张图」灵活得多——上一版连 hover 态都没有。
//
// 渲染目标用 ID2D1HwndRenderTarget（硬件加速，失败自动回退 WARP）。

#ifndef GRANCYPHER_HOST_SHELL_RENDERER_H_
#define GRANCYPHER_HOST_SHELL_RENDERER_H_

#include <windows.h>

#include <d2d1.h>
#include <dwrite.h>

#include <string>
#include <vector>

#include "grancypher/host/skin.h"

namespace grancypher {

// 标题栏右侧的三个窗口按钮。
enum class ShellButton {
  kNone,
  kMinimize,
  kMaximize,
  kClose,
};

// 工具栏上的按钮。名字和素材里的 icon_* 一一对应。
enum class ToolbarItem {
  kNone,
  // 导航组
  kBack,
  kForward,
  kReload,
  kHome,
  // 常用组
  kFavorite,   // icon_star
  kBookmarks,  // icon_bookmark：折叠/展开书签栏
  kSidebar,    // icon_sidebar：折叠/展开侧栏
  // 右侧组
  kMore,       // icon_more
  kPlugins,    // icon_plugins
  kSettings,   // icon_settings
  kMenu,       // icon_menu
};

// 工具栏上一个按钮的位置（DIP）。
struct ToolbarSlot {
  ToolbarItem item = ToolbarItem::kNone;
  RECT rect = {};
};

// 书签栏上的一个书签，也用于侧栏里的一行。数据由宿主从 bookmark_store 取，
// 渲染器只负责画。
struct BookmarkChip {
  std::string id;
  std::string url;
  std::wstring title;
  RECT rect = {};  // 由 UpdateLayout 填，宽度为 0 表示放不下 / 不显示
};

// 外壳布局，单位 DIP。左上角原点在客户区左上角。
struct ShellLayout {
  RECT client = {};
  RECT content = {};       // 外框内边距之内的区域
  RECT title_bar = {};
  RECT toolbar = {};
  RECT bookmark_bar = {};  // 高度为 0 表示书签栏隐藏
  RECT body = {};          // 书签栏之下、侧栏之外的全部
  RECT game = {};
  RECT sidebar = {};       // 宽度为 0 表示侧栏隐藏
  RECT sidebar_section = {};
  RECT minimize_button = {};
  RECT maximize_button = {};
  RECT close_button = {};
};

// 窗口 DPI 缩放系数（96 DPI = 1.0）。
// 渲染按 DIP 走，内核子窗口用 SetWindowPos 定位时必须换算成物理像素，
// 两边用的是同一个系数，不能各算各的。
float WindowDpiScale(HWND window);

class ShellRenderer {
 public:
  ShellRenderer() = default;
  ~ShellRenderer();

  ShellRenderer(const ShellRenderer&) = delete;
  ShellRenderer& operator=(const ShellRenderer&) = delete;

  // 创建 D2D/DWrite 工厂与文本格式。设备相关的资源懒创建。
  bool Initialize(HWND window, std::string* error);

  // 加载皮肤贴图。
  //
  // 目录里没有 skin.ini 或一张图都没解出来时返回 false，外壳继续用
  // 程序化绘制——不能因为缺皮肤就开不起来。
  bool LoadSkin(const std::wstring& directory, std::string* error);

  bool skin_loaded() const { return skin_.loaded(); }

  // 重新计算布局（客户区尺寸 / DPI / 各栏可见性变化后调用）。
  //
  // 返回的引用在下一次 UpdateLayout 之前有效。工具栏、书签项、侧栏行的
  // 矩形都在这一步算好，命中测试直接用，避免「绘制用一套算法、命中用另一套」。
  const ShellLayout& UpdateLayout();

  const ShellLayout& layout() const { return layout_; }
  const std::vector<ToolbarSlot>& toolbar_slots() const { return toolbar_slots_; }
  const std::vector<BookmarkChip>& bookmarks() const { return bookmarks_; }
  const std::vector<BookmarkChip>& sidebar_rows() const { return sidebar_rows_; }

  // 客户区尺寸变了（WM_SIZE / WM_DPICHANGED）之后调用，下一帧重建渲染目标。
  void InvalidateSize() { size_dirty_ = true; }

  void SetBookmarksVisible(bool visible);
  bool bookmarks_visible() const { return bookmarks_visible_; }
  void SetSidebarVisible(bool visible);
  bool sidebar_visible() const { return sidebar_visible_; }

  // 替换书签数据。书签栏和侧栏共用同一份，各自排版。
  void SetBookmarks(std::vector<BookmarkChip> chips);

  void SetMaximized(bool maximized) { maximized_ = maximized; }
  void SetStatusText(std::wstring text) { status_text_ = std::move(text); }

  void SetHoveredButton(ShellButton button) { hovered_button_ = button; }
  void SetPressedButton(ShellButton button) { pressed_button_ = button; }
  void SetHoveredToolbar(ToolbarItem item) { hovered_toolbar_ = item; }
  void SetPressedToolbar(ToolbarItem item) { pressed_toolbar_ = item; }
  // 书签项 / 侧栏行下标，-1 = 没有。
  void SetHoveredBookmark(int index) { hovered_bookmark_ = index; }
  void SetPressedBookmark(int index) { pressed_bookmark_ = index; }
  void SetHoveredSidebarRow(int index) { hovered_sidebar_row_ = index; }
  void SetPressedSidebarRow(int index) { pressed_sidebar_row_ = index; }

  // 命中测试，参数是客户区坐标（DIP）。
  ShellButton HitTestCaptionButton(POINT client_dip) const;
  ToolbarItem HitTestToolbar(POINT client_dip) const;
  // 返回书签下标，没命中返回 -1。
  int HitTestBookmark(POINT client_dip) const;
  int HitTestSidebarRow(POINT client_dip) const;

  // 画一帧。|scale| = 窗口 DPI / 96。
  void Paint(float scale);

 private:
  bool EnsureDeviceResources(std::string* error);
  void DiscardDeviceResources();

  void DrawFallback(float scale);
  void DrawFrame();
  void DrawTitleBar();
  void DrawToolbar();
  void DrawBookmarkBar();
  void DrawSidebar();
  void DrawStatus(float scale);

  void LayoutToolbar();
  void LayoutBookmarks();
  void LayoutSidebar();

  // 底板 + 图标。|hovered| / |pressed| 决定用哪张底板。
  void DrawIconButton(const RECT& rect, const char* icon_name, bool hovered,
                      bool pressed, bool enabled);
  // 标题栏窗口按钮：底板 + 图标，关闭按钮悬停时换成粉色底板。
  void DrawCaptionButton(ShellButton button, const RECT& rect,
                         const char* icon_name);

  // "Grancypher" 的绘制框。
  //
  // 素材预览图里标题是**居中**的（不是贴着菱形左对齐）。居中之后右侧会留下
  // 一段空白，状态文字正好放那里，所以两者必须共用同一个计算结果，
  // 各算各的迟早会撞在一起。
  D2D1_RECT_F TitleTextBox() const;

  const SkinElement* Element(const char* name) const;
  // 按元素自然尺寸画，左上角对齐 (left, top)。
  void DrawNatural(const char* name, float left, float top);
  // 按元素自然尺寸画，在 rect 内水平垂直居中。
  void DrawCentered(const char* name, const RECT& rect);
  // 按指定边长画，在 rect 内水平垂直居中。
  //
  // 素材图标是 28x28 的自然尺寸，但按钮里必须按 20（工具栏）/ 16（标题栏）
  // 画——Fluent 的留白规则是「图标四周至少留 6px」，直接用自然尺寸会顶到
  // 底板的圆角上，看起来像图标撑破了按钮。
  void DrawIconIn(const char* name, const RECT& rect, float size);

  HWND window_ = nullptr;

  ID2D1Factory* d2d_factory_ = nullptr;
  ID2D1HwndRenderTarget* target_ = nullptr;
  IDWriteFactory* dwrite_factory_ = nullptr;

  // 标题栏 "Grancypher"
  IDWriteTextFormat* title_format_ = nullptr;
  // 书签胶囊
  IDWriteTextFormat* bookmark_format_ = nullptr;
  // 侧栏小节标题
  IDWriteTextFormat* section_format_ = nullptr;
  // 侧栏列表行
  IDWriteTextFormat* row_format_ = nullptr;
  // 标题栏右侧的状态文字
  IDWriteTextFormat* status_format_ = nullptr;

  // 复用同一支纯色画刷，每次改色，避免每帧 CreateSolidColorBrush。
  ID2D1SolidColorBrush* brush_ = nullptr;

  Skin skin_;

  ShellLayout layout_ = {};
  std::vector<ToolbarSlot> toolbar_slots_;
  std::vector<BookmarkChip> bookmarks_;
  std::vector<BookmarkChip> sidebar_rows_;

  bool bookmarks_visible_ = true;
  // 侧栏默认展开：素材预览图里侧栏是设计的一部分，一上来就折叠的话
  // 用户根本不知道有这个功能。窗口太窄时 UpdateLayout 会自己收起来。
  bool sidebar_visible_ = true;
  bool size_dirty_ = true;
  bool maximized_ = false;
  ShellButton hovered_button_ = ShellButton::kNone;
  ShellButton pressed_button_ = ShellButton::kNone;
  ToolbarItem hovered_toolbar_ = ToolbarItem::kNone;
  ToolbarItem pressed_toolbar_ = ToolbarItem::kNone;
  int hovered_bookmark_ = -1;
  int pressed_bookmark_ = -1;
  int hovered_sidebar_row_ = -1;
  int pressed_sidebar_row_ = -1;
  std::wstring status_text_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SHELL_RENDERER_H_
