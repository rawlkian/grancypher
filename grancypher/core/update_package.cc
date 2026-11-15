// Copyright 2026 Grancypher. All rights reserved.

#include "update_package.h"

#include <algorithm>
#include <cctype>
#include <set>
#include <string_view>
#include <utility>

namespace grancypher {
namespace {

constexpr long long kMaxExtractedBytes = 4LL * 1024 * 1024 * 1024;

char LowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string LowerAscii(std::string text) {
  for (char& c : text) {
    c = LowerAscii(c);
  }
  return text;
}

std::string NormalizeSlashes(std::string name) {
  std::replace(name.begin(), name.end(), '\\', '/');
  return name;
}

std::vector<std::string> Split(std::string_view text, char separator) {
  std::vector<std::string> parts;
  size_t start = 0;
  while (start <= text.size()) {
    const size_t next = text.find(separator, start);
    parts.emplace_back(text.substr(
        start, next == std::string_view::npos ? std::string_view::npos
                                              : next - start));
    if (next == std::string_view::npos) {
      break;
    }
    start = next + 1;
  }
  return parts;
}

bool IsReservedDeviceName(const std::string& segment) {
  // Windows 保留名以第一个点之前的部分为准，且大小写不敏感。
  const size_t dot = segment.find('.');
  const std::string base =
      LowerAscii(segment.substr(0, dot == std::string::npos ? segment.size()
                                                            : dot));
  static const std::set<std::string> kReserved = {
      "con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4",
      "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
      "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
  return kReserved.count(base) != 0;
}

bool IsUserDataSegment(const std::string& segment) {
  // 与旧版 ExtractPortable 的黑名单一致；shell_ui.json 是新版自己的界面状态。
  static const std::set<std::string> kBlocked = {
      "settings.json", "bookmarks.json", "shell_ui.json", "profiles",
      "webview2",      "cache",          "logs",          "unins000.exe",
      "unins000.dat"};
  return kBlocked.count(LowerAscii(segment)) != 0;
}

bool ValidateSegment(const std::string& segment, std::string* error) {
  if (segment.empty() || segment == "." || segment == "..") {
    if (error != nullptr) {
      *error = "更新包包含空路径段或 ..";
    }
    return false;
  }
  if (segment.back() == '.' || segment.back() == ' ') {
    if (error != nullptr) {
      *error = "更新包路径以点或空格结尾: " + segment;
    }
    return false;
  }
  if (IsReservedDeviceName(segment)) {
    if (error != nullptr) {
      *error = "更新包路径使用了 Windows 保留名: " + segment;
    }
    return false;
  }
  if (IsUserDataSegment(segment)) {
    if (error != nullptr) {
      *error = "更新包试图覆盖用户数据: " + segment;
    }
    return false;
  }
  for (unsigned char c : segment) {
    const bool invalid = c < 0x20 || c == '<' || c == '>' || c == ':' ||
                         c == '"' || c == '|' || c == '?' || c == '*';
    if (invalid) {
      if (error != nullptr) {
        *error = "更新包路径含非法字符: " + segment;
      }
      return false;
    }
  }
  return true;
}

}  // namespace

bool IsSafePayloadPath(const std::string& name, std::string* error) {
  const std::string normalized = NormalizeSlashes(name);
  if (normalized.empty()) {
    if (error != nullptr) {
      *error = "更新包包含空路径";
    }
    return false;
  }
  // 绝对路径、UNC、驱动器盘符一律拒。
  if (normalized.front() == '/') {
    if (error != nullptr) {
      *error = "更新包包含绝对路径: " + name;
    }
    return false;
  }
  for (const std::string& segment : Split(normalized, '/')) {
    if (!ValidateSegment(segment, error)) {
      return false;
    }
  }
  return true;
}

bool ValidateUpdatePayload(const std::vector<PayloadEntry>& entries,
                           const std::string& executable_name,
                           std::string* prefix,
                           std::string* error) {
  const auto set_error = [error](const std::string& message) {
    if (error != nullptr) {
      *error = message;
    }
  };
  if (entries.empty()) {
    set_error("更新包是空的");
    return false;
  }
  if (executable_name.empty()) {
    set_error("内部错误：程序名为空");
    return false;
  }
  const std::string wanted_exe = LowerAscii(executable_name);

  std::vector<std::string> exe_paths;
  std::vector<std::pair<std::string, bool>> normalized_entries;
  long long total_bytes = 0;
  std::set<std::string> seen;
  for (const PayloadEntry& entry : entries) {
    if (entry.is_symlink) {
      set_error("更新包包含符号链接: " + entry.name);
      return false;
    }
    if (entry.size < 0) {
      set_error("更新包条目大小非法: " + entry.name);
      return false;
    }
    // 先比较再相加：直接把超大的 entry.size 加进 total_bytes 可能溢出。
    if (entry.size > kMaxExtractedBytes - total_bytes) {
      set_error("更新包解压大小超出限制");
      return false;
    }
    total_bytes += entry.size;
    std::string normalized = NormalizeSlashes(entry.name);
    const bool is_dir =
        entry.is_dir || (!normalized.empty() && normalized.back() == '/');
    while (!normalized.empty() && normalized.back() == '/') {
      normalized.pop_back();
    }
    // 目录条目也要过路径安全检查：QZipReader 解压时会真的建出目录，
    // 放任一个 `../` 目录条目就等于允许写到解压目录之外。
    if (!IsSafePayloadPath(normalized, error)) {
      return false;
    }
    if (!seen.insert(LowerAscii(normalized)).second) {
      set_error("更新包包含重复路径: " + normalized);
      return false;
    }
    normalized_entries.emplace_back(normalized, is_dir);
    if (!is_dir) {
      const std::vector<std::string> parts = Split(normalized, '/');
      if (LowerAscii(parts.back()) == wanted_exe) {
        exe_paths.push_back(normalized);
      }
    }
  }
  if (exe_paths.size() != 1) {
    set_error("更新包必须恰好包含一个 " + executable_name + "（实际 " +
              std::to_string(exe_paths.size()) + " 个）");
    return false;
  }

  const std::string& exe_path = exe_paths.front();
  const size_t slash = exe_path.rfind('/');
  const std::string root =
      slash == std::string::npos ? std::string() : exe_path.substr(0, slash + 1);
  const std::string root_without_slash =
      root.empty() ? std::string() : root.substr(0, root.size() - 1);

  // 所有条目都必须位于主程序所在目录之下，否则解压出来的东西会散到
  // 安装目录别处（旧版正是用这一条挡住「包根目录之外的文件」）。
  // 目录条目额外允许「主程序目录本身」这一条（包里常见的占位项）。
  for (const auto& [normalized, is_dir] : normalized_entries) {
    const bool inside =
        normalized.size() > root.size() &&
        LowerAscii(normalized.substr(0, root.size())) == LowerAscii(root);
    if (inside) {
      continue;
    }
    if (is_dir && (root.empty() || normalized == root_without_slash)) {
      continue;
    }
    set_error("更新包包含主程序目录之外的文件: " + normalized);
    return false;
  }

  if (prefix != nullptr) {
    *prefix = root;
  }
  if (error != nullptr) {
    error->clear();
  }
  return true;
}

}  // namespace grancypher
