// Copyright 2026 Grancypher. All rights reserved.

#include "update_check.h"

#include <cctype>
#include <cstdint>
#include <limits>

#include "base/json/json_reader.h"
#include "base/values.h"

namespace grancypher {
namespace {

bool IsHexDigit(char c) {
  return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
         (c >= 'A' && c <= 'F');
}

char LowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    c = LowerAscii(c);
  }
  return text;
}

bool StartsWithIgnoreCase(const std::string& value,
                          const std::string& prefix) {
  if (value.size() < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (LowerAscii(value[i]) != LowerAscii(prefix[i])) {
      return false;
    }
  }
  return true;
}

// JSON 数字可能是 INT（小整数）也可能是 DOUBLE（大整数 / 带小数点）。
bool ReadInt64(const base::Value::Dict& dict,
               const char* key,
               int64_t* out) {
  if (const std::optional<int> value = dict.FindInt(key)) {
    *out = *value;
    return true;
  }
  if (const std::optional<double> value = dict.FindDouble(key)) {
    // 超出 int64 范围的 double 直接转换是未定义行为；先判界再转。
    if (*value <= 0.0 ||
        *value >=
            static_cast<double>(std::numeric_limits<int64_t>::max())) {
      return false;
    }
    *out = static_cast<int64_t>(*value);
    return true;
  }
  return false;
}

// 与 .NET `Version.TryParse` 同口径：1–4 段十进制，段之间用点分隔。
bool ParseVersionPart(const std::string& text, int* out) {
  if (text.empty()) {
    return false;
  }
  int64_t value = 0;
  for (char c : text) {
    if (c < '0' || c > '9') {
      return false;
    }
    value = value * 10 + (c - '0');
    if (value > std::numeric_limits<int>::max()) {
      return false;
    }
  }
  *out = static_cast<int>(value);
  return true;
}

// 旧版 expected 名字里的 tag 保留原始大小写与 v 前缀。
std::string ExpectedAssetName(const std::string& tag,
                              const std::string& architecture,
                              bool installer) {
  return "Grancypher-" + tag +
         (installer ? "-Setup-win-" : "-Portable-win-") + architecture +
         (installer ? ".exe" : ".zip");
}

// App 包只含程序本体，名字绑定 CEF 运行时 key。
std::string ExpectedAppAssetName(const std::string& tag,
                                 const std::string& architecture,
                                 const std::string& cef_key) {
  return "Grancypher-App-" + tag + "-cef" + cef_key + "-win-" +
         architecture + ".zip";
}

}  // namespace

std::string CefRuntimeKeyFromVersion(const std::string& product_version) {
  std::string key = product_version;
  const std::string lower = LowerAscii(product_version);
  const size_t marker = lower.find("chromium-");
  if (marker != std::string::npos) {
    key = product_version.substr(marker + std::string("chromium-").size());
  }
  std::string trimmed;
  for (char c : key) {
    if ((c >= '0' && c <= '9') || c == '.') {
      trimmed.push_back(c);
    } else {
      break;
    }
  }
  while (!trimmed.empty() && trimmed.back() == '.') {
    trimmed.pop_back();
  }
  int dots = 0;
  for (char c : trimmed) {
    dots += c == '.';
  }
  if (trimmed.empty() || trimmed.front() == '.' ||
      trimmed.find("..") != std::string::npos || dots < 2) {
    return std::string();
  }
  return trimmed;
}

bool ParseAppVersion(const std::string& text, AppVersion* out) {
  if (out == nullptr) {
    return false;
  }
  int parts[4] = {0, 0, 0, 0};
  size_t index = 0;
  size_t start = 0;
  while (start <= text.size()) {
    const size_t dot = text.find('.', start);
    const std::string part =
        text.substr(start, dot == std::string::npos ? std::string::npos
                                                   : dot - start);
    if (index >= 4 || !ParseVersionPart(part, &parts[index])) {
      return false;
    }
    ++index;
    if (dot == std::string::npos) {
      break;
    }
    start = dot + 1;
  }
  out->major = parts[0];
  out->minor = parts[1];
  out->build = parts[2];
  out->revision = parts[3];
  return true;
}

int CompareAppVersion(const AppVersion& left, const AppVersion& right) {
  if (left.major != right.major) {
    return left.major < right.major ? -1 : 1;
  }
  if (left.minor != right.minor) {
    return left.minor < right.minor ? -1 : 1;
  }
  if (left.build != right.build) {
    return left.build < right.build ? -1 : 1;
  }
  if (left.revision != right.revision) {
    return left.revision < right.revision ? -1 : 1;
  }
  return 0;
}

std::string FormatAppVersion(const AppVersion& version) {
  std::string text = std::to_string(version.major) + "." +
                     std::to_string(version.minor) + "." +
                     std::to_string(version.build);
  if (version.revision != 0) {
    text += "." + std::to_string(version.revision);
  }
  return text;
}

UpdateParseOutcome ParseLatestRelease(const std::string& json,
                                      const AppVersion& current,
                                      const std::string& architecture,
                                      bool installer_installed,
                                      const std::string& cef_runtime_key,
                                      AppRelease* release,
                                      std::string* error) {
  const auto set_error = [error](const char* message) {
    if (error != nullptr) {
      *error = message;
    }
  };
  if (release == nullptr) {
    set_error("内部错误：release 为空");
    return UpdateParseOutcome::kInvalid;
  }
  std::optional<base::Value::Dict> root =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!root) {
    set_error("Release JSON 解析失败");
    return UpdateParseOutcome::kInvalid;
  }

  const std::optional<bool> draft = root->FindBool("draft");
  const std::optional<bool> prerelease = root->FindBool("prerelease");
  if (!draft || !prerelease) {
    set_error("Release 缺少 draft / prerelease 字段");
    return UpdateParseOutcome::kInvalid;
  }
  // 草稿和预发布都不提示；与旧版一致，不算错误。
  if (*draft || *prerelease) {
    return UpdateParseOutcome::kNoUpdate;
  }

  const std::string* tag = root->FindString("tag_name");
  if (tag == nullptr) {
    set_error("Release 缺少 tag_name");
    return UpdateParseOutcome::kInvalid;
  }
  std::string stripped = *tag;
  size_t leading = 0;
  while (leading < stripped.size() &&
         (stripped[leading] == 'v' || stripped[leading] == 'V')) {
    ++leading;
  }
  stripped.erase(0, leading);

  AppVersion version;
  if (!ParseAppVersion(stripped, &version)) {
    set_error("Release 版本号必须采用 v1.2.3 格式");
    return UpdateParseOutcome::kInvalid;
  }
  if (CompareAppVersion(version, current) <= 0) {
    return UpdateParseOutcome::kNoUpdate;
  }

  const std::string app_expected =
      cef_runtime_key.empty()
          ? std::string()
          : ExpectedAppAssetName(*tag, architecture, cef_runtime_key);
  const std::string full_expected =
      ExpectedAssetName(*tag, architecture, installer_installed);
  const std::string download_prefix =
      std::string("/") + kReleaseRepository + "/releases/download/";

  release->version = version;
  release->tag = *tag;
  release->page_url = std::string("https://github.com/") +
                      kReleaseRepository + "/releases/tag/" +
                      EscapeUrlComponent(*tag);
  release->notes.clear();
  if (const std::string* body = root->FindString("body")) {
    release->notes = *body;
  }
  release->has_asset = false;
  release->asset = UpdateAsset();

  const base::Value::List* assets = root->FindList("assets");
  if (assets == nullptr) {
    set_error("Release 缺少 assets");
    return UpdateParseOutcome::kInvalid;
  }
  bool found_app = false;
  bool found_full = false;
  for (const base::Value& item : *assets) {
    if (!item.is_dict()) {
      set_error("Release assets 项不是对象");
      return UpdateParseOutcome::kInvalid;
    }
    const base::Value::Dict& asset = item.GetDict();
    const std::string* name = asset.FindString("name");
    if (name == nullptr) {
      continue;
    }
    const std::string lower_name = LowerAscii(*name);
    bool app_only = false;
    if (!found_app && !app_expected.empty() &&
        lower_name == LowerAscii(app_expected)) {
      app_only = true;
    } else if (!found_full && lower_name == LowerAscii(full_expected)) {
      app_only = false;
    } else {
      continue;
    }
    const std::string* url = asset.FindString("browser_download_url");
    if (url == nullptr || !StartsWithIgnoreCase(*url, "https://github.com/") ||
        !StartsWithIgnoreCase(
            url->substr(std::string("https://github.com").size()),
            download_prefix)) {
      continue;
    }
    // digest 可能不存在（GitHub 早期 Release）；缺了就不选这个包。
    const std::string* digest = asset.FindString("digest");
    if (digest == nullptr || !StartsWithIgnoreCase(*digest, "sha256:") ||
        digest->size() != 71) {
      continue;
    }
    std::string sha256 = digest->substr(7);
    bool valid_hex = true;
    for (char c : sha256) {
      if (!IsHexDigit(c)) {
        valid_hex = false;
        break;
      }
    }
    if (!valid_hex) {
      continue;
    }
    int64_t size = 0;
    if (!ReadInt64(asset, "size", &size) || size <= 0 ||
        size > 2LL * 1024 * 1024 * 1024) {
      continue;
    }
    release->has_asset = true;
    release->asset.name = *name;
    release->asset.url = *url;
    release->asset.sha256 = std::move(sha256);
    release->asset.size = size;
    // App 包始终按便携包解压；只有全量包沿用安装形态。
    release->asset.installer = app_only ? false : installer_installed;
    release->asset.app_only = app_only;
    if (app_only) {
      found_app = true;
      break;
    }
    found_full = true;
  }

  return UpdateParseOutcome::kUpdate;
}

bool IsSkippedUpdate(const std::string& skipped, const AppVersion& release) {
  AppVersion parsed;
  if (!ParseAppVersion(skipped, &parsed)) {
    return false;
  }
  return CompareAppVersion(parsed, release) == 0;
}

std::string EscapeUrlComponent(const std::string& value) {
  static const char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(value.size());
  for (unsigned char c : value) {
    const bool unreserved =
        (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' ||
        c == '~';
    if (unreserved) {
      out.push_back(static_cast<char>(c));
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

}  // namespace grancypher
