// Copyright 2026 Grancypher. All rights reserved.
//
// 旧版 settings.json 的强类型模型。
//
// 铁律：JSON 键名必须与旧版 C# 属性名逐字一致（System.Text.Json 默认策略，
// 输出 PascalCase），否则用户升级时配置全丢。
//
// 字段用 X-macro 声明，保证「结构体 / 读取 / 写入」三处永远同步——
// 91 个字段靠手抄迟早漏。

#ifndef GRANCYPHER_CORE_APP_SETTINGS_H_
#define GRANCYPHER_CORE_APP_SETTINGS_H_

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "base/values.h"

namespace grancypher {

inline constexpr char kDefaultHomeUrl[] =
    "https://game.granbluefantasy.jp/#mypage";
inline constexpr char kDefaultAccentColor[] = "#88AEE0";

// 枚举顺序必须与旧版一致：旧版注释明确要求「保留既有数值」。
enum class BookmarkBarMode { kIntegrated, kFloating, kTop, kBottom };
enum class BrowserGraphicsBackend { kDefault, kDirect3D11, kOpenGL };
enum class SidebarSection { kBookmarks, kTools, kNavigation };
enum class BookmarkFloatSide { kOpposite, kLeft, kRight };
enum class BookmarkFloatDisplay { kIcons, kFull, kIconsOnly };
enum class ColorMode { kLight, kDark, kSystem };
enum class AppLanguage {
  kSimplifiedChinese,
  kTraditionalChinese,
  kEnglish,
  kJapanese
};
enum class SurfaceMode { kSolid, kMica, kAcrylic, kMicaAlt };
enum class TarouDockMode { kNone, kLeft, kRight };
enum class TarouOpenMode { kSidebar, kPopup };
enum class GameFitMode { kAutomatic, kCompact, kStandard };
enum class TarouSidebarSide { kLeft, kRight };
enum class ProxyMode { kSystem, kDirect, kManual, kPac };
enum class BrowserUserAgentMode { kDefault, kAndroidChrome, kIosSafari };
enum class ExtensionSiteAccess {
  kRequestedSites,
  kSelectedSites,
  kNoSites
};

// 一个弹窗页面的几何记忆。旧版只记宽高，位置是新加的：太郎的窗口栏贴在
// 屏幕边上用，只还原大小不还原位置还是得每次拖一遍。
//
// 位置和 WindowX/WindowY 同一个道理用可空：副屏在主屏左边时 x 是负的，
// 0 是真实坐标，不能拿 0 当「没记过」。
struct PopupWindowSize {
  int width = 440;
  int height = 600;
  std::optional<int> x;
  std::optional<int> y;
};

struct Bookmark {
  std::string id;
  std::optional<std::string> parent_id;
  bool is_folder = false;
  bool show_in_sidebar = true;
  std::string icon_source;
  std::string icon_text;
  // 空 = 跟随当前强调色。旧版把建书签那一刻的强调色写死在这里，改主题色之后
  // 图标不跟着变，所以这里不再给默认值；绘制端（host/bookmark_visuals.cc）另外
  // 把老数据里的 #88AEE0 也按「跟随」处理。
  std::string icon_color;
  std::string title;
  std::string url;
};

// 动作名。与旧版 Models/ShortcutBindingEntry.cs 的 ShortcutActions 常量
// 一字不差——settings.json 里存的就是这些字符串，不能翻译。
namespace shortcut_actions {
inline constexpr char kBack[] = "Back";
inline constexpr char kForward[] = "Forward";
inline constexpr char kReload[] = "Reload";
inline constexpr char kHome[] = "Home";
inline constexpr char kQuickAccess[] = "QuickAccess";
inline constexpr char kIncreaseOpacity[] = "IncreaseOpacity";
inline constexpr char kDecreaseOpacity[] = "DecreaseOpacity";
inline constexpr char kToggleTransparency[] = "ToggleTransparency";
inline constexpr char kBossKey[] = "BossKey";
inline constexpr char kBookmark[] = "Bookmark";
}  // namespace shortcut_actions

struct ShortcutBindingEntry {
  std::string id;
  std::string gesture;
  std::string action = "Back";
  std::string bookmark_id;
};

struct BookmarkShortcutEntry {
  std::string id;
  std::string gesture;
  std::string bookmark_id;
};

struct BrowserExtensionEntry {
  std::string id;
  std::string folder_path;
  std::string name;
  std::string version;
  bool enabled = true;
  std::string extension_id;
  std::string popup_page;
  std::string options_page;
  std::string icon_path;
  std::string side_panel_page;
  bool pinned_to_toolbar = true;
  ExtensionSiteAccess site_access = ExtensionSiteAccess::kRequestedSites;
  std::vector<std::string> allowed_sites;
  bool allow_user_scripts = false;
  bool allow_file_access = false;
  std::vector<std::string> granted_optional_permissions;
  std::string manifest_key;
  std::string loaded_folder_path;
  std::string notification_audio_token;
};

// ---- 标量字段：F(类型标签, JSON 键, C++ 成员, 默认值) ----
#define GC_SETTINGS_SCALARS(F)                                        \
  F(Bool, MuteGameWindows, mute_game_windows, false)                  \
  F(Bool, CheckForUpdatesOnStartup, check_for_updates_on_startup,     \
    true)                                                             \
  F(Bool, AccelerateUpdateDownloads, accelerate_update_downloads, false) \
  F(String, SkippedStartupUpdateVersion,                              \
    skipped_startup_update_version, std::string())                    \
  F(String, ChangelogSeenVersion, changelog_seen_version,             \
    std::string())                                                    \
  F(String, HomeUrl, home_url, kDefaultHomeUrl)                       \
  F(String, QuickAccessUrl, quick_access_url, std::string())          \
  F(Double, PrimaryBrowserZoom, primary_browser_zoom, 1.0)            \
  F(Double, SecondaryBrowserZoom, secondary_browser_zoom, 1.0)        \
  F(String, ManualProxy, manual_proxy, "http://127.0.0.1:7890")       \
  F(String, PacUrl, pac_url, "http://127.0.0.1:8123/proxy.pac")       \
  F(Double, WindowOpacity, window_opacity, 1.0)                       \
  F(Double, LastTransparentOpacity, last_transparent_opacity, 0.8)    \
  F(Bool, AutoCropGameContentOnPageLoad,                              \
    auto_crop_game_content_on_page_load, true)                        \
  F(Bool, AutoFitGame, auto_fit_game, true)                           \
  F(Bool, AutoFitPopupLayout, auto_fit_popup_layout, true)            \
  F(Bool, AutoFitSizePreset, auto_fit_size_preset, true)              \
  F(Bool, AutoFitAfterWindowResize, auto_fit_after_window_resize, true)\
  F(Bool, AutoFitAfterSplitClose, auto_fit_after_split_close, true)   \
  F(Bool, AutoFlipDockedPanels, auto_flip_docked_panels, true)        \
  F(Bool, HidePageScrollbars, hide_page_scrollbars, false)            \
  F(Bool, ElementDraggingEnabled, element_dragging_enabled, false)    \
  F(Bool, ContextMenusDisabled, context_menus_disabled, true)         \
  F(Bool, SidebarOnLeft, sidebar_on_left, false)                      \
  F(Int, SidebarWidth, sidebar_width, 34)                             \
  F(Double, BookmarkBarScale, bookmark_bar_scale, 1.0)                \
  F(Bool, BookmarksAboveTools, bookmarks_above_tools, true)           \
  F(Double, SidebarSectionRatio, sidebar_section_ratio, 0.5)          \
  F(Bool, SidebarLayoutLocked, sidebar_layout_locked, false)          \
  F(Bool, BookmarkDragReorderEnabled, bookmark_drag_reorder_enabled,  \
    true)                                                             \
  F(Int, BookmarkEmbeddedMaxRows, bookmark_embedded_max_rows, 1)      \
  F(Bool, BookmarkFloatShowIcons, bookmark_float_show_icons, true)    \
  F(Bool, BookmarkFloatDocked, bookmark_float_docked, true)           \
  F(Bool, BookmarkFloatFollowOwner, bookmark_float_follow_owner, false) \
  F(Bool, BookmarkFloatDragHandleEnabled,                             \
    bookmark_float_drag_handle_enabled, true)                         \
  F(Bool, BookmarkFloatDragHandleOnTop,                               \
    bookmark_float_drag_handle_on_top, false)                         \
  F(Double, BookmarkFloatSurfaceTransparency,                         \
    bookmark_float_surface_transparency, 0.0)                         \
  F(Int, BookmarkFloatFullWidth, bookmark_float_full_width, 118)      \
  F(Int, BookmarkFloatIconWidth, bookmark_float_icon_width, 34)       \
  F(Double, BookmarkFloatOffsetX, bookmark_float_offset_x, 0.0)       \
  F(Double, BookmarkFloatOffsetY, bookmark_float_offset_y, 48.0)      \
  F(Double, MaterialStrength, material_strength, 1.0)                 \
  F(Bool, LowUsageMode, low_usage_mode, false)                        \
  F(String, AccentColor, accent_color, kDefaultAccentColor)           \
  F(Int, WindowWidth, window_width, 850)                              \
  F(Int, WindowHeight, window_height, 1100)                           \
  F(Bool, WindowAlwaysOnTop, window_always_on_top, false)             \
  F(String, TarouBackgroundPath, tarou_background_path, std::string())\
  F(Bool, TarouBackgroundOverlay, tarou_background_overlay, false)    \
  F(Double, TarouBackgroundOpacity, tarou_background_opacity, 0.5)    \
  F(Int, TarouBackgroundBrightness, tarou_background_brightness, 100) \
  F(Double, TarouCardOpacity, tarou_card_opacity, 1.0)                \
  F(Bool, TarouFollowAlwaysOnTop, tarou_follow_always_on_top, true)   \
  F(Bool, TarouGroupWithMainWindow, tarou_group_with_main_window, true) \
  F(Int, TarouSidebarWidth, tarou_sidebar_width, 320)                  \
  F(Int, ExtensionSidebarWidth, extension_sidebar_width, 320)          \
  F(String, BossKey, boss_key, std::string())                         \
  F(String, BackKey, back_key, std::string())                         \
  F(String, ForwardKey, forward_key, std::string())                   \
  F(String, ReloadKey, reload_key, std::string())                     \
  F(String, HomeKey, home_key, std::string())                         \
  F(String, IncreaseOpacityKey, increase_opacity_key, std::string())  \
  F(String, DecreaseOpacityKey, decrease_opacity_key, std::string())  \
  F(String, ToggleTransparencyKey, toggle_transparency_key,           \
    std::string())                                                    \
  F(String, BookmarkKey, bookmark_key, std::string())                 \
  F(String, ShortcutBookmarkId, shortcut_bookmark_id, std::string())  \
  F(Bool, SplitViewNewPaneOnLeft, split_view_new_pane_on_left, false) \
  F(Bool, StartInSplitView, start_in_split_view, false)               \
  F(Bool, LocalCacheEnabled, local_cache_enabled, true)               \
  F(Bool, MemoryCacheEnabled, memory_cache_enabled, false)            \
  F(Int, MemoryCacheLimitMiB, memory_cache_limit_mib, 64)             \
  F(Bool, BackgroundCacheDownloadsPaused,                             \
    background_cache_downloads_paused, false)                         \
  F(Bool, PagePrefetchEnabled, page_prefetch_enabled, false)          \
  F(Bool, DependencyPrefetchEnabled, dependency_prefetch_enabled,     \
    false)                                                            \
  F(String, CacheDirectory, cache_directory, std::string())           \
  F(String, CookiesDirectory, cookies_directory, std::string())       \
  F(String, ProgramDataDirectory, program_data_directory,             \
    std::string())                                                    \
  F(Bool, HardwareAccelerationEnabled,                               \
    hardware_acceleration_enabled, true)                             \
  F(Bool, HighDpiOptimizationEnabled, high_dpi_optimization_enabled, true) \
  F(Bool, PreferHighPerformanceGpu, prefer_high_performance_gpu, false) \
  F(String, GraphicsAdapterId, graphics_adapter_id, std::string())     \
  F(Bool, ChromeExtensionsEnabled, chrome_extensions_enabled, false)  \
  F(Bool, ExtensionsDeveloperMode, extensions_developer_mode, true)   \
  F(Bool, ExtensionsDeveloperModeInitialized,                         \
    extensions_developer_mode_initialized, false)                     \
  F(Bool, DeveloperMode, developer_mode, false)                       \
  F(Bool, SilentDebuggerExtensionApiEnabled,                          \
    silent_debugger_extension_api_enabled, true)                      \
  F(Bool, DisguiseProcessName, disguise_process_name, false)          \
  F(Bool, RuntimeLogEnabled, runtime_log_enabled, false)

// ---- 枚举字段：F(枚举类型, JSON 键, C++ 成员, 默认值, 名称表) ----
#define GC_SETTINGS_ENUMS(F)                                          \
  F(BrowserUserAgentMode, UserAgentMode, user_agent_mode,             \
    BrowserUserAgentMode::kDefault, kBrowserUserAgentModeNames)       \
  F(ProxyMode, ProxyMode, proxy_mode, ProxyMode::kSystem,             \
    kProxyModeNames)                                                  \
  F(BookmarkBarMode, BookmarkBarMode, bookmark_bar_mode,              \
    BookmarkBarMode::kIntegrated, kBookmarkBarModeNames)              \
  F(BookmarkFloatSide, BookmarkFloatSide, bookmark_float_side,        \
    BookmarkFloatSide::kOpposite, kBookmarkFloatSideNames)            \
  F(BookmarkFloatDisplay, BookmarkFloatDisplay, bookmark_float_display, \
    BookmarkFloatDisplay::kIcons, kBookmarkFloatDisplayNames)         \
  F(BookmarkFloatDisplay, BookmarkEmbeddedDisplay,                    \
    bookmark_embedded_display, BookmarkFloatDisplay::kIcons,          \
    kBookmarkFloatDisplayNames)                                       \
  F(ColorMode, ColorMode, color_mode, ColorMode::kLight,              \
    kColorModeNames)                                                  \
  F(AppLanguage, Language, language,                                  \
    AppLanguage::kSimplifiedChinese, kAppLanguageNames)               \
  F(SurfaceMode, SurfaceMode, surface_mode, SurfaceMode::kSolid,      \
    kSurfaceModeNames)                                                \
  F(TarouDockMode, TarouDockMode, tarou_dock_mode,                    \
    TarouDockMode::kNone, kTarouDockModeNames)                        \
  F(TarouOpenMode, TarouOpenMode, tarou_open_mode,                    \
    TarouOpenMode::kSidebar, kTarouOpenModeNames)                      \
  F(GameFitMode, GameFitMode, game_fit_mode,                           \
    GameFitMode::kAutomatic, kGameFitModeNames)                       \
  F(TarouSidebarSide, TarouSidebarSide, tarou_sidebar_side,            \
    TarouSidebarSide::kRight, kTarouSidebarSideNames)                  \
  F(BrowserGraphicsBackend, GraphicsBackend, graphics_backend,        \
    BrowserGraphicsBackend::kDefault, kBrowserGraphicsBackendNames)

#define GC_TYPE_Bool bool
#define GC_TYPE_Int int
#define GC_TYPE_Double double
#define GC_TYPE_String std::string

struct AppSettings {
#define GC_DECLARE_SCALAR(tag, key, member, def) GC_TYPE_##tag member = def;
#define GC_DECLARE_ENUM(type, key, member, def, names) type member = def;
  GC_SETTINGS_SCALARS(GC_DECLARE_SCALAR)
  GC_SETTINGS_ENUMS(GC_DECLARE_ENUM)
#undef GC_DECLARE_SCALAR
#undef GC_DECLARE_ENUM

  // 复杂字段（列表 / 映射 / 可空）单独处理。
  std::vector<SidebarSection> sidebar_section_order = {
      SidebarSection::kBookmarks, SidebarSection::kTools,
      SidebarSection::kNavigation};
  std::map<SidebarSection, double> sidebar_section_weights;
  std::vector<std::string> navigation_order = {
      "navigation:quick-access", "navigation:back", "navigation:reload",
      "navigation:home"};
  std::optional<int> window_x;
  std::optional<int> window_y;
  std::map<std::string, PopupWindowSize> tarou_window_sizes;
  std::vector<ShortcutBindingEntry> shortcut_bindings;
  std::vector<BookmarkShortcutEntry> bookmark_shortcuts;
  std::vector<std::string> extension_folders;
  // 已停用的扩展目录。extension_folders 保留全部已安装扩展，启动时只装
  // 不在这个列表里的——这样停用后扩展仍然留在管理器里，符合 Chrome 的
  // 「已停用」语义。内核没有运行时停用接口，所以状态在重启后生效。
  std::vector<std::string> disabled_extension_folders;
  std::vector<BrowserExtensionEntry> extensions;
  std::vector<std::string> tool_order;
  std::vector<std::string> hidden_tools;
  std::vector<Bookmark> bookmarks;

  // 旧版用 [JsonExtensionData] 保留未知键。这里必须照做，
  // 否则用户从新版降级回旧版会丢设置。
  base::Value::Dict unknown_fields;

  // 加载时 settings.json 里是否存在 "Bookmarks" 这个键。
  //
  // 0.3.5 起书签搬到了 bookmarks.json，settings.json 里通常没有它。
  // 写回时必须保持「没有」的状态：否则旧版读到空的 Bookmarks 数组、
  // 而 bookmarks.json 又恰好缺失时，用户书签会被清空。
  // 不是序列化字段，不写进 JSON。
  bool had_settings_bookmarks = false;
};

// 读取旧版 settings.json。失败时返回 std::nullopt 并写 |error|。
// 缺字段一律回落到默认值，不视为失败（旧版本文件本来就不全）。
std::optional<AppSettings> LoadSettings(const base::FilePath& path,
                                        std::string* error);

// 严格校验一份 settings.json 是不是「旧版能读的配置」。
//
// E5 目录迁移的 Existing 模式允许用户指向一个已有配置的目录。旧版在这里
// 走 System.Text.Json 反序列化：至少有一个已知属性、已知属性不能是 null
// （WindowX/WindowY 可空）、标量类型要匹配、枚举名要合法，否则整份配置
// 无效——不能把半个破文件当成账户接管。
//
// 本函数复刻这套判断（未知键不参与，旧版靠 JsonExtensionData 保留它们）。
// 失败时写 |error|，成功返回 true 且不改动 |dict|。
bool ValidateSettingsDocument(const base::Value::Dict& dict,
                              std::string* error);

// 写回。|unknown_fields| 里未被显式覆盖的键会原样写回。
bool SaveSettings(const base::FilePath& path,
                  const AppSettings& settings,
                  std::string* error);

// ---- 备份与还原（E6）----
//
// 与旧版 SettingsService.ExportSettingsAsync / ImportSettingsAsync 对齐：
//   * 设置备份不含书签，也不含配置目录 / Cookies 路径；
//   * 文件带 "BackupType": "Grancypher.Settings"，还原时据此拒绝普通 JSON；
//   * 还原保留当前书签、当前配置目录与 Cookies 路径，避免指到别人机器上。
// 书签单独备份/还原，直接复用 SaveBookmarks / LoadBookmarks。
inline constexpr char kSettingsBackupType[] = "Grancypher.Settings";

bool ExportSettingsBackup(const AppSettings& settings,
                          const base::FilePath& path,
                          std::string* error);

// 成功时返回还原后的设置。|current| 用于保留本机专属字段和未知键。
std::optional<AppSettings> ImportSettingsBackup(const base::FilePath& path,
                                                const AppSettings& current,
                                                std::string* error);

// ---- 侧栏按钮 ----
//
// ToolOrder / NavigationOrder 是旧版就有的两个字符串列表，存的是按钮 id
// （"navigation:back"、"settings"、"extension:xxx"）。旧版在
// MainWindow.Tools.cs 里按「认识的 id 保留原顺序、缺的补在默认位置」重建。
// 外壳只认自己注册过的 id，所以这里把那段归一化抽成纯函数，侧栏和设置页
// 用同一份顺序，避免两处各补一套。
//
// 未知 id（旧版有、新版还没有的功能，例如 "accounts"、"split"）直接丢弃：
// 它们不会凭空出现一个按钮，也不会把顺序里的合法项挤掉。
std::vector<std::string> NormalizeItemOrder(
    const std::vector<std::string>& order,
    const std::vector<std::string>& known);

// 导航段的顺序。旧版没有「前进」按钮（NavigationOrder 的默认值里也没有），
// 老配置归一化后 forward 会被补到末尾。放在刷新后面很别扭，所以这里在
// 「配置本身没提到 forward」时把它挪到 back 后面；用户一旦在设置页里排过
// 序，配置里就有了 forward，不再干预。
std::vector<std::string> NormalizeNavigationOrder(
    const std::vector<std::string>& order,
    const std::vector<std::string>& known);

// ---- 快捷键 ----
//
// 旧版 SettingsService.Normalize 把标量字段（BackKey / ForwardKey / ...）
// 折叠进 ShortcutBindings 列表，之后只认列表。列表化之前写入的 settings.json
// 里没有列表、只有标量，所以外壳必须能在两种形态下运行。

// 规范化手势串，规则与旧版 ShortcutService.Normalize 一致：
//   * 修饰键只认 Ctrl / Alt / Shift，按这个顺序输出（Meta/Win 丢弃）；
//   * 鼠标键别名统一成 Mouse1..Mouse5（左/右/中/侧键）；
//   * "ArrowLeft" → "Left"，单字符统一大写。
// 空串、只有修饰键的组合返回空串。
std::string NormalizeShortcutGesture(const std::string& gesture);

// Legacy shortcut policy: unique gestures, reserved keys, keyboard-only boss
// keys with a modifier. Empty gestures are unfinished rows and are allowed.
bool ValidateShortcutBindings(const std::vector<ShortcutBindingEntry>& bindings,
                              std::string* error);

// 运行时使用的有效绑定。settings.shortcut_bindings 非空就以它为准；
// 为空时按旧版规则从标量字段与 BookmarkShortcuts 现场迁移（只返回副本，
// 不改 settings）。返回的 gesture 已经规范化。
std::vector<ShortcutBindingEntry> EffectiveShortcutBindings(
    const AppSettings& settings);

// 把旧式标量和 BookmarkShortcuts 折叠进 shortcut_bindings，并清空旧字段
// （与旧版 Normalize 相同，避免用户删光列表后又从标量里「复活」）。
// 已有列表时只做规范化与补齐 Id。保存设置前调用一次。
void MigrateLegacyShortcutBindings(AppSettings* settings);

// 旧版把书签放在 settings.json 的 Bookmarks 里；0.3.5 起拆成 bookmarks.json。
// 这里提供单独的读写，加载逻辑优先 bookmarks.json。
std::optional<std::vector<Bookmark>> LoadBookmarks(const base::FilePath& path,
                                                   std::string* error);
bool SaveBookmarks(const base::FilePath& path,
                   const std::vector<Bookmark>& bookmarks,
                   std::string* error);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_APP_SETTINGS_H_
