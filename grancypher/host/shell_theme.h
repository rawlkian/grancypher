// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳的尺寸与配色。
//
// 所有尺寸单位都是 **DIP**（96 DPI 下的逻辑像素），不是物理像素。
// Direct2D 渲染目标按窗口 DPI 设好 SetDpi 后，DIP 会自动映射到物理像素；
// 内核子窗口用 SetWindowPos 定位，那里必须换算成物理像素。
//
// ===========================================================================
// 布局结构（2026-10-27 换用 Grancypher Minimal 素材）
// ===========================================================================
//
//   ┌───────────────────────────────────────────────┐  ← 2px 描边外框
//   │ ◆        Grancypher              [─] [□] [×]  │  标题栏 36
//   ├───────────────────────────────────────────────┤
//   │ [←] [→] [⟳] [⌂]   [★] [🔖] [▤]    [⋯][⊞][⚙][☰] │  工具栏 44
//   ├───────────────────────────────────────────────┤
//   │ ( 主页 ) ( 共斗 ) ( 救援 )                     │  书签栏 40（可折叠）
//   ├──────────────────────────────────┬────────────┤
//   │                                  │  侧栏      │
//   │      游戏区（CEF 子窗口）          │  书签卡片  │
//   │                                  │            │
//   └──────────────────────────────────┴────────────┘
//
// ===========================================================================
// 为什么尺寸是这些数字：Fluent 2 的栅格
// ===========================================================================
//
// 上一版是「贴着素材自然尺寸硬摆」——按钮 32x30 塞 28x28 图标（左右只剩 2px
// 余量，看起来像图标撑破了底板），工具栏 34 高、书签栏 34 高、行高 26，
// 每一处都不在同一个节奏上，整体就显得挤、碎、廉价。
//
// 这一版改用 Fluent 2 的令牌体系重排，规则只有四条：
//
//   1. **4px 基础栅格、8px 主节奏**。所有间距、行高、控件高度都取 4 的倍数，
//      重要的层级（栏高、卡片内边距）取 8 的倍数。
//   2. **控件高度分档**：32（标准）/ 36（宽松）/ 40（栏高）。不再出现
//      30、29、26 这种「量出来是多少就用多少」的数字。
//   3. **图标四周留白 ≥ 6px**。36x32 的按钮配 20x20 的图标，四周各留 8/6，
//      图标才有「浮在底板中央」的感觉，而不是塞满整个底板。
//   4. **圆角分两档**：控件 4，卡片/面板 8。胶囊形单独算（书签项）。
//
// 素材本身没变（还是 Minimal 那套贴图），变的是它们被摆放的节奏。
//
// 这个头文件只放常量，不依赖 windows.h。

#ifndef GRANCYPHER_HOST_SHELL_THEME_H_
#define GRANCYPHER_HOST_SHELL_THEME_H_

#include <cstdint>

namespace grancypher {
namespace theme {

// ---------------------------------------------------------------------------
// Fluent 2 令牌：间距 / 圆角
// ---------------------------------------------------------------------------
//
// 命名直接对应 Fluent 的 spacing scale，写布局时只用这几个，别再临时造数字。

constexpr float kSpace025 = 2.0f;   // 极小缝隙（描边内缩之类）
constexpr float kSpace1 = 4.0f;     // 紧密
constexpr float kSpace2 = 8.0f;     // 默认
constexpr float kSpace3 = 12.0f;    // 控件内边距
constexpr float kSpace4 = 16.0f;    // 分组之间
constexpr float kSpace5 = 20.0f;    // 大块留白
constexpr float kSpace6 = 24.0f;    // 面板内边距

constexpr float kRadiusControl = 4.0f;  // 按钮 / 列表项
constexpr float kRadiusSurface = 8.0f;  // 卡片 / 面板
constexpr float kRadiusPill = 999.0f;   // 胶囊（书签项）

// 控件高度分档。
constexpr float kControlCompact = 28.0f;
constexpr float kControlStandard = 32.0f;
constexpr float kControlComfortable = 36.0f;

// ---------------------------------------------------------------------------
// 外框与内容内边距
// ---------------------------------------------------------------------------
//
// 这四个数**不能动**：素材 window_frame 的 content 指标就是 [4, 37, 4, 4]，
// 外框贴图的描边、内高光、标题栏条都按这个位置画，改了就错位。

constexpr float kTitleBarHeight = 36.0f;

constexpr float kContentLeft = 4.0f;
constexpr float kContentTop = 37.0f;
constexpr float kContentRight = 4.0f;
constexpr float kContentBottom = 4.0f;

// 窗口四边可拖拽缩放的热区宽度。
constexpr float kResizeBorder = 6.0f;

// ---------------------------------------------------------------------------
// 标题栏
// ---------------------------------------------------------------------------

// 冰蓝菱形 logo，素材 18x18。视觉重心比按钮小，所以不套 20 的图标档。
constexpr float kDiamondSize = 18.0f;
constexpr float kDiamondLeft = kSpace3;   // 12
constexpr float kTitleGap = kSpace2;      // 8

// 三枚窗口按钮。素材 36x28，标题栏 36 高 → 上下各留 4。
constexpr float kCaptionButtonWidth = 36.0f;
constexpr float kCaptionButtonHeight = 28.0f;
constexpr float kCaptionButtonsRight = kSpace2;  // 8
constexpr float kCaptionButtonsTop =
    (kTitleBarHeight - kCaptionButtonHeight) / 2.0f;  // 4
// 窗口按钮里的图标。素材是 28x28，但按 16 画——Fluent 的标题栏字形很小，
// 28 的话「−」「□」「×」会顶满整个按钮。
constexpr float kCaptionIconSize = 16.0f;

// ---------------------------------------------------------------------------
// 工具栏
// ---------------------------------------------------------------------------
//
// 44 = 8 + 32 + 4 的节奏：上下各 6 的呼吸 + 32 的控件高。
// 控件 36x32 比素材底板（32x30）大一圈，正好把图标从「撑满」变成「居中」。

constexpr float kToolbarHeight = 44.0f;
constexpr float kToolbarButtonWidth = 36.0f;
constexpr float kToolbarButtonHeight = kControlStandard;  // 32
constexpr float kToolbarButtonGap = kSpace1;              // 4
constexpr float kToolbarSidePadding = kSpace3;            // 12
// 组之间的额外间距：一组按钮是一件事，组和组之间要明显分开。
constexpr float kToolbarGroupGap = kSpace4;  // 16
// 图标尺寸。素材是 28x28，但按 20 画：36x32 里塞 28 会顶到圆角。
constexpr float kToolbarIconSize = 20.0f;

// ---------------------------------------------------------------------------
// 书签栏
// ---------------------------------------------------------------------------
//
// 40 的栏 + 32 的胶囊，上下各 4。胶囊是 Fluent 的 pill 形，圆角取高度一半。

constexpr float kBookmarkBarHeight = 40.0f;
constexpr float kBookmarkItemHeight = kControlStandard;  // 32
constexpr float kBookmarkItemPadding = kSpace3;          // 12
constexpr float kBookmarkItemGap = kSpace2;              // 8
constexpr float kBookmarkBarSidePadding = kSpace3;       // 12
constexpr float kBookmarkMinWidth = 76.0f;
constexpr float kBookmarkMaxWidth = 240.0f;

// ---------------------------------------------------------------------------
// 侧栏
// ---------------------------------------------------------------------------
//
// 宽度是**比例**的，不是写死的 300 多。
//
// 踩过的坑：固定 326（素材自然宽度）时，GBF 小 Size 的画布只有 321 CSS px，
// 游戏区和侧栏 1:1，看起来像「两个一样宽的窗格」而不是「主内容 + 辅助面板」。
// 改成 body 宽度的 40%（240~360 之间夹住）之后：
//   设计画布 872 宽 → 349（和素材预览图量到的 351 基本一致）
//   窄窗口 570 宽 → 240，游戏区还有 316，主次分明

constexpr float kSidebarRatio = 0.40f;
constexpr float kSidebarMinWidth = 240.0f;
constexpr float kSidebarMaxWidth = 360.0f;
// 侧栏离内容区边缘的留白（右边和上下）。
constexpr float kSidebarMargin = kSpace2;   // 8
// 游戏区和侧栏之间的间距。
constexpr float kSidebarGameGap = kSpace2;  // 8
// 侧栏内部：卡片离面板边、卡片内边距、标题行高、行高。
constexpr float kSidebarSectionPadding = kSpace2;      // 8
constexpr float kSidebarSectionTitleHeight = 36.0f;
constexpr float kSidebarRowHeight = 36.0f;
constexpr float kSidebarSectionGap = kSpace2;          // 8
// 侧栏在窗口里至少要给游戏区留这么多，否则自动收起。
constexpr float kSidebarMinGameWidth = 200.0f;

// ---------------------------------------------------------------------------
// 配色
// ---------------------------------------------------------------------------
//
// 取自素材的 palette：象牙白机身 / 浅蓝高亮 / 蓝银描边 / 深蓝图标。

constexpr uint32_t kIvory = 0xFFF6F7F4u;
constexpr uint32_t kIvoryAlt = 0xFFF9F9F5u;  // 标题栏条的实际底色
constexpr uint32_t kLightBlue = 0xFFC7E7F3u;
constexpr uint32_t kThinEdge = 0xFF52758Au;
constexpr uint32_t kDarkIcon = 0xFF315E7Eu;

// 文字：标题用深墨蓝，次要信息用灰蓝。
constexpr uint32_t kTextPrimary = 0xFF2A4E66u;
constexpr uint32_t kTextSecondary = 0xFF7C93A6u;

// 游戏区底色。内核子窗口盖上来之后看不见，但拖动缩放的那一瞬间会露出来。
constexpr uint32_t kGameBackground = 0xFF0E1116u;

// 分隔线 / 悬停底色。
constexpr uint32_t kDivider = 0x3352758Au;
constexpr uint32_t kHoverFill = 0x66C7E7F3u;

// 皮肤没加载时的回退配色（程序化绘制）。
constexpr uint32_t kFallbackTitleBar = 0xFFE8EFF3u;
constexpr uint32_t kFallbackToolbar = 0xFFF1F4F5u;

// ---------------------------------------------------------------------------
// 字号（Fluent 2 type ramp）
// ---------------------------------------------------------------------------
//
// 只用三档：标题 14 半粗、正文 14、辅助 12。上一版用了 13.5 / 12 / 12.5 / 11.5
// 四种「差半个点」的字号，看起来就是没有层级。

constexpr float kFontTitle = 14.0f;    // Body 1 Strong
constexpr float kFontBody = 14.0f;     // Body 1
constexpr float kFontCaption = 12.0f;  // Caption 1

}  // namespace theme
}  // namespace grancypher

#endif  // GRANCYPHER_HOST_SHELL_THEME_H_
