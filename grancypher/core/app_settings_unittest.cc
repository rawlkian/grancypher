// Copyright 2026 Grancypher. All rights reserved.
//
// app_settings 单测：把「旧版 settings.json 能被读懂、改完还能被旧版读懂」
// 这件事钉死。这是升级不丢配置的唯一保证。

#include "grancypher/core/app_settings.h"

#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/json/json_reader.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

// 一份贴近旧版真实输出的样本：PascalCase 键、枚举写字符串、书签内联。
constexpr char kLegacySettings[] = R"({
  "MuteGameWindows": true,
  "HomeUrl": "https://example.invalid/#mypage",
  "WindowWidth": 900,
  "WindowHeight": 1200,
  "WindowX": 120,
  "Language": "Japanese",
  "ColorMode": "Dark",
  "BookmarkBarMode": "Floating",
  "SidebarWidth": 40,
  "MaterialStrength": 0.5,
  "SidebarSectionOrder": ["Navigation", "Bookmarks"],
  "ShortcutBindings": [{"Id": "reload", "Gesture": "Ctrl+R"}],
  "Bookmarks": [{
    "Id": "b1",
    "ParentId": null,
    "IsFolder": false,
    "ShowInSidebar": true,
    "IconSource": "",
    "IconText": "G",
    "IconColor": "#123456",
    "Title": "GBF",
    "Url": "https://gbf.example/"
  }]
})";

class AppSettingsTest : public testing::Test {
 protected:
  void SetUp() override { ASSERT_TRUE(temp_dir_.CreateUniqueTempDir()); }

  base::FilePath Path(const char* name) const {
    return temp_dir_.GetPath().AppendASCII(name);
  }

  std::string ReadFile(const base::FilePath& path) const {
    std::string contents;
    EXPECT_TRUE(base::ReadFileToString(path, &contents));
    return contents;
  }

  base::ScopedTempDir temp_dir_;
};

TEST_F(AppSettingsTest, IconsOnlyFloatingDisplaySurvivesSaveAndLoad) {
  AppSettings settings;
  settings.bookmark_float_display = BookmarkFloatDisplay::kIconsOnly;
  const auto path = Path("icons-only.json");
  std::string error;
  ASSERT_TRUE(SaveSettings(path, settings, &error)) << error;
  const auto loaded = LoadSettings(path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  EXPECT_EQ(BookmarkFloatDisplay::kIconsOnly, loaded->bookmark_float_display);
}

TEST_F(AppSettingsTest, TarouOpeningAndDockingSurviveSaveAndLoad) {
  AppSettings settings;
  EXPECT_EQ(TarouOpenMode::kSidebar, settings.tarou_open_mode);
  EXPECT_TRUE(settings.tarou_group_with_main_window);
  settings.tarou_open_mode = TarouOpenMode::kPopup;
  settings.tarou_group_with_main_window = false;
  settings.tarou_dock_mode = TarouDockMode::kLeft;
  settings.tarou_window_sizes["tarou-panel"] = {420, 720, 123, 78};
  const auto path = Path("tarou.json");
  std::string error;
  ASSERT_TRUE(SaveSettings(path, settings, &error)) << error;
  const auto loaded = LoadSettings(path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  EXPECT_EQ(TarouOpenMode::kPopup, loaded->tarou_open_mode);
  EXPECT_FALSE(loaded->tarou_group_with_main_window);
  EXPECT_EQ(TarouDockMode::kLeft, loaded->tarou_dock_mode);
  ASSERT_EQ(1u, loaded->tarou_window_sizes.size());
  EXPECT_EQ(123, *loaded->tarou_window_sizes.at("tarou-panel").x);
}

TEST_F(AppSettingsTest, ExtensionSidebarWidthsSurviveSaveAndLoad) {
  AppSettings settings;
  EXPECT_EQ(320, settings.tarou_sidebar_width);
  EXPECT_EQ(320, settings.extension_sidebar_width);
  settings.tarou_sidebar_width = 460;
  settings.extension_sidebar_width = 380;
  const auto path = Path("sidebar-widths.json");
  std::string error;
  ASSERT_TRUE(SaveSettings(path, settings, &error)) << error;
  const auto loaded = LoadSettings(path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  EXPECT_EQ(460, loaded->tarou_sidebar_width);
  EXPECT_EQ(380, loaded->extension_sidebar_width);
}

TEST_F(AppSettingsTest, ExtensionsDeveloperModeDefaultsOnAndCanBeTurnedOff) {
  const base::FilePath legacy = Path("legacy-dev-mode.json");
  ASSERT_TRUE(base::WriteFile(
      legacy, R"({"ExtensionsDeveloperMode": false, "WindowWidth": 640})"));
  std::string error;
  const auto migrated = LoadSettings(legacy, &error);
  ASSERT_TRUE(migrated.has_value()) << error;
  EXPECT_TRUE(migrated->extensions_developer_mode);
  EXPECT_TRUE(migrated->extensions_developer_mode_initialized);

  AppSettings settings = *migrated;
  settings.extensions_developer_mode = false;
  const base::FilePath saved = Path("saved-dev-mode.json");
  ASSERT_TRUE(SaveSettings(saved, settings, &error)) << error;
  const auto loaded = LoadSettings(saved, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  EXPECT_FALSE(loaded->extensions_developer_mode);
  EXPECT_TRUE(loaded->extensions_developer_mode_initialized);
}

TEST_F(AppSettingsTest, LoadsLegacySettingsFile) {
  const base::FilePath path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(path, kLegacySettings));

  std::string error;
  const std::optional<AppSettings> settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;

  EXPECT_TRUE(settings->mute_game_windows);
  EXPECT_EQ("https://example.invalid/#mypage", settings->home_url);
  EXPECT_EQ(900, settings->window_width);
  EXPECT_EQ(1200, settings->window_height);
  ASSERT_TRUE(settings->window_x.has_value());
  EXPECT_EQ(120, *settings->window_x);
  EXPECT_FALSE(settings->window_y.has_value());
  EXPECT_EQ(AppLanguage::kJapanese, settings->language);
  EXPECT_EQ(ColorMode::kDark, settings->color_mode);
  EXPECT_EQ(BookmarkBarMode::kFloating, settings->bookmark_bar_mode);
  EXPECT_EQ(40, settings->sidebar_width);
  EXPECT_DOUBLE_EQ(0.5, settings->material_strength);

  ASSERT_EQ(2u, settings->sidebar_section_order.size());
  EXPECT_EQ(SidebarSection::kNavigation, settings->sidebar_section_order[0]);
  EXPECT_EQ(SidebarSection::kBookmarks, settings->sidebar_section_order[1]);

  ASSERT_EQ(1u, settings->shortcut_bindings.size());
  EXPECT_EQ("reload", settings->shortcut_bindings[0].id);
  EXPECT_EQ("Ctrl+R", settings->shortcut_bindings[0].gesture);

  ASSERT_EQ(1u, settings->bookmarks.size());
  EXPECT_EQ("b1", settings->bookmarks[0].id);
  EXPECT_FALSE(settings->bookmarks[0].parent_id.has_value());
  EXPECT_EQ("#123456", settings->bookmarks[0].icon_color);
  EXPECT_EQ("https://gbf.example/", settings->bookmarks[0].url);
}

TEST_F(AppSettingsTest, MissingFieldsUseDefaults) {
  const base::FilePath path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(path, R"({"WindowWidth": 640})"));

  std::string error;
  const std::optional<AppSettings> settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  EXPECT_EQ(640, settings->window_width);
  // 其余字段回落到默认值，而不是报错。
  EXPECT_TRUE(settings->hardware_acceleration_enabled);
  EXPECT_EQ(kDefaultHomeUrl, settings->home_url);
  EXPECT_EQ(AppLanguage::kSimplifiedChinese, settings->language);
  // 旧版 AppSettings.cs: WindowWidth = 850, WindowHeight = 1100。
  // 这两个数容易记反，之前这条断言就写反过。
  EXPECT_EQ(1100, settings->window_height);
  EXPECT_TRUE(settings->bookmark_drag_reorder_enabled);
}

TEST_F(AppSettingsTest, HardwareAccelerationChoiceSurvivesRestart) {
  const auto path = Path("settings.json");
  AppSettings settings;
  EXPECT_TRUE(settings.hardware_acceleration_enabled);
  EXPECT_FALSE(settings.prefer_high_performance_gpu);
  settings.prefer_high_performance_gpu = true;
  settings.graphics_adapter_id = "000010de:00002520:00000000:00000001";
  settings.hardware_acceleration_enabled = false;
  settings.graphics_backend = BrowserGraphicsBackend::kOpenGL;
  std::string error;
  ASSERT_TRUE(SaveSettings(path, settings, &error)) << error;
  const auto loaded = LoadSettings(path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  EXPECT_FALSE(loaded->hardware_acceleration_enabled);
  EXPECT_TRUE(loaded->prefer_high_performance_gpu);
  EXPECT_EQ(settings.graphics_adapter_id, loaded->graphics_adapter_id);
  EXPECT_EQ(BrowserGraphicsBackend::kOpenGL, loaded->graphics_backend);
}

TEST_F(AppSettingsTest, LegacyGraphicsOverridesKeepTheirEffectiveState) {
  const auto path = Path("settings.json");
  for (const bool was_enabled : {false, true}) {
    const std::string json = std::string("{\"DeveloperMode\": ") +
        (was_enabled ? "true" : "false") + R"(,
          "GraphicsBackend": "OpenGL",
          "GraphicsAdapterId": "saved-hardware-id",
          "PreferHighPerformanceGpu": true,
          "ExtensionsDeveloperMode": false,
          "ExtensionsDeveloperModeInitialized": true
        })";
    ASSERT_TRUE(base::WriteFile(path, json));
    auto loaded = LoadSettings(path, nullptr);
    ASSERT_TRUE(loaded.has_value());
    EXPECT_EQ(was_enabled ? BrowserGraphicsBackend::kOpenGL
                          : BrowserGraphicsBackend::kDefault,
              loaded->graphics_backend);
    EXPECT_EQ(was_enabled ? "saved-hardware-id" : "", loaded->graphics_adapter_id);
    EXPECT_EQ(was_enabled, loaded->prefer_high_performance_gpu);
    EXPECT_FALSE(loaded->extensions_developer_mode);

    loaded->graphics_adapter_id = "new-hardware-id";
    ASSERT_TRUE(SaveSettings(path, *loaded, nullptr));
    EXPECT_EQ(std::string::npos, ReadFile(path).find("\"DeveloperMode\""));
    const auto reloaded = LoadSettings(path, nullptr);
    ASSERT_TRUE(reloaded.has_value());
    EXPECT_EQ("new-hardware-id", reloaded->graphics_adapter_id);
  }
}

// 低占用模式：默认关，且必须能存住（外壳只读这一个开关）。
TEST_F(AppSettingsTest, LowUsageModeRoundTrips) {
  const auto path = Path("settings.json");
  AppSettings settings;
  EXPECT_FALSE(settings.low_usage_mode);
  settings.low_usage_mode = true;
  std::string error;
  ASSERT_TRUE(SaveSettings(path, settings, &error)) << error;

  const auto loaded = LoadSettings(path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  EXPECT_TRUE(loaded->low_usage_mode);

  // 旧配置没有这个键时回落到关闭，不能判成非法文档。
  ASSERT_TRUE(base::WriteFile(path, R"({"SurfaceMode": "Mica"})"));
  const auto legacy = LoadSettings(path, &error);
  ASSERT_TRUE(legacy.has_value()) << error;
  EXPECT_FALSE(legacy->low_usage_mode);
}

// 弹窗几何记忆。旧版只有 Width/Height，位置是新加的：读旧条目不能报缺字段，
// 写回时没记过位置就不写 X/Y（否则旧版降级回来会读到 null）。
TEST_F(AppSettingsTest, PopupGeometryRoundTripsPosition) {
  const auto path = Path("settings.json");
  std::string error;
  ASSERT_TRUE(base::WriteFile(path, R"({"TarouWindowSizes": {
      "/src/views/popup/main.html": {"Width": 1251, "Height": 1377}}})"));
  const auto legacy = LoadSettings(path, &error);
  ASSERT_TRUE(legacy.has_value()) << error;
  const auto& legacy_size =
      legacy->tarou_window_sizes.at("/src/views/popup/main.html");
  EXPECT_EQ(1251, legacy_size.width);
  EXPECT_FALSE(legacy_size.x.has_value());

  AppSettings settings = *legacy;
  PopupWindowSize moved;
  moved.width = 360;
  moved.height = 800;
  moved.x = -1280;  // 副屏在主屏左边：负坐标是合法的，不能当哨兵。
  moved.y = 40;
  settings.tarou_window_sizes["llcdec/src/views/popup/main.html?WindowPanel"] = moved;
  ASSERT_TRUE(SaveSettings(path, settings, &error)) << error;

  const auto loaded = LoadSettings(path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  const auto& size = loaded->tarou_window_sizes.at(
      "llcdec/src/views/popup/main.html?WindowPanel");
  EXPECT_EQ(360, size.width);
  EXPECT_EQ(800, size.height);
  ASSERT_TRUE(size.x.has_value());
  ASSERT_TRUE(size.y.has_value());
  EXPECT_EQ(-1280, *size.x);
  EXPECT_EQ(40, *size.y);
  EXPECT_EQ(std::string::npos, ReadFile(path).find("\"X\": null"));
}

TEST_F(AppSettingsTest, UnknownEnumFallsBackToDefault) {
  const base::FilePath path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(path, R"({"ColorMode": "Sepia"})"));

  std::string error;
  const std::optional<AppSettings> settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  EXPECT_EQ(ColorMode::kLight, settings->color_mode);
}

TEST_F(AppSettingsTest, DirectProxyRoundTrips) {
  const base::FilePath path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(path, R"({"ProxyMode": "Direct"})"));

  std::string error;
  std::optional<AppSettings> settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  EXPECT_EQ(ProxyMode::kDirect, settings->proxy_mode);

  ASSERT_TRUE(SaveSettings(path, *settings, &error)) << error;
  EXPECT_NE(std::string::npos,
            ReadFile(path).find("\"ProxyMode\": \"Direct\""));
}

TEST_F(AppSettingsTest, UnknownKeysSurviveRoundTrip) {
  const base::FilePath path = Path("settings.json");
  // 模拟「新版写过的字段，旧版不认识」以及「旧版有、新版还没建模」的键。
  ASSERT_TRUE(base::WriteFile(path, R"({
    "WindowWidth": 777,
    "FutureFeatureEnabled": true,
    "NestedFuture": {"A": 1, "B": ["x", "y"]}
  })"));

  std::string error;
  std::optional<AppSettings> settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  settings->window_width = 888;
  ASSERT_TRUE(SaveSettings(path, *settings, &error)) << error;

  const std::string saved = ReadFile(path);
  // 未知键必须原样留在文件里，否则用户降级回旧版会丢数据。
  EXPECT_NE(std::string_view::npos,
            std::string_view(saved).find("\"FutureFeatureEnabled\": true"));
  EXPECT_NE(std::string_view::npos,
            std::string_view(saved).find("\"NestedFuture\""));

  // 再读一遍：改动生效，未知键还在。
  settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  EXPECT_EQ(888, settings->window_width);
  EXPECT_TRUE(settings->unknown_fields.contains("FutureFeatureEnabled"));
}

TEST_F(AppSettingsTest, RetiredUserScriptsRemainOpaqueAndExtensionGrantIsKept) {
  const base::FilePath path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(path, R"({
    "UserScripts": [{"Id":"old-script","Enabled":true,"Source":"legacy-script-body"}],
    "Extensions": [{"Id":"manager","AllowUserScripts":true}]
  })"));
  std::string error;
  const auto settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  EXPECT_TRUE(settings->unknown_fields.contains("UserScripts"));
  ASSERT_EQ(1u, settings->extensions.size());
  EXPECT_TRUE(settings->extensions.front().allow_user_scripts);
  ASSERT_TRUE(SaveSettings(path, *settings, &error)) << error;
  EXPECT_NE(std::string::npos, ReadFile(path).find("legacy-script-body"));
}

TEST_F(AppSettingsTest, SaveWritesEveryKnownKey) {
  // 旧版写入是全量覆盖（CreateSettingsDocument），新版必须一致：
  // 否则旧版读到缺键会当成默认值，用户会觉得设置「被重置」。
  const base::FilePath path = Path("settings.json");
  AppSettings settings;
  std::string error;
  ASSERT_TRUE(SaveSettings(path, settings, &error)) << error;

  const std::string saved = ReadFile(path);
  for (const char* key :
       {"MuteGameWindows", "HomeUrl", "WindowWidth", "Language", "ColorMode",
        "SidebarSectionOrder", "ShortcutBindings", "Bookmarks",
        "Extensions", "TarouWindowSizes", "AccentColor"}) {
    EXPECT_NE(std::string_view::npos, std::string_view(saved).find(key))
        << "缺少键：" << key;
  }

  // 枚举按字符串写（旧版挂了 JsonStringEnumConverter）。
  EXPECT_NE(std::string_view::npos,
            std::string_view(saved).find("\"SimplifiedChinese\""));
}

TEST_F(AppSettingsTest, BookmarksLiveInTheirOwnFile) {
  const base::FilePath path = Path("bookmarks.json");
  std::vector<Bookmark> bookmarks(2);
  bookmarks[0].id = "folder";
  bookmarks[0].title = "常用";
  bookmarks[0].is_folder = true;
  bookmarks[1].id = "child";
  bookmarks[1].parent_id = "folder";
  bookmarks[1].url = "https://gbf.example/";
  bookmarks[1].icon_text = "GB";

  std::string error;
  ASSERT_TRUE(SaveBookmarks(path, bookmarks, &error)) << error;
  const std::optional<std::vector<Bookmark>> loaded =
      LoadBookmarks(path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;
  ASSERT_EQ(2u, loaded->size());
  EXPECT_TRUE((*loaded)[0].is_folder);
  ASSERT_TRUE((*loaded)[1].parent_id.has_value());
  EXPECT_EQ("folder", *(*loaded)[1].parent_id);
}

// 0.3.5 起书签搬到了 bookmarks.json。如果 settings.json 里本来没有
// Bookmarks 这个键，写回时就不能补一个空数组——旧版读到空 Bookmarks、
// 而 bookmarks.json 又恰好缺失/损坏时，用户书签会被清空。
TEST_F(AppSettingsTest, DoesNotInventEmptyBookmarksKey) {
  const base::FilePath path = Path("settings.json");
  // 没有 Bookmarks 键的最小文件。
  ASSERT_TRUE(base::WriteFile(path, R"({"HomeUrl":"https://a.invalid/"})"));

  std::string error;
  const std::optional<AppSettings> settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  EXPECT_FALSE(settings->had_settings_bookmarks);
  EXPECT_TRUE(settings->bookmarks.empty());

  ASSERT_TRUE(SaveSettings(path, *settings, &error)) << error;
  const std::string saved = ReadFile(path);
  // 注意要连冒号一起找：SidebarSectionOrder 里也有 "Bookmarks" 这个
  // 枚举名，只搜单词会误判。
  EXPECT_EQ(std::string_view::npos,
            std::string_view(saved).find("\"Bookmarks\":"))
      << "不该凭空写出 Bookmarks 键：" << saved;
}

// 反过来：原文件里有 Bookmarks（0.3.5 之前的布局）就必须保留，
// 否则老用户升级后 settings.json 里的书签会消失。
TEST_F(AppSettingsTest, KeepsLegacyBookmarksKey) {
  const base::FilePath path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(path, R"({
    "Bookmarks": [{"Id":"a","Title":"A","Url":"https://a.invalid/"}]
  })"));

  std::string error;
  const std::optional<AppSettings> settings = LoadSettings(path, &error);
  ASSERT_TRUE(settings.has_value()) << error;
  EXPECT_TRUE(settings->had_settings_bookmarks);
  ASSERT_EQ(1u, settings->bookmarks.size());

  ASSERT_TRUE(SaveSettings(path, *settings, &error)) << error;
  const std::string saved = ReadFile(path);
  EXPECT_NE(std::string_view::npos,
            std::string_view(saved).find("\"Bookmarks\":"));
  EXPECT_NE(std::string_view::npos, std::string_view(saved).find("a.invalid"));
}

// ---- 侧栏按钮顺序 ----

TEST_F(AppSettingsTest, NormalizeItemOrderKeepsKnownAndAppendsMissing) {
  const std::vector<std::string> known = {"back", "reload", "home", "settings"};
  // 认识的按 settings 顺序保留，缺的按注册顺序补在后面。
  EXPECT_EQ((std::vector<std::string>{"home", "back", "reload", "settings"}),
            NormalizeItemOrder({"home", "back"}, known));
  // 未知 id（旧版有、新版没有的功能）丢弃，不占位置。
  EXPECT_EQ((std::vector<std::string>{"reload", "back", "home", "settings"}),
            NormalizeItemOrder({"accounts", "reload", "split", "back"}, known));
  // 重复项只保留第一次。
  EXPECT_EQ((std::vector<std::string>{"settings", "back", "reload", "home"}),
            NormalizeItemOrder({"settings", "back", "settings"}, known));
  // 空列表 = 注册顺序。
  EXPECT_EQ(known, NormalizeItemOrder({}, known));
  // 空 id 不参与。
  EXPECT_EQ(known, NormalizeItemOrder({"", ""}, known));
}

TEST_F(AppSettingsTest, NormalizeNavigationOrderPutsForwardAfterBack) {
  const std::vector<std::string> known = {"navigation:back", "navigation:forward",
                                          "navigation:reload",
                                          "navigation:home"};
  // 旧配置没有 forward：补在 back 后面，而不是列表末尾。
  EXPECT_EQ((std::vector<std::string>{"navigation:back", "navigation:forward",
                                      "navigation:reload", "navigation:home"}),
            NormalizeNavigationOrder({"navigation:back", "navigation:reload",
                                      "navigation:home"},
                                     known));
  // 配置里已经有 forward：尊重用户的排序。
  EXPECT_EQ((std::vector<std::string>{"navigation:reload", "navigation:back",
                                      "navigation:home", "navigation:forward"}),
            NormalizeNavigationOrder({"navigation:reload", "navigation:back",
                                      "navigation:home", "navigation:forward"},
                                     known));
}

// ---- 快捷键：手势规范化与旧字段迁移 ----

TEST_F(AppSettingsTest, NormalizeShortcutGestureMatchesLegacyRules) {
  // 修饰键顺序固定、大小写不敏感。
  EXPECT_EQ("Ctrl+Alt+Shift+H",
            NormalizeShortcutGesture("shift+alt+ctrl+h"));
  // 鼠标键别名统一成 MouseN。
  EXPECT_EQ("Mouse4", NormalizeShortcutGesture("XButton1"));
  EXPECT_EQ("Ctrl+Mouse2", NormalizeShortcutGesture("control+rightbutton"));
  EXPECT_EQ("Alt+Mouse5", NormalizeShortcutGesture("Alt + mousebutton5"));
  // 方向键去掉 CEF/Qt 的 Arrow 前缀。
  EXPECT_EQ("Left", NormalizeShortcutGesture("ArrowLeft"));
  EXPECT_EQ("Ctrl+Up", NormalizeShortcutGesture("Ctrl+ArrowUp"));
  // 空串与只有修饰键的串都视为无效。
  EXPECT_EQ("", NormalizeShortcutGesture(""));
  EXPECT_EQ("", NormalizeShortcutGesture("Ctrl+"));
}

TEST_F(AppSettingsTest, EffectiveShortcutBindingsMigratesScalarKeys) {
  AppSettings settings;
  settings.back_key = "Ctrl+Left";
  settings.reload_key = "F5";
  settings.boss_key = "Ctrl+Alt+H";
  settings.bookmark_key = "Ctrl+D";
  settings.shortcut_bookmark_id = "b1";
  settings.bookmark_shortcuts.push_back({"", "Ctrl+Shift+1", "b2"});

  const std::vector<ShortcutBindingEntry> bindings =
      EffectiveShortcutBindings(settings);
  ASSERT_EQ(5u, bindings.size());
  EXPECT_EQ(shortcut_actions::kBack, bindings[0].action);
  EXPECT_EQ("Ctrl+Left", bindings[0].gesture);
  EXPECT_EQ(shortcut_actions::kReload, bindings[1].action);
  EXPECT_EQ("F5", bindings[1].gesture);
  EXPECT_EQ(shortcut_actions::kBossKey, bindings[2].action);
  // 已有的 BookmarkShortcuts 先迁，BookmarkKey + ShortcutBookmarkId
  // 折成的那条追加在后面（旧版 Normalize 就是这个顺序）。
  EXPECT_EQ(shortcut_actions::kBookmark, bindings[3].action);
  EXPECT_EQ("Ctrl+Shift+1", bindings[3].gesture);
  EXPECT_EQ("b2", bindings[3].bookmark_id);
  EXPECT_EQ(shortcut_actions::kBookmark, bindings[4].action);
  EXPECT_EQ("Ctrl+D", bindings[4].gesture);
  EXPECT_EQ("b1", bindings[4].bookmark_id);
}

TEST_F(AppSettingsTest, EffectiveShortcutBindingsPrefersList) {
  AppSettings settings;
  settings.back_key = "Ctrl+Left";
  settings.shortcut_bindings.push_back({"id", "Ctrl+R", "Reload", ""});
  const std::vector<ShortcutBindingEntry> bindings =
      EffectiveShortcutBindings(settings);
  ASSERT_EQ(1u, bindings.size());
  EXPECT_EQ(shortcut_actions::kReload, bindings[0].action);
}

TEST_F(AppSettingsTest, MigrationClearsLegacyFieldsAndDoesNotResurrect) {
  AppSettings settings;
  settings.back_key = "Ctrl+Left";
  settings.boss_key = "Ctrl+Alt+H";
  settings.bookmark_shortcuts.push_back({"", "Ctrl+4", "b9"});
  MigrateLegacyShortcutBindings(&settings);

  ASSERT_EQ(3u, settings.shortcut_bindings.size());
  EXPECT_TRUE(settings.back_key.empty());
  EXPECT_TRUE(settings.boss_key.empty());
  EXPECT_TRUE(settings.bookmark_shortcuts.empty());
  for (const ShortcutBindingEntry& entry : settings.shortcut_bindings) {
    EXPECT_FALSE(entry.id.empty());
    EXPECT_FALSE(entry.gesture.empty());
  }

  // 用户把列表删空之后，不能再从旧字段「复活」出绑定。
  settings.shortcut_bindings.clear();
  MigrateLegacyShortcutBindings(&settings);
  EXPECT_TRUE(settings.shortcut_bindings.empty());
  EXPECT_TRUE(EffectiveShortcutBindings(settings).empty());
}

TEST_F(AppSettingsTest, MigrationDropsUnfinishedBindings) {
  AppSettings settings;
  settings.shortcut_bindings.push_back({"a", "Ctrl+1", "Reload", ""});
  settings.shortcut_bindings.push_back({"b", "", "Back", ""});
  settings.shortcut_bindings.push_back({"c", "Ctrl+", "Back", ""});
  MigrateLegacyShortcutBindings(&settings);
  ASSERT_EQ(1u, settings.shortcut_bindings.size());
  EXPECT_EQ("Ctrl+1", settings.shortcut_bindings[0].gesture);
}

// ---- E6 备份与还原 ----

TEST_F(AppSettingsTest, SettingsBackupOmitsBookmarksAndMachinePaths) {
  AppSettings settings;
  settings.home_url = "https://backup.example/";
  settings.cookies_directory = "D:/some/cookies";
  settings.program_data_directory = "D:/old-program-data";
  settings.unknown_fields.Set("FutureKey", "kept");
  // 旧标量快捷键：导出前应该像旧版 Normalize 一样折叠成列表。
  settings.back_key = "Ctrl+Left";
  settings.bookmarks.push_back({"b1", std::nullopt, false, true, "", "G",
                                "#123456", "GBF", "https://gbf.example/"});

  const base::FilePath path = Path("Grancypher-Profile.json");
  std::string error;
  ASSERT_TRUE(ExportSettingsBackup(settings, path, &error)) << error;

  auto dict =
      base::JSONReader::ReadDict(ReadFile(path), base::JSON_PARSE_RFC);
  ASSERT_TRUE(dict);
  ASSERT_NE(nullptr, dict->FindString("BackupType"));
  EXPECT_EQ(kSettingsBackupType, *dict->FindString("BackupType"));
  ASSERT_NE(nullptr, dict->FindString("HomeUrl"));
  EXPECT_EQ("https://backup.example/", *dict->FindString("HomeUrl"));
  // 未知键照样带进备份（旧版 [JsonExtensionData]）。
  ASSERT_NE(nullptr, dict->FindString("FutureKey"));
  EXPECT_EQ("kept", *dict->FindString("FutureKey"));
  // 书签、配置目录、Cookies 路径都不进设置备份。
  EXPECT_EQ(nullptr, dict->Find("Bookmarks"));
  EXPECT_EQ(nullptr, dict->Find("CookiesDirectory"));
  EXPECT_EQ(nullptr, dict->Find("ProgramDataDirectory"));
  // 旧标量已折叠进列表，且标量本身被清空。
  EXPECT_NE(nullptr, dict->FindList("ShortcutBindings"));
  const std::string* back_key = dict->FindString("BackKey");
  EXPECT_TRUE(back_key == nullptr || back_key->empty());
}

TEST_F(AppSettingsTest, ImportBackupKeepsCurrentBookmarksAndPaths) {
  AppSettings backup;
  backup.home_url = "https://restored.example/";
  backup.language = AppLanguage::kEnglish;
  backup.cookies_directory = "D:/backup-cookies";
  backup.program_data_directory = "D:/backup-program-data";
  backup.bookmarks.push_back({"backup-b", std::nullopt, false, true, "", "B",
                              "#123456", "backup", "https://backup.example/"});

  const base::FilePath path = Path("Grancypher-Profile.json");
  std::string error;
  ASSERT_TRUE(ExportSettingsBackup(backup, path, &error)) << error;

  AppSettings current;
  current.home_url = "https://current.example/";
  current.cookies_directory = "D:/current-cookies";
  current.bookmarks.push_back({"current-b", std::nullopt, false, true, "", "C",
                               "#123456", "current",
                               "https://current.example/"});
  current.unknown_fields.Set("OnlyCurrentKey", 7);

  const std::optional<AppSettings> restored =
      ImportSettingsBackup(path, current, &error);
  ASSERT_TRUE(restored.has_value()) << error;
  // 备份里的普通设置生效。
  EXPECT_EQ("https://restored.example/", restored->home_url);
  EXPECT_EQ(AppLanguage::kEnglish, restored->language);
  // 本机专属字段保持当前值。
  EXPECT_EQ("D:/current-cookies", restored->cookies_directory);
  EXPECT_TRUE(restored->program_data_directory.empty());
  ASSERT_EQ(1u, restored->bookmarks.size());
  EXPECT_EQ("current-b", restored->bookmarks[0].id);
  // 当前版本新增、备份里没有的未知键也要留着。
  EXPECT_TRUE(restored->unknown_fields.FindInt("OnlyCurrentKey").has_value());
  EXPECT_EQ(7, restored->unknown_fields.FindInt("OnlyCurrentKey").value_or(0));
  // 还原后写回 settings.json 时不应凭空补 Bookmarks 数组。
  EXPECT_FALSE(restored->had_settings_bookmarks);
}

TEST_F(AppSettingsTest, BackupRoundTripsThroughRealSettingsFile) {
  const base::FilePath settings_path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(settings_path, kLegacySettings));
  std::string error;
  const std::optional<AppSettings> loaded =
      LoadSettings(settings_path, &error);
  ASSERT_TRUE(loaded.has_value()) << error;

  const base::FilePath backup_path = Path("Grancypher-Profile.json");
  ASSERT_TRUE(ExportSettingsBackup(*loaded, backup_path, &error)) << error;

  // 模拟「另一份当前配置」：有自己的一份书签和配置目录。
  AppSettings current = *loaded;
  current.home_url = "https://current.example/";
  current.cookies_directory = "D:/current-cookies";
  current.bookmarks = {};

  const std::optional<AppSettings> restored =
      ImportSettingsBackup(backup_path, current, &error);
  ASSERT_TRUE(restored.has_value()) << error;
  EXPECT_EQ("https://example.invalid/#mypage", restored->home_url);
  EXPECT_EQ("D:/current-cookies", restored->cookies_directory);
  EXPECT_TRUE(restored->bookmarks.empty());

  // 还原结果写回后必须仍能被 LoadSettings 读懂。
  const base::FilePath restored_path = Path("restored-settings.json");
  ASSERT_TRUE(SaveSettings(restored_path, *restored, &error)) << error;
  const std::optional<AppSettings> reread =
      LoadSettings(restored_path, &error);
  ASSERT_TRUE(reread.has_value()) << error;
  EXPECT_EQ("https://example.invalid/#mypage", reread->home_url);
  EXPECT_EQ(AppLanguage::kJapanese, reread->language);
  EXPECT_EQ(ColorMode::kDark, reread->color_mode);
}

TEST_F(AppSettingsTest, ImportRejectsPlainSettingsFile) {
  const base::FilePath path = Path("plain-settings.json");
  ASSERT_TRUE(base::WriteFile(path, kLegacySettings));

  std::string error;
  EXPECT_FALSE(ImportSettingsBackup(path, AppSettings(), &error).has_value());
  EXPECT_EQ("这不是 Grancypher 程序设置备份文件。", error);
}

TEST_F(AppSettingsTest, MissingFileReportsError) {
  std::string error;
  EXPECT_FALSE(LoadSettings(Path("nope.json"), &error).has_value());
  EXPECT_FALSE(error.empty());
}

TEST_F(AppSettingsTest, MalformedJsonReportsError) {
  const base::FilePath path = Path("settings.json");
  ASSERT_TRUE(base::WriteFile(path, "{ broken"));
  std::string error;
  EXPECT_FALSE(LoadSettings(path, &error).has_value());
  EXPECT_FALSE(error.empty());
}

// E5：迁移到「已有配置」的目录前，要能区分真配置和随便一个 JSON。
TEST_F(AppSettingsTest, ValidateSettingsDocumentMatchesLegacyRules) {
  std::string error;
  auto dict = base::JSONReader::ReadDict(
      R"({"HomeUrl": "https://example.com", "Language": "English"})",
      base::JSON_PARSE_RFC);
  ASSERT_TRUE(dict);
  EXPECT_TRUE(ValidateSettingsDocument(*dict, &error)) << error;

  // 一个已知字段都没有 → 不是 Grancypher 配置。
  auto unknown = base::JSONReader::ReadDict(R"({"Hello": "world"})",
                                            base::JSON_PARSE_RFC);
  ASSERT_TRUE(unknown);
  EXPECT_FALSE(ValidateSettingsDocument(*unknown, &error));
  EXPECT_FALSE(error.empty());

  // 非可空字段写成 null → 旧版反序列化会失败。
  auto null_field = base::JSONReader::ReadDict(R"({"HomeUrl": null})",
                                               base::JSON_PARSE_RFC);
  ASSERT_TRUE(null_field);
  EXPECT_FALSE(ValidateSettingsDocument(*null_field, &error));

  // 类型不对 / 枚举名不认识 → 无效。
  auto wrong_type = base::JSONReader::ReadDict(R"({"MuteGameWindows": "yes"})",
                                               base::JSON_PARSE_RFC);
  ASSERT_TRUE(wrong_type);
  EXPECT_FALSE(ValidateSettingsDocument(*wrong_type, &error));
  auto bad_enum = base::JSONReader::ReadDict(R"({"Language": "Klingon"})",
                                             base::JSON_PARSE_RFC);
  ASSERT_TRUE(bad_enum);
  EXPECT_FALSE(ValidateSettingsDocument(*bad_enum, &error));

  // WindowX / WindowY 是仅有的可空字段；未知键不影响判定。
  auto nullable = base::JSONReader::ReadDict(
      R"({"WindowX": null, "SomethingNew": 1})", base::JSON_PARSE_RFC);
  ASSERT_TRUE(nullable);
  EXPECT_TRUE(ValidateSettingsDocument(*nullable, &error)) << error;
}

TEST_F(AppSettingsTest, ValidateSettingsDocumentAcceptsDirectProxyMode) {
  std::string error;
  auto dict = base::JSONReader::ReadDict(R"({"ProxyMode": "Direct"})",
                                         base::JSON_PARSE_RFC);
  ASSERT_TRUE(dict);
  EXPECT_TRUE(ValidateSettingsDocument(*dict, &error)) << error;
}

TEST_F(AppSettingsTest, ShortcutPolicyRejectsNormalizedDuplicates) {
  std::string error;
  EXPECT_FALSE(ValidateShortcutBindings({
      {"a", "control+rightbutton", shortcut_actions::kBack},
      {"b", "Ctrl+Mouse2", shortcut_actions::kReload}}, &error));
  EXPECT_FALSE(error.empty());
  EXPECT_FALSE(ValidateShortcutBindings({
      {"a", "f5", shortcut_actions::kBack},
      {"b", "F5", shortcut_actions::kReload}}, nullptr));
}

TEST_F(AppSettingsTest, ShortcutPolicyRejectsReservedKeys) {
  for (const std::string gesture : {"alt+tab", "LeftWindows", "Ctrl+RightWindows"}) {
    std::string error;
    EXPECT_FALSE(ValidateShortcutBindings({{"a", gesture, shortcut_actions::kBack}}, &error));
    EXPECT_EQ("该组合由系统保留。", error);
  }
}

TEST_F(AppSettingsTest, BossShortcutRequiresModifiedKeyboard) {
  std::string error;
  EXPECT_FALSE(ValidateShortcutBindings({{"a", "F5", shortcut_actions::kBossKey}}, &error));
  EXPECT_FALSE(ValidateShortcutBindings({{"a", "Ctrl+Mouse4", shortcut_actions::kBossKey}}, &error));
  EXPECT_TRUE(ValidateShortcutBindings({{"a", "Ctrl+Alt+Q", shortcut_actions::kBossKey}}, &error));
  EXPECT_TRUE(error.empty());
  EXPECT_TRUE(ValidateShortcutBindings({{"a", "Mouse4", shortcut_actions::kBack}}, &error));
  EXPECT_TRUE(ValidateShortcutBindings({{"a", "", shortcut_actions::kBossKey},
                                       {"b", "", shortcut_actions::kBack}}, &error));
}

TEST_F(AppSettingsTest, ShortcutPolicyRejectsUnknownKeys) {
  std::string error;
  for (const std::string gesture : {"Ctrl+NotAKey", "F25", "Ctrl+Mouse6"}) {
    EXPECT_FALSE(ValidateShortcutBindings({{"a", gesture, shortcut_actions::kBack}}, &error));
    EXPECT_FALSE(error.empty());
  }
  for (const std::string gesture : {"Ctrl+F24", "Alt+PgDown", "Ctrl+NumberPad7", "Shift+;"})
    EXPECT_TRUE(ValidateShortcutBindings({{"a", gesture, shortcut_actions::kBack}}, &error));
}

TEST_F(AppSettingsTest, ImportRejectsConflictingShortcutsWithoutChangingCurrent) {
  AppSettings backup;
  backup.shortcut_bindings = {{"a", "F5", shortcut_actions::kBack},
                              {"b", "f5", shortcut_actions::kReload}};
  const auto path = Path("conflicting-backup.json");
  std::string error;
  ASSERT_TRUE(ExportSettingsBackup(backup, path, &error));
  AppSettings current;
  current.home_url = "https://current.example/";
  EXPECT_FALSE(ImportSettingsBackup(path, current, &error).has_value());
  EXPECT_FALSE(error.empty());
  EXPECT_EQ("https://current.example/", current.home_url);
}

}  // namespace
}  // namespace grancypher
