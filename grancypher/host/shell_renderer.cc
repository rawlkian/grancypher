// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳的 Direct2D 渲染器实现（Grancypher Minimal 皮肤）。
//
// ===========================================================================
// 绘制顺序（不能乱，贴图都是带 alpha 的叠加）
// ===========================================================================
//
//   1. 客户区铺象牙白        —— 外框贴图中间视口是透明的，没这层就是黑的
//   2. 游戏区铺深色          —— 内核子窗口盖上来之前露的就是它
//   3. 外框九宫格            —— 2px 描边 + 标题栏条压在底色之上
//   4. 标题栏内容            —— 菱形 logo + "Grancypher" + 三枚窗口按钮
//   5. 工具栏
//   6. 书签栏
//   7. 侧栏
//   8. 状态文字
//
// 游戏区底色必须在第 3 步**之前**铺：外框中间是透明的，但描边和高光是不
// 透明的，先铺后铺的差别在窗口边缘那一圈看得出来。
//
// ===========================================================================
// 按钮 = 底板 + 图标
// ===========================================================================
//
// 素材把底板（toolbar_button 32x30 / caption_button 36x28）和图标
// （icon_* 28x28）拆开了。所以：
//   常态 → toolbar_button + icon_xxx
//   悬停 → caption_button_hover（同款浅蓝圆角）+ icon_xxx
//   按下 → bookmark_button_active（浅蓝 + 加重描边）+ icon_xxx
// 图标永远不动，只有底板换图——这就是素材设计者想要的效果，也是上一版
// （整个按钮画在一张图里、没有 hover 态）做不到的。

#include "shell_renderer.h"

#include <algorithm>
#include <cmath>
#include <string>

#include "grancypher/host/shell_theme.h"

namespace grancypher {
namespace {

// D2D1CreateFactory / DWriteCreateFactory 需要接口 IID。
// mingw 的 d2d1.h 只把 IID_ID2D1Factory 声明成 extern，实际值在
// dxguid.lib 里；我们不想为了两个 GUID 多链一个库，所以本地定义。
const GUID kIIDD2D1Factory = {
    0x06152247, 0x6f50, 0x465a, {0x92, 0x45, 0x11, 0x8b, 0xfd, 0x3b, 0x60, 0x07}};
const GUID kIIDDWriteFactory = {
    0xb859ee5a, 0xd838, 0x4b5b, {0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48}};

// 侧栏每行前面的小菱形。素材只有 18x18 的 logo，缩小当项目符号用。
// 8 是 Fluent 里「列表项装饰图标」的档位，再大就和正文抢注意力了。
constexpr float kSidebarBulletSize = 8.0f;
constexpr float kSidebarBulletGap = 10.0f;
// 侧栏行文字离卡片左右边的距离（Fluent 列表项内边距 12）。
constexpr float kSidebarRowPadding = 12.0f;

D2D1_COLOR_F ToColor(uint32_t argb) {
  D2D1_COLOR_F color = {};
  color.a = static_cast<FLOAT>((argb >> 24) & 0xFFu) / 255.0f;
  color.r = static_cast<FLOAT>((argb >> 16) & 0xFFu) / 255.0f;
  color.g = static_cast<FLOAT>((argb >> 8) & 0xFFu) / 255.0f;
  color.b = static_cast<FLOAT>(argb & 0xFFu) / 255.0f;
  return color;
}

D2D1_RECT_F ToRectF(const RECT& rect) {
  return D2D1::RectF(static_cast<FLOAT>(rect.left),
                     static_cast<FLOAT>(rect.top),
                     static_cast<FLOAT>(rect.right),
                     static_cast<FLOAT>(rect.bottom));
}

// 浮点矩形 → LONG 矩形。左右/上下各自取整，相邻两块共用同一个边界值，
// 所以取整之后不会出现 1px 的缝。
RECT MakeRect(float left, float top, float right, float bottom) {
  RECT out = {};
  out.left = static_cast<LONG>(std::lround(left));
  out.top = static_cast<LONG>(std::lround(top));
  out.right = static_cast<LONG>(std::lround(std::max(right, left)));
  out.bottom = static_cast<LONG>(std::lround(std::max(bottom, top)));
  return out;
}

bool EmptyRect(const RECT& rect) {
  return rect.right <= rect.left || rect.bottom <= rect.top;
}

void SetBrushColor(ID2D1SolidColorBrush* brush, uint32_t argb) {
  if (brush != nullptr) {
    brush->SetColor(ToColor(argb));
  }
}

void FillRectWith(ID2D1RenderTarget* target,
                  ID2D1SolidColorBrush* brush,
                  const RECT& rect,
                  uint32_t argb) {
  if (target == nullptr || brush == nullptr || EmptyRect(rect)) {
    return;
  }
  SetBrushColor(brush, argb);
  target->FillRectangle(ToRectF(rect), brush);
}

void FillRoundRectWith(ID2D1RenderTarget* target,
                       ID2D1SolidColorBrush* brush,
                       const RECT& rect,
                       float radius,
                       uint32_t argb) {
  if (target == nullptr || brush == nullptr || EmptyRect(rect)) {
    return;
  }
  SetBrushColor(brush, argb);
  target->FillRoundedRectangle(D2D1::RoundedRect(ToRectF(rect), radius, radius),
                               brush);
}

void StrokeRectWith(ID2D1RenderTarget* target,
                    ID2D1SolidColorBrush* brush,
                    const RECT& rect,
                    uint32_t argb,
                    float width) {
  if (target == nullptr || brush == nullptr || EmptyRect(rect)) {
    return;
  }
  SetBrushColor(brush, argb);
  target->DrawRectangle(ToRectF(rect), brush, width);
}

// 用 DirectWrite 量一段文字的宽度（DIP）。书签胶囊要按标题长度自适应宽度，
// 靠字数估算在中英混排下误差太大。
float MeasureTextWidth(IDWriteFactory* factory,
                       IDWriteTextFormat* format,
                       const std::wstring& text) {
  if (factory == nullptr || format == nullptr || text.empty()) {
    return 0.0f;
  }
  IDWriteTextLayout* layout = nullptr;
  const HRESULT hr = factory->CreateTextLayout(
      text.c_str(), static_cast<UINT32>(text.size()), format,
      /*maxWidth=*/4096.0f, /*maxHeight=*/64.0f, &layout);
  if (FAILED(hr) || layout == nullptr) {
    return 0.0f;
  }
  DWRITE_TEXT_METRICS metrics = {};
  const HRESULT metrics_hr = layout->GetMetrics(&metrics);
  layout->Release();
  if (FAILED(metrics_hr)) {
    return 0.0f;
  }
  return metrics.widthIncludingTrailingWhitespace;
}

// 工具栏项 ↔ 素材图标名。两边改动必须同步。
const char* IconFor(ToolbarItem item) {
  switch (item) {
    case ToolbarItem::kBack:      return "icon_back";
    case ToolbarItem::kForward:   return "icon_forward";
    case ToolbarItem::kReload:    return "icon_refresh";
    case ToolbarItem::kHome:      return "icon_home";
    case ToolbarItem::kFavorite:  return "icon_star";
    case ToolbarItem::kBookmarks: return "icon_bookmark";
    case ToolbarItem::kSidebar:   return "icon_sidebar";
    case ToolbarItem::kMore:      return "icon_more";
    case ToolbarItem::kPlugins:   return "icon_plugins";
    case ToolbarItem::kSettings:  return "icon_settings";
    case ToolbarItem::kMenu:      return "icon_menu";
    case ToolbarItem::kNone:      break;
  }
  return nullptr;
}

// 工具栏分组。左组导航、中组常用、右侧次要命令、最右菜单。
//
// 分成四组而不是三组，是为了窄窗口下的**溢出规则**：Fluent 的 CommandBar
// 在放不下时把次要命令收进溢出菜单，主命令和溢出入口（⋯/☰）永远在。
// 上一版是「放不下就整组丢弃」，结果窗口一窄右边就空一片，看起来像坏了。
const ToolbarItem kNavGroup[] = {
    ToolbarItem::kBack,
    ToolbarItem::kForward,
    ToolbarItem::kReload,
    ToolbarItem::kHome,
};

const ToolbarItem kCommonGroup[] = {
    ToolbarItem::kFavorite,
    ToolbarItem::kBookmarks,
    ToolbarItem::kSidebar,
};

// 次要命令：窄窗口下最先被牺牲的一组。
const ToolbarItem kOverflowGroup[] = {
    ToolbarItem::kMore,
    ToolbarItem::kPlugins,
    ToolbarItem::kSettings,
};

// 菜单按钮单独一组：它是溢出入口，任何宽度下都要留着。
const ToolbarItem kMenuGroup[] = {
    ToolbarItem::kMenu,
};

template <size_t N>
constexpr size_t CountOf(const ToolbarItem (&)[N]) {
  return N;
}

}  // namespace

float WindowDpiScale(HWND window) {
  UINT dpi = 96;
  // GetDpiForWindow 需要 Win10 1607+。取不到就按 96 处理，宁可小一点
  // 也不要让坐标算出负数。
  using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
  HMODULE user32 = ::GetModuleHandleW(L"user32.dll");
  if (user32 != nullptr) {
    auto fn = reinterpret_cast<GetDpiForWindowFn>(
        reinterpret_cast<void*>(::GetProcAddress(user32, "GetDpiForWindow")));
    if (fn != nullptr) {
      const UINT probed = fn(window);
      if (probed != 0) {
        dpi = probed;
      }
    }
  }
  return static_cast<float>(dpi) / 96.0f;
}

// ---------------------------------------------------------------------------
// ShellRenderer 生命周期
// ---------------------------------------------------------------------------

ShellRenderer::~ShellRenderer() {
  DiscardDeviceResources();
  IDWriteTextFormat* formats[] = {title_format_, bookmark_format_,
                                  section_format_, row_format_, status_format_};
  for (IDWriteTextFormat* format : formats) {
    if (format != nullptr) {
      format->Release();
    }
  }
  if (dwrite_factory_ != nullptr) {
    dwrite_factory_->Release();
  }
  if (d2d_factory_ != nullptr) {
    d2d_factory_->Release();
  }
}

bool ShellRenderer::Initialize(HWND window, std::string* error) {
  window_ = window;

  HRESULT hr = ::D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,
                                   kIIDD2D1Factory, nullptr,
                                   reinterpret_cast<void**>(&d2d_factory_));
  if (FAILED(hr)) {
    if (error != nullptr) {
      *error = "创建 Direct2D 工厂失败，HRESULT=0x" + std::to_string(hr);
    }
    return false;
  }

  hr = ::DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, kIIDDWriteFactory,
                             reinterpret_cast<IUnknown**>(&dwrite_factory_));
  if (FAILED(hr)) {
    if (error != nullptr) {
      *error = "创建 DirectWrite 工厂失败，HRESULT=0x" + std::to_string(hr);
    }
    return false;
  }

  // 字体用 Segoe UI：Win10/11 都有，不必依赖 Segoe UI Variable。
  //
  // 字号只取 Fluent type ramp 的三档：标题 14 半粗、正文 14、辅助 12。
  // 上一版是 13.5 / 12 / 12.5 / 11.5 四种「差半个点」的字号，视觉上没有层级，
  // 只显得琐碎。
  struct FormatSpec {
    IDWriteTextFormat** slot;
    float size;
    DWRITE_FONT_WEIGHT weight;
    DWRITE_TEXT_ALIGNMENT align;
    const char* what;
  };
  const FormatSpec specs[] = {
      {&title_format_, theme::kFontTitle, DWRITE_FONT_WEIGHT_SEMI_BOLD,
       DWRITE_TEXT_ALIGNMENT_LEADING, "标题"},
      {&bookmark_format_, theme::kFontBody, DWRITE_FONT_WEIGHT_NORMAL,
       DWRITE_TEXT_ALIGNMENT_LEADING, "书签"},
      {&section_format_, theme::kFontTitle, DWRITE_FONT_WEIGHT_SEMI_BOLD,
       DWRITE_TEXT_ALIGNMENT_LEADING, "侧栏小节"},
      {&row_format_, theme::kFontBody, DWRITE_FONT_WEIGHT_NORMAL,
       DWRITE_TEXT_ALIGNMENT_LEADING, "侧栏行"},
      {&status_format_, theme::kFontCaption, DWRITE_FONT_WEIGHT_NORMAL,
       DWRITE_TEXT_ALIGNMENT_TRAILING, "状态"},
  };

  for (const FormatSpec& spec : specs) {
    hr = dwrite_factory_->CreateTextFormat(
        L"Segoe UI", nullptr, spec.weight, DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL, spec.size, L"zh-CN", spec.slot);
    if (FAILED(hr)) {
      if (error != nullptr) {
        *error = std::string("创建") + spec.what + "文本格式失败，HRESULT=0x" +
                 std::to_string(hr);
      }
      return false;
    }
    (*spec.slot)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    (*spec.slot)->SetTextAlignment(spec.align);
    (*spec.slot)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
  }

  return true;
}

bool ShellRenderer::LoadSkin(const std::wstring& directory, std::string* error) {
  // 贴图必须绑定在渲染目标上，所以要先保证设备资源存在。
  std::string device_error;
  if (!EnsureDeviceResources(&device_error) || target_ == nullptr) {
    if (error != nullptr) {
      *error = "渲染目标不可用: " + device_error;
    }
    return false;
  }

  return skin_.Load(directory, target_, error);
}

void ShellRenderer::DiscardDeviceResources() {
  // 位图绑在渲染目标上，目标没了位图也得跟着丢，否则下次绘制用到野指针。
  // 只丢位图、保留元素定义，目标重建后可以按同一批文件重新解码。
  skin_.ReleaseBitmaps();
  if (brush_ != nullptr) {
    brush_->Release();
    brush_ = nullptr;
  }
  if (target_ != nullptr) {
    target_->Release();
    target_ = nullptr;
  }
  size_dirty_ = true;
}

bool ShellRenderer::EnsureDeviceResources(std::string* error) {
  RECT client = {};
  if (!::GetClientRect(window_, &client)) {
    return false;
  }

  const UINT width = static_cast<UINT>(std::max<LONG>(client.right, 0));
  const UINT height = static_cast<UINT>(std::max<LONG>(client.bottom, 0));

  // 最小化时客户区是 0×0。此时不要建渲染目标，也不要把已有的丢掉。
  if (width == 0 || height == 0) {
    return false;
  }

  if (target_ != nullptr) {
    if (!size_dirty_) {
      return true;
    }
    const D2D1_SIZE_U current = target_->GetPixelSize();
    if (current.width == width && current.height == height) {
      size_dirty_ = false;
      return true;
    }
    const HRESULT hr = target_->Resize(D2D1::SizeU(width, height));
    size_dirty_ = false;
    if (FAILED(hr)) {
      DiscardDeviceResources();
      return false;
    }
    return true;
  }

  const D2D1_RENDER_TARGET_PROPERTIES properties = D2D1::RenderTargetProperties();
  const HRESULT hr = d2d_factory_->CreateHwndRenderTarget(
      properties,
      D2D1::HwndRenderTargetProperties(window_, D2D1::SizeU(width, height)),
      &target_);
  if (FAILED(hr)) {
    if (error != nullptr) {
      *error = "创建 D2D 渲染目标失败，HRESULT=0x" + std::to_string(hr);
    }
    return false;
  }

  // 按窗口 DPI 设置，之后所有绘制坐标都按 DIP 走，自动缩放。
  const float scale = WindowDpiScale(window_);
  target_->SetDpi(96.0f * scale, 96.0f * scale);

  if (FAILED(target_->CreateSolidColorBrush(ToColor(theme::kTextPrimary),
                                            &brush_))) {
    DiscardDeviceResources();
    return false;
  }

  // 设备丢失后重建：皮肤定义还在，按同一批文件重新解码成位图。
  if (skin_.loaded() && !skin_.has_bitmaps()) {
    std::string skin_error;
    skin_.RecreateBitmaps(target_, &skin_error);
  }

  size_dirty_ = false;
  return true;
}

// ---------------------------------------------------------------------------
// 布局
// ---------------------------------------------------------------------------

const ShellLayout& ShellRenderer::UpdateLayout() {
  RECT client_px = {};
  ::GetClientRect(window_, &client_px);

  const float scale = WindowDpiScale(window_);
  const float safe_scale = scale > 0.01f ? scale : 1.0f;
  const float width = static_cast<float>(client_px.right) / safe_scale;
  const float height = static_cast<float>(client_px.bottom) / safe_scale;

  layout_ = ShellLayout{};
  layout_.client = MakeRect(0.0f, 0.0f, width, height);
  layout_.title_bar = MakeRect(0.0f, 0.0f, width, theme::kTitleBarHeight);

  // 内容区 = 客户区让出外框描边。
  const float content_left = theme::kContentLeft;
  const float content_top = theme::kContentTop;
  const float content_right =
      std::max(width - theme::kContentRight, content_left);
  const float content_bottom =
      std::max(height - theme::kContentBottom, content_top);
  layout_.content =
      MakeRect(content_left, content_top, content_right, content_bottom);

  // 工具栏
  const float toolbar_bottom =
      std::min(content_top + theme::kToolbarHeight, content_bottom);
  layout_.toolbar =
      MakeRect(content_left, content_top, content_right, toolbar_bottom);

  // 书签栏。隐藏时矩形退化成零高度，后面统一用 EmptyRect 判断。
  float body_top = toolbar_bottom;
  if (bookmarks_visible_) {
    const float bar_bottom =
        std::min(toolbar_bottom + theme::kBookmarkBarHeight, content_bottom);
    layout_.bookmark_bar =
        MakeRect(content_left, toolbar_bottom, content_right, bar_bottom);
    body_top = bar_bottom;
  } else {
    layout_.bookmark_bar =
        MakeRect(content_left, body_top, content_left, body_top);
  }

  layout_.body = MakeRect(content_left, body_top, content_right, content_bottom);

  // 侧栏 + 游戏区。
  //
  // 侧栏宽度是**比例**的（body 的 40%，夹在 240~360 之间），不是写死的。
  // 固定宽度在窄窗口里会喧宾夺主：GBF 小 Size 的画布只有 321 CSS px，
  // 侧栏写死 326 就是 1:1，看起来像两个并列窗格而不是「主内容 + 辅助面板」。
  const float body_width =
      static_cast<float>(layout_.body.right - layout_.body.left);
  float sidebar_width = body_width * theme::kSidebarRatio;
  sidebar_width = std::max(theme::kSidebarMinWidth,
                           std::min(theme::kSidebarMaxWidth, sidebar_width));

  // 太窄就自动收起：宁可没有侧栏，也不能把游戏区挤成一条缝。
  const bool sidebar_fits =
      body_width >= sidebar_width + theme::kSidebarMargin * 2.0f +
                        theme::kSidebarMinGameWidth;
  if (sidebar_visible_ && sidebar_fits) {
    const float sidebar_left = static_cast<float>(layout_.body.right) -
                               theme::kSidebarMargin - sidebar_width;
    layout_.sidebar =
        MakeRect(sidebar_left,
                 static_cast<float>(layout_.body.top) + theme::kSidebarMargin,
                 static_cast<float>(layout_.body.right) - theme::kSidebarMargin,
                 static_cast<float>(layout_.body.bottom) - theme::kSidebarMargin);
    layout_.game =
        MakeRect(static_cast<float>(layout_.body.left),
                 static_cast<float>(layout_.body.top),
                 sidebar_left - theme::kSidebarGameGap,
                 static_cast<float>(layout_.body.bottom));
  } else {
    layout_.sidebar =
        MakeRect(static_cast<float>(layout_.body.right),
                 static_cast<float>(layout_.body.top),
                 static_cast<float>(layout_.body.right),
                 static_cast<float>(layout_.body.top));
    layout_.game = layout_.body;
  }

  // 三枚窗口按钮贴右上角。
  const float right = width - theme::kCaptionButtonsRight;
  const float top = theme::kCaptionButtonsTop;
  const float bottom = top + theme::kCaptionButtonHeight;
  const float button_w = theme::kCaptionButtonWidth;
  layout_.close_button = MakeRect(right - button_w, top, right, bottom);
  layout_.maximize_button =
      MakeRect(right - button_w * 2.0f, top, right - button_w, bottom);
  layout_.minimize_button =
      MakeRect(right - button_w * 3.0f, top, right - button_w * 2.0f, bottom);

  LayoutToolbar();
  LayoutBookmarks();
  LayoutSidebar();
  return layout_;
}

void ShellRenderer::LayoutToolbar() {
  toolbar_slots_.clear();
  if (EmptyRect(layout_.toolbar)) {
    return;
  }

  const float w = theme::kToolbarButtonWidth;
  const float h = theme::kToolbarButtonHeight;
  const float gap = theme::kToolbarButtonGap;
  const float group_gap = theme::kToolbarGroupGap;

  const float top = static_cast<float>(layout_.toolbar.top) +
                    (theme::kToolbarHeight - h) / 2.0f;
  const float bottom = top + h;

  const float left_edge =
      static_cast<float>(layout_.toolbar.left) + theme::kToolbarSidePadding;
  const float right_edge =
      static_cast<float>(layout_.toolbar.right) - theme::kToolbarSidePadding;

  auto group_width = [&](const ToolbarItem* items, size_t count) {
    return w * static_cast<float>(count) +
           gap * static_cast<float>(count > 0 ? count - 1 : 0);
  };

  auto place = [&](const ToolbarItem* items, size_t count, float x) {
    for (size_t i = 0; i < count; ++i) {
      ToolbarSlot slot;
      slot.item = items[i];
      slot.rect = MakeRect(x, top, x + w, bottom);
      toolbar_slots_.push_back(slot);
      x += w + gap;
    }
  };

  const float nav_w = group_width(kNavGroup, CountOf(kNavGroup));
  const float common_w = group_width(kCommonGroup, CountOf(kCommonGroup));
  const float overflow_w = group_width(kOverflowGroup, CountOf(kOverflowGroup));

  // ---- 1. 导航组：永远在左端 ----
  place(kNavGroup, CountOf(kNavGroup), left_edge);
  float used_right = left_edge + nav_w;

  // ---- 2. 菜单按钮：永远贴右端 ----
  //
  // 它是溢出入口，砍掉就没有任何办法打开主菜单了。放不下就整条工具栏
  // 只留导航组（极端窄的情况，最小窗口尺寸会挡住，正常走不到）。
  const float menu_left = right_edge - w;
  if (menu_left >= used_right + group_gap) {
    place(kMenuGroup, CountOf(kMenuGroup), menu_left);
  } else {
    return;
  }

  // ---- 3. 常用组：主命令，次优先 ----
  if (used_right + group_gap + common_w <= menu_left - group_gap) {
    place(kCommonGroup, CountOf(kCommonGroup), used_right + group_gap);
    used_right += group_gap + common_w;
  }

  // ---- 4. 次要命令：放不下就整组收进菜单 ----
  //
  // 收进去之后用户仍然能从 ☰ 里打开主菜单，功能不丢，只是多一步。
  const float overflow_left = menu_left - gap - overflow_w;
  if (overflow_left >= used_right + group_gap) {
    place(kOverflowGroup, CountOf(kOverflowGroup), overflow_left);
  }
}

void ShellRenderer::LayoutBookmarks() {
  // 书签栏隐藏时要把每项的矩形清成零：留着上一次的坐标会让「画不出来、
  // 却还能点到」——点了跳到看不见的书签，非常莫名其妙。
  if (EmptyRect(layout_.bookmark_bar)) {
    for (BookmarkChip& chip : bookmarks_) {
      chip.rect = RECT{};
    }
    return;
  }

  const float height = theme::kBookmarkItemHeight;
  const float top = static_cast<float>(layout_.bookmark_bar.top) +
                    (theme::kBookmarkBarHeight - height) / 2.0f;
  const float bottom = top + height;
  const float limit = static_cast<float>(layout_.bookmark_bar.right) -
                      theme::kBookmarkBarSidePadding;
  float x = static_cast<float>(layout_.bookmark_bar.left) +
            theme::kBookmarkBarSidePadding;

  for (BookmarkChip& chip : bookmarks_) {
    const float text_w =
        MeasureTextWidth(dwrite_factory_, bookmark_format_, chip.title);
    float width = text_w + theme::kBookmarkItemPadding * 2.0f;
    width = std::max(theme::kBookmarkMinWidth,
                     std::min(theme::kBookmarkMaxWidth, width));

    // 放不下的项宽度置零（= 不画、不参与命中）。溢出提示（»）留到后面做。
    if (x + width > limit) {
      chip.rect = MakeRect(x, top, x, bottom);
      continue;
    }
    chip.rect = MakeRect(x, top, x + width, bottom);
    x += width + theme::kBookmarkItemGap;
  }
}

void ShellRenderer::LayoutSidebar() {
  sidebar_rows_.clear();
  layout_.sidebar_section =
      MakeRect(static_cast<float>(layout_.sidebar.left),
               static_cast<float>(layout_.sidebar.top),
               static_cast<float>(layout_.sidebar.left),
               static_cast<float>(layout_.sidebar.top));
  if (EmptyRect(layout_.sidebar)) {
    return;
  }

  const float pad = theme::kSidebarSectionPadding;
  const float inner_left = static_cast<float>(layout_.sidebar.left) + pad;
  const float inner_right = static_cast<float>(layout_.sidebar.right) - pad;
  const float limit = static_cast<float>(layout_.sidebar.bottom) - pad;

  // 一个小节 = 标题行 + 若干行。
  float y = static_cast<float>(layout_.sidebar.top) + pad;
  const float section_top = y;
  y += theme::kSidebarSectionTitleHeight;

  sidebar_rows_ = bookmarks_;
  for (BookmarkChip& row : sidebar_rows_) {
    if (y + theme::kSidebarRowHeight > limit) {
      row.rect = MakeRect(inner_left, y, inner_left, y);
      continue;
    }
    row.rect =
        MakeRect(inner_left, y, inner_right, y + theme::kSidebarRowHeight);
    y += theme::kSidebarRowHeight;
  }

  layout_.sidebar_section = MakeRect(inner_left, section_top, inner_right,
                                     std::min(y + pad, limit));
}

void ShellRenderer::SetBookmarksVisible(bool visible) {
  bookmarks_visible_ = visible;
  UpdateLayout();
}

void ShellRenderer::SetSidebarVisible(bool visible) {
  sidebar_visible_ = visible;
  UpdateLayout();
}

void ShellRenderer::SetBookmarks(std::vector<BookmarkChip> chips) {
  bookmarks_ = std::move(chips);
  UpdateLayout();
}

// ---------------------------------------------------------------------------
// 命中测试
// ---------------------------------------------------------------------------
//
// 全部用 UpdateLayout 算好的矩形，不做第二套算法——「画在哪」和「点在哪」
// 只要有一处对不上就是 bug，共用同一份数据最省心。

ShellButton ShellRenderer::HitTestCaptionButton(POINT client_dip) const {
  if (::PtInRect(&layout_.close_button, client_dip)) {
    return ShellButton::kClose;
  }
  if (::PtInRect(&layout_.maximize_button, client_dip)) {
    return ShellButton::kMaximize;
  }
  if (::PtInRect(&layout_.minimize_button, client_dip)) {
    return ShellButton::kMinimize;
  }
  return ShellButton::kNone;
}

ToolbarItem ShellRenderer::HitTestToolbar(POINT client_dip) const {
  for (const ToolbarSlot& slot : toolbar_slots_) {
    if (::PtInRect(&slot.rect, client_dip)) {
      return slot.item;
    }
  }
  return ToolbarItem::kNone;
}

int ShellRenderer::HitTestBookmark(POINT client_dip) const {
  for (size_t i = 0; i < bookmarks_.size(); ++i) {
    const RECT& rect = bookmarks_[i].rect;
    if (EmptyRect(rect)) {
      continue;
    }
    if (::PtInRect(&rect, client_dip)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

int ShellRenderer::HitTestSidebarRow(POINT client_dip) const {
  for (size_t i = 0; i < sidebar_rows_.size(); ++i) {
    const RECT& rect = sidebar_rows_[i].rect;
    if (EmptyRect(rect)) {
      continue;
    }
    if (::PtInRect(&rect, client_dip)) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// ---------------------------------------------------------------------------
// 绘制
// ---------------------------------------------------------------------------

const SkinElement* ShellRenderer::Element(const char* name) const {
  if (name == nullptr) {
    return nullptr;
  }
  return skin_.Find(name);
}

void ShellRenderer::DrawNatural(const char* name, float left, float top) {
  const SkinElement* element = Element(name);
  if (element == nullptr) {
    return;
  }
  DrawSkinElementNatural(target_, *element, left, top);
}

void ShellRenderer::DrawCentered(const char* name, const RECT& rect) {
  const SkinElement* element = Element(name);
  if (element == nullptr || EmptyRect(rect)) {
    return;
  }
  const float w = element->dip_width();
  const float h = element->dip_height();
  if (w <= 0.0f || h <= 0.0f) {
    return;
  }
  const float x =
      (static_cast<float>(rect.left) + static_cast<float>(rect.right)) / 2.0f -
      w / 2.0f;
  const float y =
      (static_cast<float>(rect.top) + static_cast<float>(rect.bottom)) / 2.0f -
      h / 2.0f;
  DrawSkinElementNatural(target_, *element, x, y);
}

void ShellRenderer::DrawIconIn(const char* name, const RECT& rect, float size) {
  const SkinElement* element = Element(name);
  if (element == nullptr || EmptyRect(rect) || size <= 0.0f) {
    return;
  }
  const float center_x =
      (static_cast<float>(rect.left) + static_cast<float>(rect.right)) / 2.0f;
  const float center_y =
      (static_cast<float>(rect.top) + static_cast<float>(rect.bottom)) / 2.0f;
  const D2D1_RECT_F box =
      D2D1::RectF(center_x - size / 2.0f, center_y - size / 2.0f,
                  center_x + size / 2.0f, center_y + size / 2.0f);
  DrawSkinElement(target_, *element, box, element->tile);
}

void ShellRenderer::DrawIconButton(const RECT& rect,
                                   const char* icon_name,
                                   bool hovered,
                                   bool pressed,
                                   bool enabled) {
  const char* plate = "toolbar_button";
  if (pressed) {
    plate = "toolbar_button_active";
  } else if (hovered) {
    plate = "toolbar_button_hover";
  }

  if (const SkinElement* element = Element(plate)) {
    DrawSkinElement(target_, *element, ToRectF(rect), element->tile);
  } else {
    FillRoundRectWith(target_, brush_, rect, theme::kRadiusControl,
                      theme::kIvoryAlt);
    StrokeRectWith(target_, brush_, rect, theme::kThinEdge, 1.0f);
  }

  if (!enabled) {
    // 灰化：盖一层半透明白，图标跟着变淡。
    FillRoundRectWith(target_, brush_, rect, theme::kRadiusControl, 0x99F6F7F4u);
  }

  DrawIconIn(icon_name, rect, theme::kToolbarIconSize);
}

void ShellRenderer::DrawCaptionButton(ShellButton button,
                                      const RECT& rect,
                                      const char* icon_name) {
  const bool hovered = hovered_button_ == button;
  const bool pressed = pressed_button_ == button && hovered;

  const char* plate = "caption_button";
  if (button == ShellButton::kClose && (hovered || pressed)) {
    plate = "caption_close_hover";
  } else if (hovered || pressed) {
    plate = "caption_button_hover";
  }

  if (const SkinElement* element = Element(plate)) {
    DrawSkinElement(target_, *element, ToRectF(rect), element->tile);
  } else if (hovered || pressed) {
    FillRoundRectWith(target_, brush_, rect, theme::kRadiusControl,
                      theme::kLightBlue);
  }

  DrawIconIn(icon_name, rect, theme::kCaptionIconSize);
}

void ShellRenderer::Paint(float scale) {
  std::string error;
  if (!EnsureDeviceResources(&error) || target_ == nullptr) {
    return;
  }

  // 绘制前重算一遍布局：窗口尺寸 / DPI / 各栏显隐都只需要一个入口，
  // 调用方不必记得在哪儿调过。
  UpdateLayout();

  target_->BeginDraw();
  target_->SetTransform(D2D1::Matrix3x2F::Identity());

  // 1) 客户区底色。外框贴图中间视口是全透明的，没有这层就是一片黑。
  FillRectWith(target_, brush_, layout_.client, theme::kIvory);
  // 2) 游戏区底色。必须在画外框之前——描边和高光要不透明地压在它上面。
  FillRectWith(target_, brush_, layout_.game, theme::kGameBackground);

  // 3) 外框。皮肤缺失时什么都不画，下面的程序化元素顶上。
  if (Element("frame") != nullptr) {
    DrawFrame();
  } else {
    DrawFallback(scale);
  }

  DrawTitleBar();
  DrawToolbar();
  DrawBookmarkBar();
  DrawSidebar();
  DrawStatus(scale);

  const HRESULT hr = target_->EndDraw();
  if (hr == D2DERR_RECREATE_TARGET) {
    // 设备丢失（换显卡、驱动重置、远程桌面切换）。下一帧重建。
    DiscardDeviceResources();
  }
}

void ShellRenderer::DrawFallback(float scale) {
  const float safe_scale = scale > 0.01f ? scale : 1.0f;
  const float hair = 1.0f / safe_scale;  // 1 个设备像素

  FillRectWith(target_, brush_, layout_.title_bar, theme::kFallbackTitleBar);
  const RECT divider = {
      layout_.title_bar.left,
      layout_.title_bar.bottom - static_cast<LONG>(std::lround(hair)),
      layout_.title_bar.right, layout_.title_bar.bottom};
  FillRectWith(target_, brush_, divider, theme::kThinEdge);

  if (title_format_ != nullptr) {
    const D2D1_RECT_F box =
        D2D1::RectF(static_cast<FLOAT>(layout_.title_bar.left) + 38.0f, 0.0f,
                    static_cast<FLOAT>(layout_.title_bar.right) - 120.0f,
                    static_cast<FLOAT>(layout_.title_bar.bottom));
    SetBrushColor(brush_, theme::kTextPrimary);
    target_->DrawTextW(L"Grancypher", 10, title_format_, box, brush_);
  }

  FillRectWith(target_, brush_, layout_.toolbar, theme::kFallbackToolbar);
  FillRectWith(target_, brush_, layout_.bookmark_bar, theme::kFallbackToolbar);
  FillRectWith(target_, brush_, layout_.sidebar, theme::kFallbackToolbar);
}

void ShellRenderer::DrawFrame() {
  const SkinElement* frame = Element("frame");
  if (frame == nullptr) {
    return;
  }
  DrawSkinElement(target_, *frame, ToRectF(layout_.client), frame->tile);
}

D2D1_RECT_F ShellRenderer::TitleTextBox() const {
  // 左边不许压到菱形，右边不许压到窗口按钮。
  const float left_limit =
      theme::kDiamondLeft + theme::kDiamondSize + theme::kTitleGap;
  const float right_limit =
      static_cast<float>(layout_.minimize_button.left) - 12.0f;

  // 量一下真实宽度再居中。拿不到宽度就退回一个够用的估计值，
  // 别让标题因为测量失败直接消失。
  float width = MeasureTextWidth(dwrite_factory_, title_format_, L"Grancypher");
  if (width <= 0.0f) {
    width = 92.0f;
  }

  const float center = static_cast<float>(layout_.client.right) / 2.0f;
  float left = center - width / 2.0f;
  if (left < left_limit) {
    left = left_limit;
  }
  float right = left + width + 2.0f;
  if (right > right_limit) {
    right = right_limit;
    left = std::min(left, right);
  }
  return D2D1::RectF(left, 0.0f, right, theme::kTitleBarHeight);
}

void ShellRenderer::DrawTitleBar() {
  // 菱形 logo
  const float diamond_top = (theme::kTitleBarHeight - theme::kDiamondSize) / 2.0f;
  DrawNatural("diamond", theme::kDiamondLeft, diamond_top);

  // "Grancypher"，居中。
  if (title_format_ != nullptr) {
    const D2D1_RECT_F box = TitleTextBox();
    if (box.right > box.left + 8.0f) {
      SetBrushColor(brush_, theme::kTextPrimary);
      target_->DrawTextW(L"Grancypher", 10, title_format_, box, brush_);
    }
  }

  DrawCaptionButton(ShellButton::kMinimize, layout_.minimize_button,
                    "icon_minimize");
  DrawCaptionButton(ShellButton::kMaximize, layout_.maximize_button,
                    "icon_maximize");
  DrawCaptionButton(ShellButton::kClose, layout_.close_button, "icon_close");
}

void ShellRenderer::DrawToolbar() {
  for (const ToolbarSlot& slot : toolbar_slots_) {
    const char* icon = IconFor(slot.item);
    if (icon == nullptr) {
      continue;
    }
    DrawIconButton(slot.rect, icon, hovered_toolbar_ == slot.item,
                   pressed_toolbar_ == slot.item, /*enabled=*/true);
  }
}

void ShellRenderer::DrawBookmarkBar() {
  if (EmptyRect(layout_.bookmark_bar)) {
    return;
  }

  if (const SkinElement* bar = Element("bookmark_bar")) {
    DrawSkinElement(target_, *bar, ToRectF(layout_.bookmark_bar), bar->tile);
  }

  for (size_t index = 0; index < bookmarks_.size(); ++index) {
    const BookmarkChip& chip = bookmarks_[index];
    if (EmptyRect(chip.rect)) {
      continue;
    }

    const bool hovered = hovered_bookmark_ == static_cast<int>(index);
    const bool pressed =
        pressed_bookmark_ == static_cast<int>(index) && hovered;
    const char* plate = pressed ? "bookmark_button_active"
                                : (hovered ? "bookmark_button_hover"
                                           : "bookmark_button");
    if (const SkinElement* element = Element(plate)) {
      DrawSkinElement(target_, *element, ToRectF(chip.rect), element->tile);
    } else {
      FillRoundRectWith(target_, brush_, chip.rect,
                        theme::kBookmarkItemHeight / 2.0f,
                        hovered ? theme::kLightBlue : theme::kIvoryAlt);
    }

    if (bookmark_format_ != nullptr && !chip.title.empty()) {
      const float pad = theme::kBookmarkItemPadding;
      const D2D1_RECT_F box =
          D2D1::RectF(static_cast<FLOAT>(chip.rect.left) + pad,
                      static_cast<FLOAT>(chip.rect.top),
                      static_cast<FLOAT>(chip.rect.right) - pad,
                      static_cast<FLOAT>(chip.rect.bottom));
      SetBrushColor(brush_, theme::kTextPrimary);
      target_->DrawTextW(chip.title.c_str(),
                         static_cast<UINT32>(chip.title.size()),
                         bookmark_format_, box, brush_);
    }
  }
}

void ShellRenderer::DrawSidebar() {
  if (EmptyRect(layout_.sidebar)) {
    return;
  }

  if (const SkinElement* panel = Element("sidebar")) {
    DrawSkinElement(target_, *panel, ToRectF(layout_.sidebar), panel->tile);
  } else {
    FillRectWith(target_, brush_, layout_.sidebar, theme::kIvoryAlt);
    StrokeRectWith(target_, brush_, layout_.sidebar, theme::kThinEdge, 1.0f);
  }

  // 卡片底板
  if (!EmptyRect(layout_.sidebar_section)) {
    if (const SkinElement* section = Element("sidebar_section")) {
      DrawSkinElement(target_, *section, ToRectF(layout_.sidebar_section),
                      section->tile);
    } else {
      StrokeRectWith(target_, brush_, layout_.sidebar_section,
                     theme::kThinEdge, 1.0f);
    }
  }

  const float pad = theme::kSidebarSectionPadding;

  // 小节标题 + 标题下的分隔线。
  //
  // 分隔线是 Fluent 卡片的标志：标题和内容属于两个层级，只靠间距分不开，
  // 一条 1px 的线立刻就把它们切开了。
  if (!EmptyRect(layout_.sidebar_section)) {
    const float title_top = static_cast<float>(layout_.sidebar_section.top);
    const float title_bottom = title_top + theme::kSidebarSectionTitleHeight;
    if (section_format_ != nullptr) {
      const D2D1_RECT_F box =
          D2D1::RectF(static_cast<FLOAT>(layout_.sidebar_section.left) + pad,
                      title_top,
                      static_cast<FLOAT>(layout_.sidebar_section.right) - pad,
                      title_bottom);
      SetBrushColor(brush_, theme::kTextPrimary);
      target_->DrawTextW(L"书签", 2, section_format_, box, brush_);
    }
    const RECT divider = {
        layout_.sidebar_section.left + static_cast<LONG>(std::lround(pad)),
        static_cast<LONG>(std::lround(title_bottom)),
        layout_.sidebar_section.right - static_cast<LONG>(std::lround(pad)),
        static_cast<LONG>(std::lround(title_bottom)) + 1};
    FillRectWith(target_, brush_, divider, theme::kDivider);
  }

  // 书签行
  const SkinElement* diamond = Element("diamond");
  for (size_t index = 0; index < sidebar_rows_.size(); ++index) {
    const BookmarkChip& row = sidebar_rows_[index];
    if (EmptyRect(row.rect)) {
      continue;
    }

    const bool hovered = hovered_sidebar_row_ == static_cast<int>(index);
    const bool pressed =
        pressed_sidebar_row_ == static_cast<int>(index) && hovered;
    if (hovered || pressed) {
      // Fluent 列表项的悬停块：左右各缩 4，上下各缩 2，圆角 4。
      const RECT plate = {row.rect.left + 4, row.rect.top + 2,
                          row.rect.right - 4, row.rect.bottom - 2};
      FillRoundRectWith(target_, brush_, plate, theme::kRadiusControl,
                        pressed ? theme::kLightBlue : theme::kHoverFill);
    }

    // 小菱形当项目符号。素材只有 18x18 的 logo，按比例缩小画。
    const float row_center =
        (static_cast<float>(row.rect.top) + static_cast<float>(row.rect.bottom)) /
        2.0f;
    if (diamond != nullptr && diamond->dip_width() > 0.0f) {
      const float ratio = kSidebarBulletSize / diamond->dip_width();
      const float bullet_left =
          static_cast<float>(row.rect.left) + kSidebarRowPadding;
      const D2D1_RECT_F bullet =
          D2D1::RectF(bullet_left, row_center - kSidebarBulletSize / 2.0f,
                      bullet_left + diamond->dip_width() * ratio,
                      row_center + kSidebarBulletSize / 2.0f);
      DrawSkinElement(target_, *diamond, bullet, diamond->tile);
    }

    if (row_format_ != nullptr && !row.title.empty()) {
      const float text_left = static_cast<float>(row.rect.left) +
                              kSidebarRowPadding + kSidebarBulletSize +
                              kSidebarBulletGap;
      const float text_right =
          static_cast<float>(row.rect.right) - kSidebarRowPadding;
      if (text_right > text_left + 4.0f) {
        const D2D1_RECT_F box =
            D2D1::RectF(text_left, static_cast<FLOAT>(row.rect.top), text_right,
                        static_cast<FLOAT>(row.rect.bottom));
        SetBrushColor(brush_, theme::kTextPrimary);
        target_->DrawTextW(row.title.c_str(),
                           static_cast<UINT32>(row.title.size()), row_format_,
                           box, brush_);
      }
    }
  }
}

void ShellRenderer::DrawStatus(float scale) {
  (void)scale;
  if (status_text_.empty() || status_format_ == nullptr) {
    return;
  }

  // 状态文字右对齐，落在标题和窗口按钮之间。左边从标题右边缘开始，
  // 标题居中之后这里正好是「菱形 → 标题」和「窗口按钮」之间最空的一段。
  const float right =
      static_cast<float>(layout_.minimize_button.left) - 10.0f;
  float left = right - 300.0f;
  if (title_format_ != nullptr) {
    left = std::max(left, TitleTextBox().right + 16.0f);
  }
  if (right <= left + 24.0f) {
    return;
  }

  const D2D1_RECT_F box =
      D2D1::RectF(left, 0.0f, right, theme::kTitleBarHeight);
  SetBrushColor(brush_, theme::kTextSecondary);
  target_->DrawTextW(status_text_.c_str(),
                     static_cast<UINT32>(status_text_.size()), status_format_,
                     box, brush_);
}

}  // namespace grancypher
