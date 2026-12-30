// Copyright 2026 Grancypher. All rights reserved.

#include "app_settings.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

#include "base/containers/flat_set.h"
#include "base/files/file_util.h"
#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/logging.h"
#include "base/uuid.h"

namespace grancypher {

namespace {

// ---- 枚举名称表：顺序必须与枚举声明一致 ----
constexpr const char* kBrowserUserAgentModeNames[] = {"Default",
                                                      "AndroidChrome",
                                                      "IosSafari"};
// 顺序必须与旧版一致（System / Direct / Manual / Pac），Direct 写回 "Direct"。
constexpr const char* kProxyModeNames[] = {"System", "Direct", "Manual", "Pac"};
constexpr const char* kBookmarkBarModeNames[] = {"Integrated", "Floating",
                                                 "Top", "Bottom"};
constexpr const char* kBookmarkFloatSideNames[] = {"Opposite", "Left",
                                                   "Right"};
constexpr const char* kBookmarkFloatDisplayNames[] = {"Icons", "Full", "IconsOnly"};
constexpr const char* kColorModeNames[] = {"Light", "Dark", "System"};
constexpr const char* kAppLanguageNames[] = {"SimplifiedChinese",
                                             "TraditionalChinese", "English",
                                             "Japanese"};
constexpr const char* kSurfaceModeNames[] = {"Solid", "Mica", "Acrylic",
                                             "MicaAlt"};
constexpr const char* kTarouDockModeNames[] = {"None", "Left", "Right"};
constexpr const char* kTarouOpenModeNames[] = {"Sidebar", "Popup"};
constexpr const char* kGameFitModeNames[] = {"Automatic", "Compact", "Standard"};
constexpr const char* kTarouSidebarSideNames[] = {"Left", "Right"};
constexpr const char* kBrowserGraphicsBackendNames[] = {"Default",
                                                        "Direct3D11",
                                                        "OpenGL"};
constexpr const char* kSidebarSectionNames[] = {"Bookmarks", "Tools",
                                                "Navigation"};
constexpr const char* kExtensionSiteAccessNames[] = {"RequestedSites",
                                                     "SelectedSites",
                                                     "NoSites"};

// ---- 标量读取：类型不符时保留默认值，不报错 ----
void ReadBool(const base::Value::Dict& d, const char* key, bool* out) {
  if (auto v = d.FindBool(key))
    *out = *v;
}
void ReadInt(const base::Value::Dict& d, const char* key, int* out) {
  if (auto v = d.FindInt(key)) {
    *out = *v;
  } else if (auto dv = d.FindDouble(key)) {
    *out = static_cast<int>(*dv);
  }
}
void ReadDouble(const base::Value::Dict& d, const char* key, double* out) {
  if (auto v = d.FindDouble(key)) {
    *out = *v;
  } else if (auto iv = d.FindInt(key)) {
    *out = static_cast<double>(*iv);
  }
}
void ReadString(const base::Value::Dict& d,
                const char* key,
                std::string* out) {
  if (const std::string* v = d.FindString(key))
    *out = *v;
}

template <typename E>
void ReadEnum(const base::Value::Dict& d,
              const char* key,
              E* out,
              const char* const* names,
              size_t count,
              E fallback) {
  const std::string* v = d.FindString(key);
  if (!v) {
    *out = fallback;
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    if (*v == names[i]) {
      *out = static_cast<E>(i);
      return;
    }
  }
  *out = fallback;  // 未知枚举值（降级场景）回落到默认
}

std::vector<std::string> ReadStringList(const base::Value::Dict& d,
                                        const char* key) {
  std::vector<std::string> out;
  const base::Value::List* list = d.FindList(key);
  if (!list)
    return out;
  for (const base::Value& v : *list) {
    if (v.is_string())
      out.push_back(v.GetString());
  }
  return out;
}

base::Value::List ToStringList(const std::vector<std::string>& items) {
  base::Value::List list;
  for (const auto& s : items)
    list.Append(s);
  return list;
}

// ---- Bookmark ----
base::Value::Dict BookmarkToDict(const Bookmark& b) {
  base::Value::Dict d;
  d.Set("Id", b.id);
  if (b.parent_id)
    d.Set("ParentId", *b.parent_id);
  else
    d.Set("ParentId", base::Value());
  d.Set("IsFolder", b.is_folder);
  d.Set("ShowInSidebar", b.show_in_sidebar);
  d.Set("IconSource", b.icon_source);
  d.Set("IconText", b.icon_text);
  d.Set("IconColor", b.icon_color);
  d.Set("Title", b.title);
  d.Set("Url", b.url);
  return d;
}

Bookmark BookmarkFromDict(const base::Value::Dict& d) {
  Bookmark b;
  if (const std::string* v = d.FindString("Id"))
    b.id = *v;
  if (const std::string* v = d.FindString("ParentId"))
    b.parent_id = *v;
  if (auto v = d.FindBool("IsFolder"))
    b.is_folder = *v;
  if (auto v = d.FindBool("ShowInSidebar"))
    b.show_in_sidebar = *v;
  if (const std::string* v = d.FindString("IconSource"))
    b.icon_source = *v;
  if (const std::string* v = d.FindString("IconText"))
    b.icon_text = *v;
  if (const std::string* v = d.FindString("IconColor"))
    b.icon_color = *v;
  if (const std::string* v = d.FindString("Title"))
    b.title = *v;
  if (const std::string* v = d.FindString("Url"))
    b.url = *v;
  return b;
}

base::Value::Dict ShortcutBindingToDict(const ShortcutBindingEntry& e) {
  base::Value::Dict d;
  d.Set("Id", e.id);
  d.Set("Gesture", e.gesture);
  d.Set("Action", e.action);
  d.Set("BookmarkId", e.bookmark_id);
  return d;
}

ShortcutBindingEntry ShortcutBindingFromDict(const base::Value::Dict& d) {
  ShortcutBindingEntry e;
  if (const std::string* v = d.FindString("Id"))
    e.id = *v;
  if (const std::string* v = d.FindString("Gesture"))
    e.gesture = *v;
  if (const std::string* v = d.FindString("Action"))
    e.action = *v;
  if (const std::string* v = d.FindString("BookmarkId"))
    e.bookmark_id = *v;
  return e;
}

base::Value::Dict BookmarkShortcutToDict(const BookmarkShortcutEntry& e) {
  base::Value::Dict d;
  d.Set("Id", e.id);
  d.Set("Gesture", e.gesture);
  d.Set("BookmarkId", e.bookmark_id);
  return d;
}

BookmarkShortcutEntry BookmarkShortcutFromDict(const base::Value::Dict& d) {
  BookmarkShortcutEntry e;
  if (const std::string* v = d.FindString("Id"))
    e.id = *v;
  if (const std::string* v = d.FindString("Gesture"))
    e.gesture = *v;
  if (const std::string* v = d.FindString("BookmarkId"))
    e.bookmark_id = *v;
  return e;
}

base::Value::Dict ExtensionToDict(const BrowserExtensionEntry& e) {
  base::Value::Dict d;
  d.Set("Id", e.id);
  d.Set("FolderPath", e.folder_path);
  d.Set("Name", e.name);
  d.Set("Version", e.version);
  d.Set("Enabled", e.enabled);
  d.Set("ExtensionId", e.extension_id);
  d.Set("PopupPage", e.popup_page);
  d.Set("OptionsPage", e.options_page);
  d.Set("IconPath", e.icon_path);
  d.Set("SidePanelPage", e.side_panel_page);
  d.Set("PinnedToToolbar", e.pinned_to_toolbar);
  d.Set("SiteAccess", kExtensionSiteAccessNames[static_cast<size_t>(
                          e.site_access)]);
  d.Set("AllowedSites", ToStringList(e.allowed_sites));
  d.Set("AllowUserScripts", e.allow_user_scripts);
  d.Set("AllowFileAccess", e.allow_file_access);
  d.Set("GrantedOptionalPermissions",
        ToStringList(e.granted_optional_permissions));
  d.Set("ManifestKey", e.manifest_key);
  d.Set("LoadedFolderPath", e.loaded_folder_path);
  d.Set("NotificationAudioToken", e.notification_audio_token);
  return d;
}

BrowserExtensionEntry ExtensionFromDict(const base::Value::Dict& d) {
  BrowserExtensionEntry e;
  if (const std::string* v = d.FindString("Id"))
    e.id = *v;
  if (const std::string* v = d.FindString("FolderPath"))
    e.folder_path = *v;
  if (const std::string* v = d.FindString("Name"))
    e.name = *v;
  if (const std::string* v = d.FindString("Version"))
    e.version = *v;
  if (auto v = d.FindBool("Enabled"))
    e.enabled = *v;
  if (const std::string* v = d.FindString("ExtensionId"))
    e.extension_id = *v;
  if (const std::string* v = d.FindString("PopupPage"))
    e.popup_page = *v;
  if (const std::string* v = d.FindString("OptionsPage"))
    e.options_page = *v;
  if (const std::string* v = d.FindString("IconPath"))
    e.icon_path = *v;
  if (const std::string* v = d.FindString("SidePanelPage"))
    e.side_panel_page = *v;
  if (auto v = d.FindBool("PinnedToToolbar"))
    e.pinned_to_toolbar = *v;
  ReadEnum(d, "SiteAccess", &e.site_access, kExtensionSiteAccessNames,
           std::size(kExtensionSiteAccessNames),
           ExtensionSiteAccess::kRequestedSites);
  e.allowed_sites = ReadStringList(d, "AllowedSites");
  if (auto v = d.FindBool("AllowUserScripts"))
    e.allow_user_scripts = *v;
  if (auto v = d.FindBool("AllowFileAccess"))
    e.allow_file_access = *v;
  e.granted_optional_permissions =
      ReadStringList(d, "GrantedOptionalPermissions");
  if (const std::string* v = d.FindString("ManifestKey"))
    e.manifest_key = *v;
  if (const std::string* v = d.FindString("LoadedFolderPath"))
    e.loaded_folder_path = *v;
  if (const std::string* v = d.FindString("NotificationAudioToken"))
    e.notification_audio_token = *v;
  return e;
}

std::optional<base::Value::Dict> ReadJsonDict(const base::FilePath& path,
                                              std::string* error) {
  std::string contents;
  if (!base::ReadFileToString(path, &contents)) {
    if (error)
      *error = "读取失败：" + path.AsUTF8Unsafe();
    return std::nullopt;
  }
  auto parsed = base::JSONReader::ReadDict(contents, base::JSON_PARSE_RFC);
  if (!parsed) {
    if (error)
      *error = "JSON 解析失败：" + path.AsUTF8Unsafe();
    return std::nullopt;
  }
  return parsed;
}

// 先写临时文件再改名。直接 WriteFile 会在崩溃或断电时留下半个 JSON，
// 下次启动整份设置被当成损坏、回退默认值。与 profile_manager 的写入
// 方式保持一致（那里也是临时文件 + base::Move 覆盖）。
bool WriteFileAtomically(const base::FilePath& path,
                         const std::string& contents) {
  std::string suffix = base::Uuid::GenerateRandomV4().AsLowercaseString();
  suffix.erase(std::remove(suffix.begin(), suffix.end(), '-'), suffix.end());
  const base::FilePath temp = path.DirName().AppendASCII(
      path.BaseName().AsUTF8Unsafe() + "." + suffix + ".tmp");
  if (base::WriteFile(temp, contents) !=
      static_cast<int>(contents.size())) {
    base::DeleteFile(temp);
    return false;
  }
  if (!base::Move(temp, path)) {
    base::DeleteFile(temp);
    return false;
  }
  return true;
}

bool WriteJsonDict(const base::FilePath& path,
                   const base::Value::Dict& dict,
                   std::string* error) {
  std::string json;
  if (!base::JSONWriter::WriteWithOptions(
          dict, base::JSONWriter::OPTIONS_PRETTY_PRINT, &json)) {
    if (error)
      *error = "JSON 序列化失败";
    return false;
  }
  if (!WriteFileAtomically(path, json)) {
    if (error)
      *error = "写入失败：" + path.AsUTF8Unsafe();
    return false;
  }
  return true;
}

// ---- 快捷键手势的字符串工具 ----

std::string TrimAscii(std::string_view text) {
  size_t begin = 0;
  while (begin < text.size() &&
         static_cast<unsigned char>(text[begin]) <= ' ') {
    ++begin;
  }
  size_t end = text.size();
  while (end > begin && static_cast<unsigned char>(text[end - 1]) <= ' ') {
    --end;
  }
  return std::string(text.substr(begin, end - begin));
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  return text;
}

bool EqualsIgnoreCase(std::string_view a, std::string_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i) {
    const char ca = a[i] >= 'A' && a[i] <= 'Z' ? a[i] - 'A' + 'a' : a[i];
    const char cb = b[i] >= 'A' && b[i] <= 'Z' ? b[i] - 'A' + 'a' : b[i];
    if (ca != cb)
      return false;
  }
  return true;
}

std::vector<std::string> SplitGesture(const std::string& gesture) {
  std::vector<std::string> parts;
  size_t start = 0;
  while (start <= gesture.size()) {
    const size_t plus = gesture.find('+', start);
    const size_t end = plus == std::string::npos ? gesture.size() : plus;
    std::string part = TrimAscii(std::string_view(gesture).substr(
        start, end - start));
    if (!part.empty())
      parts.push_back(std::move(part));
    if (plus == std::string::npos)
      break;
    start = plus + 1;
  }
  return parts;
}

bool IsKnownShortcutAction(const std::string& action) {
  for (const char* known :
       {shortcut_actions::kBack, shortcut_actions::kForward,
        shortcut_actions::kReload, shortcut_actions::kHome,
        shortcut_actions::kQuickAccess, shortcut_actions::kIncreaseOpacity,
        shortcut_actions::kDecreaseOpacity,
        shortcut_actions::kToggleTransparency, shortcut_actions::kBossKey,
        shortcut_actions::kBookmark}) {
    if (action == known)
      return true;
  }
  return false;
}

}  // namespace

namespace {

// 解析与序列化单独抽出来。E6 的备份还原要在同一份字典上增删键
// （BackupType / Bookmarks / CookiesDirectory），不能走「写临时文件再读回」
// 那种会碰磁盘的绕路。
AppSettings ParseSettingsDict(const base::Value::Dict& d);
base::Value::Dict SettingsToDict(const AppSettings& s);

}  // namespace

std::optional<AppSettings> LoadSettings(const base::FilePath& path,
                                        std::string* error) {
  auto dict = ReadJsonDict(path, error);
  if (!dict)
    return std::nullopt;
  return ParseSettingsDict(*dict);
}

namespace {

bool AcceptsBool(const base::Value& value) {
  return value.is_bool();
}
bool AcceptsInt(const base::Value& value) {
  return value.is_int() || value.is_double();
}
bool AcceptsDouble(const base::Value& value) {
  return value.is_int() || value.is_double();
}
bool AcceptsString(const base::Value& value) {
  return value.is_string();
}

bool RejectSettingsField(std::string* error, const std::string& key) {
  if (error) {
    *error = "字段 " + key + " 的类型或取值无效。";
  }
  return false;
}

}  // namespace

bool ValidateSettingsDocument(const base::Value::Dict& dict,
                              std::string* error) {
  bool recognized = false;
  for (const auto& [key, value] : dict) {
    // 标量：已知键必须类型匹配，且不能是 null（旧版非可空属性）。
#define GC_VALIDATE_SCALAR(tag, name, member, def)          \
  if (key == #name) {                                       \
    recognized = true;                                      \
    if (value.is_none() || !Accepts##tag(value))            \
      return RejectSettingsField(error, key);               \
  }
    GC_SETTINGS_SCALARS(GC_VALIDATE_SCALAR)
#undef GC_VALIDATE_SCALAR

    // 枚举：字符串必须在旧版的枚举名列表里；数字原样放行
    // （JsonStringEnumConverter 默认也接受整数）。
#define GC_VALIDATE_ENUM(type, name, member, def, names)          \
  if (key == #name) {                                             \
    recognized = true;                                            \
    if (value.is_none())                                          \
      return RejectSettingsField(error, key);                     \
    if (value.is_string()) {                                      \
      bool known_value = false;                                   \
      const std::string& text = value.GetString();                \
      for (const char* allowed : names) {                         \
        if (text == allowed) {                                    \
          known_value = true;                                     \
          break;                                                  \
        }                                                         \
      }                                                           \
      if (!known_value)                                           \
        return RejectSettingsField(error, key);                   \
    } else if (!value.is_int()) {                                 \
      return RejectSettingsField(error, key);                     \
    }                                                             \
  }
    GC_SETTINGS_ENUMS(GC_VALIDATE_ENUM)
#undef GC_VALIDATE_ENUM

    for (const char* name :
         {"SidebarSectionOrder", "SidebarSectionWeights", "NavigationOrder",
          "TarouWindowSizes", "ShortcutBindings", "BookmarkShortcuts",
          "ExtensionFolders", "DisabledExtensionFolders",
          "Extensions", "ToolOrder", "HiddenTools", "Bookmarks"}) {
      if (key == name) {
        recognized = true;
        if (value.is_none())
          return RejectSettingsField(error, key);
      }
    }
    // WindowX / WindowY 是旧版仅有的可空标量。
    if (key == "WindowX" || key == "WindowY") {
      recognized = true;
    }
  }
  if (!recognized) {
    if (error) {
      *error = "没有任何已知的配置字段。";
    }
    return false;
  }
  return true;
}

namespace {

AppSettings ParseSettingsDict(const base::Value::Dict& d) {
  AppSettings s;

#define GC_LOAD_SCALAR(tag, key, member, def) Read##tag(d, #key, &s.member);
#define GC_LOAD_ENUM(type, key, member, def, names) \
  ReadEnum(d, #key, &s.member, names, std::size(names), def);
  GC_SETTINGS_SCALARS(GC_LOAD_SCALAR)
  GC_SETTINGS_ENUMS(GC_LOAD_ENUM)
#undef GC_LOAD_SCALAR
#undef GC_LOAD_ENUM

  // 旧版关闭诊断页开发者模式时，保存的图形覆盖不会生效。
  if (!d.FindBool("DeveloperMode").value_or(true)) {
    s.graphics_backend = BrowserGraphicsBackend::kDefault;
    s.graphics_adapter_id.clear();
    s.prefer_high_performance_gpu = false;
  }

  // 旧版没有扩展管理里的开发者模式开关，但保存时会把默认的 false 一起写进
  // settings.json。升级后首次加载统一打开一次，之后用户关掉能按原值存住。
  if (!s.extensions_developer_mode_initialized) {
    s.extensions_developer_mode = true;
    s.extensions_developer_mode_initialized = true;
  }

  if (const base::Value::List* list = d.FindList("SidebarSectionOrder")) {
    std::vector<SidebarSection> order;
    for (const base::Value& v : *list) {
      if (!v.is_string())
        continue;
      for (size_t i = 0; i < std::size(kSidebarSectionNames); ++i) {
        if (v.GetString() == kSidebarSectionNames[i]) {
          order.push_back(static_cast<SidebarSection>(i));
          break;
        }
      }
    }
    if (!order.empty())
      s.sidebar_section_order = std::move(order);
  }

  if (const base::Value::Dict* weights = d.FindDict("SidebarSectionWeights")) {
    for (size_t i = 0; i < std::size(kSidebarSectionNames); ++i) {
      if (auto v = weights->FindDouble(kSidebarSectionNames[i]))
        s.sidebar_section_weights[static_cast<SidebarSection>(i)] = *v;
    }
  }

  s.navigation_order = ReadStringList(d, "NavigationOrder");
  if (s.navigation_order.empty())
    s.navigation_order = {"navigation:quick-access", "navigation:back",
                          "navigation:reload", "navigation:home"};

  if (auto v = d.FindInt("WindowX"))
    s.window_x = *v;
  if (auto v = d.FindInt("WindowY"))
    s.window_y = *v;

  if (const base::Value::Dict* sizes = d.FindDict("TarouWindowSizes")) {
    for (const auto& [key, value] : *sizes) {
      if (!value.is_dict())
        continue;
      PopupWindowSize size;
      const auto& sd = value.GetDict();
      if (auto w = sd.FindInt("Width"))
        size.width = *w;
      if (auto h = sd.FindInt("Height"))
        size.height = *h;
      if (auto x = sd.FindInt("X"))
        size.x = *x;
      if (auto y = sd.FindInt("Y"))
        size.y = *y;
      s.tarou_window_sizes[key] = size;
    }
  }

  if (const base::Value::List* list = d.FindList("ShortcutBindings")) {
    for (const base::Value& v : *list) {
      if (v.is_dict())
        s.shortcut_bindings.push_back(ShortcutBindingFromDict(v.GetDict()));
    }
  }
  if (const base::Value::List* list = d.FindList("BookmarkShortcuts")) {
    for (const base::Value& v : *list) {
      if (v.is_dict())
        s.bookmark_shortcuts.push_back(BookmarkShortcutFromDict(v.GetDict()));
    }
  }
  s.extension_folders = ReadStringList(d, "ExtensionFolders");
  s.disabled_extension_folders =
      ReadStringList(d, "DisabledExtensionFolders");
  if (const base::Value::List* list = d.FindList("Extensions")) {
    for (const base::Value& v : *list) {
      if (v.is_dict())
        s.extensions.push_back(ExtensionFromDict(v.GetDict()));
    }
  }
  s.tool_order = ReadStringList(d, "ToolOrder");
  s.hidden_tools = ReadStringList(d, "HiddenTools");

  if (const base::Value::List* list = d.FindList("Bookmarks")) {
    // 记下「原文件里有 Bookmarks 这个键」。
    //
    // 0.3.5 起书签搬到了 bookmarks.json，settings.json 里通常没有这个键。
    // 如果写回时无条件补一个空数组，就会出现一个隐患：旧版读到
    // `"Bookmarks": []` 而 bookmarks.json 又恰好缺失/损坏时，用户的书签
    // 会被这个空数组顶掉。所以只在「原本就有」或「确实有内容」时才写。
    s.had_settings_bookmarks = true;
    for (const base::Value& v : *list) {
      if (v.is_dict())
        s.bookmarks.push_back(BookmarkFromDict(v.GetDict()));
    }
  }

  // 未识别键原样留存，保证降级不丢数据（对应旧版的 [JsonExtensionData]）。
  base::flat_set<std::string> known;
#define GC_KNOWN_SCALAR(tag, key, member, def) known.insert(#key);
#define GC_KNOWN_ENUM(type, key, member, def, names) known.insert(#key);
  GC_SETTINGS_SCALARS(GC_KNOWN_SCALAR)
  GC_SETTINGS_ENUMS(GC_KNOWN_ENUM)
#undef GC_KNOWN_SCALAR
#undef GC_KNOWN_ENUM
  for (const char* key :
       {"SidebarSectionOrder", "SidebarSectionWeights", "NavigationOrder",
        "WindowX", "WindowY", "TarouWindowSizes", "ShortcutBindings",
        "BookmarkShortcuts", "ExtensionFolders",
        "DisabledExtensionFolders", "Extensions", "ToolOrder", "HiddenTools",
        "Bookmarks", "DeveloperMode"}) {
    known.insert(key);
  }
  for (const auto& [key, value] : d) {
    if (!known.contains(key))
      s.unknown_fields.Set(key, value.Clone());
  }

  return s;
}

}  // namespace

bool SaveSettings(const base::FilePath& path,
                  const AppSettings& s,
                  std::string* error) {
  return WriteJsonDict(path, SettingsToDict(s), error);
}

namespace {

base::Value::Dict SettingsToDict(const AppSettings& s) {
  base::Value::Dict out;

#define GC_SAVE_SCALAR(tag, key, member, def) out.Set(#key, s.member);
#define GC_SAVE_ENUM(type, key, member, def, names) \
  out.Set(#key, names[static_cast<size_t>(s.member)]);
  GC_SETTINGS_SCALARS(GC_SAVE_SCALAR)
  GC_SETTINGS_ENUMS(GC_SAVE_ENUM)
#undef GC_SAVE_SCALAR
#undef GC_SAVE_ENUM

  base::Value::List section_order;
  for (SidebarSection section : s.sidebar_section_order)
    section_order.Append(kSidebarSectionNames[static_cast<size_t>(section)]);
  out.Set("SidebarSectionOrder", std::move(section_order));

  base::Value::Dict weights;
  for (const auto& [section, weight] : s.sidebar_section_weights) {
    weights.Set(kSidebarSectionNames[static_cast<size_t>(section)], weight);
  }
  out.Set("SidebarSectionWeights", std::move(weights));

  out.Set("NavigationOrder", ToStringList(s.navigation_order));

  if (s.window_x)
    out.Set("WindowX", *s.window_x);
  if (s.window_y)
    out.Set("WindowY", *s.window_y);

  base::Value::Dict sizes;
  for (const auto& [key, size] : s.tarou_window_sizes) {
    base::Value::Dict sd;
    sd.Set("Width", size.width);
    sd.Set("Height", size.height);
    // 和 WindowX/WindowY 一样：没记过就不写这个键，而不是写个 null。
    if (size.x)
      sd.Set("X", *size.x);
    if (size.y)
      sd.Set("Y", *size.y);
    sizes.Set(key, std::move(sd));
  }
  out.Set("TarouWindowSizes", std::move(sizes));

  base::Value::List bindings;
  for (const auto& e : s.shortcut_bindings)
    bindings.Append(ShortcutBindingToDict(e));
  out.Set("ShortcutBindings", std::move(bindings));

  base::Value::List bookmark_shortcuts;
  for (const auto& e : s.bookmark_shortcuts)
    bookmark_shortcuts.Append(BookmarkShortcutToDict(e));
  out.Set("BookmarkShortcuts", std::move(bookmark_shortcuts));

  out.Set("ExtensionFolders", ToStringList(s.extension_folders));
  out.Set("DisabledExtensionFolders",
          ToStringList(s.disabled_extension_folders));

  base::Value::List extensions;
  for (const auto& e : s.extensions)
    extensions.Append(ExtensionToDict(e));
  out.Set("Extensions", std::move(extensions));

  out.Set("ToolOrder", ToStringList(s.tool_order));
  out.Set("HiddenTools", ToStringList(s.hidden_tools));

  // 只在「原文件里本来就有 Bookmarks」或「确实有内容」时才写。
  // 无条件补空数组会让旧版在 bookmarks.json 缺失时读到空书签，
  // 见 LoadSettings 里 had_settings_bookmarks 的注释。
  if (s.had_settings_bookmarks || !s.bookmarks.empty()) {
    base::Value::List bookmarks;
    for (const auto& b : s.bookmarks)
      bookmarks.Append(BookmarkToDict(b));
    out.Set("Bookmarks", std::move(bookmarks));
  }

  // 未知键只在未冲突时写回。
  for (const auto& [key, value] : s.unknown_fields) {
    if (!out.contains(key))
      out.Set(key, value.Clone());
  }

  return out;
}

}  // namespace

bool ExportSettingsBackup(const AppSettings& settings,
                          const base::FilePath& path,
                          std::string* error) {
  // 旧版导出前先 Normalize(Current)。这里改在副本上做，调用方传的是 const。
  AppSettings normalized = settings;
  MigrateLegacyShortcutBindings(&normalized);
  base::Value::Dict out = SettingsToDict(normalized);
  // 与旧版 CreateSettingsDocument + ExportSettingsAsync 对齐：
  //   * 书签单独备份，设置备份里永远不带 Bookmarks；
  //   * 配置目录 / Cookies 路径是本机信息，备份到别的机器会指错目录。
  out.Remove("Bookmarks");
  out.Remove("CookiesDirectory");
  out.Remove("ProgramDataDirectory");
  // 旧版用 BackupType 区分「设置备份」和随手一个 JSON。它不是设置字段，
  // 只在备份文件里出现，还原时校验完就丢掉。
  out.Set("BackupType", kSettingsBackupType);
  return WriteJsonDict(path, out, error);
}

std::optional<AppSettings> ImportSettingsBackup(const base::FilePath& path,
                                                const AppSettings& current,
                                                std::string* error) {
  auto dict = ReadJsonDict(path, error);
  if (!dict)
    return std::nullopt;
  const std::string* type = dict->FindString("BackupType");
  if (type == nullptr || *type != kSettingsBackupType) {
    if (error)
      *error = "这不是 Grancypher 程序设置备份文件。";
    return std::nullopt;
  }
  dict->Remove("BackupType");

  AppSettings imported = ParseSettingsDict(*dict);
  if (!ValidateShortcutBindings(EffectiveShortcutBindings(imported), error))
    return std::nullopt;
  // 旧版 Normalize(imported)：旧标量快捷键折叠进列表。
  MigrateLegacyShortcutBindings(&imported);
  // 旧版 ImportSettingsAsync 的保留规则：
  //   * 当前版本新增、备份里没有的未知键，保留当前值；
  //   * 书签不进设置备份，保持当前；
  //   * 配置目录与 Cookies 路径不覆盖；
  //   * ProgramDataDirectory 是旧字段，清空。
  for (const auto& [key, value] : current.unknown_fields) {
    if (!imported.unknown_fields.contains(key))
      imported.unknown_fields.Set(key, value.Clone());
  }
  imported.bookmarks = current.bookmarks;
  imported.cookies_directory = current.cookies_directory;
  imported.program_data_directory.clear();
  // 旧版还原后写的是 CreateSettingsDocument（不含 Bookmarks）。
  imported.had_settings_bookmarks = false;
  return imported;
}

std::vector<std::string> NormalizeItemOrder(
    const std::vector<std::string>& order,
    const std::vector<std::string>& known) {
  std::vector<std::string> result;
  auto contains = [](const std::vector<std::string>& list,
                     const std::string& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
  };
  // 先按 settings 里的顺序收认识的 id，去重。
  for (const std::string& id : order) {
    if (id.empty() || !contains(known, id) || contains(result, id))
      continue;
    result.push_back(id);
  }
  // 再补齐缺的，顺序取注册顺序（也就是旧的默认顺序）。
  for (const std::string& id : known) {
    if (!id.empty() && !contains(result, id))
      result.push_back(id);
  }
  return result;
}

std::vector<std::string> NormalizeNavigationOrder(
    const std::vector<std::string>& order,
    const std::vector<std::string>& known) {
  std::vector<std::string> result = NormalizeItemOrder(order, known);
  const bool mentions_forward =
      std::find(order.begin(), order.end(), "navigation:forward") != order.end();
  if (mentions_forward) {
    return result;
  }
  auto back = std::find(result.begin(), result.end(), "navigation:back");
  auto forward = std::find(result.begin(), result.end(), "navigation:forward");
  if (back == result.end() || forward == result.end() || forward == back + 1) {
    return result;
  }
  const std::string id = *forward;
  result.erase(forward);
  back = std::find(result.begin(), result.end(), "navigation:back");
  result.insert(back + 1, id);
  return result;
}

std::string NormalizeShortcutGesture(const std::string& gesture) {
  std::string trimmed = TrimAscii(gesture);
  // "Ctrl+" 这类只有修饰键、主键为空的串不能当成主键叫 "Ctrl"。
  if (trimmed.empty() || trimmed.back() == '+')
    return std::string();
  std::vector<std::string> parts = SplitGesture(trimmed);
  if (parts.empty())
    return std::string();
  std::string key = std::move(parts.back());
  parts.pop_back();

  // 鼠标键别名。旧版存过 MouseButton1 / XButton2 这类写法，
  // 不统一成 MouseN 的话钩子那套永远匹配不上。
  const std::string mouse = LowerAscii(
      [&key] {
        std::string compact;
        for (char c : key) {
          if (c != ' ')
            compact += c;
        }
        return compact;
      }());
  if (mouse == "mouse1" || mouse == "mousebutton1" ||
      mouse == "leftbutton") {
    key = "Mouse1";
  } else if (mouse == "mouse2" || mouse == "mousebutton2" ||
             mouse == "rightbutton") {
    key = "Mouse2";
  } else if (mouse == "mouse3" || mouse == "mousebutton3" ||
             mouse == "middlebutton") {
    key = "Mouse3";
  } else if (mouse == "mouse4" || mouse == "mousebutton4" ||
             mouse == "xbutton1") {
    key = "Mouse4";
  } else if (mouse == "mouse5" || mouse == "mousebutton5" ||
             mouse == "xbutton2") {
    key = "Mouse5";
  } else if (key.size() > 5 && EqualsIgnoreCase(key.substr(0, 5), "Arrow")) {
    key = key.substr(5);
  }
  if (key.size() == 1 && key[0] >= 'a' && key[0] <= 'z')
    key[0] = static_cast<char>(key[0] - 'a' + 'A');

  bool ctrl = false;
  bool alt = false;
  bool shift = false;
  for (const std::string& part : parts) {
    if (EqualsIgnoreCase(part, "Ctrl") || EqualsIgnoreCase(part, "Control")) {
      ctrl = true;
    } else if (EqualsIgnoreCase(part, "Alt")) {
      alt = true;
    } else if (EqualsIgnoreCase(part, "Shift")) {
      shift = true;
    }
  }
  std::string out;
  if (ctrl)
    out += "Ctrl+";
  if (alt)
    out += "Alt+";
  if (shift)
    out += "Shift+";
  out += key;
  // 旧版拿到的 "Ctrl+" 这种残串会被正常化成一个不存在的键名，
  // 这里视为无效，避免钩子和 QShortcut 去匹配一个空主键。
  if (key.empty())
    return std::string();
  return out;
}

bool ValidateShortcutBindings(const std::vector<ShortcutBindingEntry>& bindings,
                              std::string* error) {
  if (error) error->clear();
  std::vector<std::string> seen;
  const auto reject = [error](const char* message) {
    if (error) *error = message;
    return false;
  };
  for (const auto& binding : bindings) {
    const std::string gesture = NormalizeShortcutGesture(binding.gesture);
    if (gesture.empty()) continue;
    const std::string folded = LowerAscii(gesture);
    if (std::find(seen.begin(), seen.end(), folded) != seen.end())
      return reject("快捷键冲突：同一组合不能绑定多个功能。");
    seen.push_back(folded);
    const size_t separator = gesture.rfind('+');
    const std::string key = LowerAscii(gesture.substr(
        separator == std::string::npos ? 0 : separator + 1));
    if (folded == "alt+tab" || key == "leftwindows" || key == "rightwindows")
      return reject("该组合由系统保留。");
    const bool mouse = key == "mouse1" || key == "mouse2" || key == "mouse3" ||
                       key == "mouse4" || key == "mouse5";
    // Accept Qt key names and the Windows.VirtualKey names used by legacy files.
    bool keyboard = key.size() == 1 &&
        ((key[0] >= 'a' && key[0] <= 'z') ||
         (key[0] >= '0' && key[0] <= '9') ||
         std::string(",.-=/;'[]\\`").find(key[0]) != std::string::npos);
    for (int i = 1; i <= 24; ++i)
      keyboard |= key == "f" + std::to_string(i);
    for (int i = 0; i <= 9; ++i)
      keyboard |= key == "number" + std::to_string(i) ||
                  key == "numberpad" + std::to_string(i);
    for (const char* name : {
             "space", "esc", "escape", "tab", "return", "enter", "backspace",
             "back", "del", "delete", "ins", "insert", "home", "end", "left",
             "right", "up", "down", "pgup", "pageup", "pgdown", "pagedown",
             "print", "snapshot", "pause", "capslock", "capital", "numlock",
             "scrolllock", "scroll", "multiply", "add", "separator", "subtract",
             "decimal", "divide", "clear", "select", "execute", "help",
             "application", "sleep", "cancel", "accept", "convert", "nonconvert",
             "modechange", "kana", "hangul", "junja", "final", "hanja", "kanji",
             "imeon", "imeoff", "processkey", "packet", "attn", "crsel", "exsel",
             "eraseeof", "play", "zoom", "noname", "pa1", "oemclear",
             "goback", "goforward", "refresh", "stop", "search", "favorites",
             "gohome", "volumemute", "volumedown", "volumeup", "medianexttrack",
             "mediaprevioustrack", "mediastop", "mediaplaypause", "launchmail",
             "launchmediaselect", "launchapplication1", "launchapplication2"})
      keyboard |= key == name;
    if (!mouse && !keyboard) {
      if (error) *error = "无法识别快捷键：" + gesture;
      return false;
    }
    if (binding.action == shortcut_actions::kBossKey &&
        (mouse || separator == std::string::npos))
      return reject("全局老板键需要至少一个修饰键，且仅支持键盘组合键；鼠标侧键可用于其他功能。");
  }
  return true;
}

std::vector<ShortcutBindingEntry> EffectiveShortcutBindings(
    const AppSettings& settings) {
  std::vector<ShortcutBindingEntry> out;
  if (!settings.shortcut_bindings.empty()) {
    out.reserve(settings.shortcut_bindings.size());
    for (const ShortcutBindingEntry& entry : settings.shortcut_bindings) {
      ShortcutBindingEntry normalized = entry;
      normalized.gesture = NormalizeShortcutGesture(entry.gesture);
      if (normalized.action.empty() ||
          !IsKnownShortcutAction(normalized.action)) {
        normalized.action = shortcut_actions::kBack;
      }
      out.push_back(std::move(normalized));
    }
    return out;
  }

  // 旧式标量。顺序与旧版 Normalize 的迁移顺序一致。
  auto add = [&out](const std::string& gesture, const char* action,
                    const std::string& bookmark_id = std::string()) {
    if (gesture.empty())
      return;
    const std::string normalized = NormalizeShortcutGesture(gesture);
    if (normalized.empty())
      return;
    ShortcutBindingEntry entry;
    entry.gesture = normalized;
    entry.action = action;
    entry.bookmark_id = bookmark_id;
    out.push_back(std::move(entry));
  };
  add(settings.back_key, shortcut_actions::kBack);
  add(settings.forward_key, shortcut_actions::kForward);
  add(settings.reload_key, shortcut_actions::kReload);
  add(settings.home_key, shortcut_actions::kHome);
  add(settings.increase_opacity_key, shortcut_actions::kIncreaseOpacity);
  add(settings.decrease_opacity_key, shortcut_actions::kDecreaseOpacity);
  add(settings.toggle_transparency_key,
      shortcut_actions::kToggleTransparency);
  add(settings.boss_key, shortcut_actions::kBossKey);
  // 旧版先把手写的 BookmarkKey + ShortcutBookmarkId 折成一条
  // BookmarkShortcut（已经存在同一对就不重复加），再一起迁进列表。
  std::vector<BookmarkShortcutEntry> bookmark_shortcuts =
      settings.bookmark_shortcuts;
  if (!settings.bookmark_key.empty() &&
      !settings.shortcut_bookmark_id.empty()) {
    bool already_there = false;
    for (const BookmarkShortcutEntry& shortcut : bookmark_shortcuts) {
      if (shortcut.gesture == settings.bookmark_key &&
          shortcut.bookmark_id == settings.shortcut_bookmark_id) {
        already_there = true;
        break;
      }
    }
    if (!already_there) {
      bookmark_shortcuts.push_back(BookmarkShortcutEntry{
          std::string(), settings.bookmark_key, settings.shortcut_bookmark_id});
    }
  }
  for (const BookmarkShortcutEntry& shortcut : bookmark_shortcuts) {
    add(shortcut.gesture, shortcut_actions::kBookmark, shortcut.bookmark_id);
  }
  return out;
}

void MigrateLegacyShortcutBindings(AppSettings* settings) {
  if (settings == nullptr)
    return;
  if (settings->shortcut_bindings.empty()) {
    settings->shortcut_bindings = EffectiveShortcutBindings(*settings);
  }
  // 空手势的行（新增后还没录按键）不落盘。旧版是保存时弹窗拒绝，
  // 外壳是即时保存，只能把未完成的行丢掉——否则会写出一堆无效绑定。
  settings->shortcut_bindings.erase(
      std::remove_if(settings->shortcut_bindings.begin(),
                     settings->shortcut_bindings.end(),
                     [](const ShortcutBindingEntry& entry) {
                       return NormalizeShortcutGesture(entry.gesture).empty();
                     }),
      settings->shortcut_bindings.end());
  int index = 0;
  for (ShortcutBindingEntry& entry : settings->shortcut_bindings) {
    ++index;
    entry.gesture = NormalizeShortcutGesture(entry.gesture);
    if (entry.action.empty() || !IsKnownShortcutAction(entry.action))
      entry.action = shortcut_actions::kBack;
    if (entry.id.empty())
      entry.id = "binding-" + std::to_string(index);
  }
  // 列表已经成为唯一真相源，旧字段必须清掉：否则用户删光列表后
  // EffectiveShortcutBindings 会回落到标量，被删的绑定「复活」。
  settings->back_key.clear();
  settings->forward_key.clear();
  settings->reload_key.clear();
  settings->home_key.clear();
  settings->increase_opacity_key.clear();
  settings->decrease_opacity_key.clear();
  settings->toggle_transparency_key.clear();
  settings->boss_key.clear();
  settings->bookmark_key.clear();
  settings->shortcut_bookmark_id.clear();
  settings->bookmark_shortcuts.clear();
}

std::optional<std::vector<Bookmark>> LoadBookmarks(const base::FilePath& path,
                                                   std::string* error) {
  std::string contents;
  if (!base::ReadFileToString(path, &contents)) {
    if (error)
      *error = "读取失败：" + path.AsUTF8Unsafe();
    return std::nullopt;
  }
  auto parsed = base::JSONReader::Read(contents, base::JSON_PARSE_RFC);
  if (!parsed || !parsed->is_list()) {
    if (error)
      *error = "JSON 解析失败：" + path.AsUTF8Unsafe();
    return std::nullopt;
  }
  std::vector<Bookmark> out;
  for (const base::Value& v : parsed->GetList()) {
    if (v.is_dict())
      out.push_back(BookmarkFromDict(v.GetDict()));
  }
  return out;
}

bool SaveBookmarks(const base::FilePath& path,
                   const std::vector<Bookmark>& bookmarks,
                   std::string* error) {
  base::Value::List list;
  for (const auto& b : bookmarks)
    list.Append(BookmarkToDict(b));
  std::string json;
  if (!base::JSONWriter::WriteWithOptions(
          list, base::JSONWriter::OPTIONS_PRETTY_PRINT, &json)) {
    if (error)
      *error = "JSON 序列化失败";
    return false;
  }
  if (!WriteFileAtomically(path, json)) {
    if (error)
      *error = "写入失败：" + path.AsUTF8Unsafe();
    return false;
  }
  return true;
}

}  // namespace grancypher
