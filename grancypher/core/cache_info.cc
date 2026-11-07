// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/cache_info.h"

#include <filesystem>
#include <system_error>

namespace grancypher {
namespace {

namespace fs = std::filesystem;

// 顺序即界面上「分类」的展示顺序：从最常用的缓存排到图形后端。
constexpr const char* kCacheSubdirs[] = {
    "Cache",       "Code Cache",    "GPUCache",
    "DawnCache",   "GrShaderCache", "ShaderCache",
    "Service Worker",
};

// std::string 按 UTF-8 解释。Windows 上 path 的窄字符构造按 ANSI 代码页，
// 用户目录里有中文就会扫错目录。
fs::path Utf8Path(const std::string& utf8) {
  return fs::path(std::u8string(utf8.begin(), utf8.end()));
}

std::string ToUtf8(const fs::path& path) {
  const std::u8string value = path.u8string();
  return std::string(value.begin(), value.end());
}

// 递归累加一个目录。中途出错（文件被删、权限不足）就跳过当前项，
// 已经数到的部分保留——「大致占用」比「因为一个坏文件就报 0」有用。
void Accumulate(const fs::path& directory, CacheInfo* info) {
  std::error_code code;
  fs::recursive_directory_iterator it(
      directory, fs::directory_options::skip_permission_denied, code);
  const fs::recursive_directory_iterator end;
  while (it != end) {
    if (code) {
      code.clear();
      it.increment(code);
      continue;
    }
    std::error_code entry_code;
    if (it->is_regular_file(entry_code) && !entry_code) {
      const std::uintmax_t size = it->file_size(entry_code);
      if (!entry_code) {
        info->total_bytes += size;
        ++info->file_count;
      }
    }
    it.increment(code);
  }
}

}  // namespace

CacheInfo MeasureCache(const std::string& cache_directory) {
  CacheInfo info;
  if (cache_directory.empty()) {
    return info;
  }

  const fs::path cache_root = Utf8Path(cache_directory);
  std::error_code code;
  // --disk-cache-dir 指向缓存目录时，内核缓存落在 <缓存目录>/Default；
  // 旧版布局或直接指向 Default 时也能认。
  const fs::path default_dir = cache_root / "Default";
  const fs::path root =
      fs::is_directory(default_dir, code) && !code ? default_dir : cache_root;
  code.clear();

  info.directory = ToUtf8(root);
  info.exists = fs::is_directory(root, code) && !code;
  if (!info.exists) {
    return info;
  }

  for (const char* name : kCacheSubdirs) {
    const fs::path subdir = root / name;
    code.clear();
    if (!fs::is_directory(subdir, code) || code) {
      continue;
    }
    info.categories.emplace_back(name);
    Accumulate(subdir, &info);
  }

  code.clear();
  const fs::space_info space = fs::space(root, code);
  if (!code) {
    info.free_bytes = space.available;
  }
  return info;
}

}  // namespace grancypher
