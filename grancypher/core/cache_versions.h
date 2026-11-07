// Copyright 2026 Grancypher. All rights reserved.
//
// 缓存条目的分组与版本清理候选（I8）。
//
// 旧版在 SQLite 里做 GROUP BY；正文和 JSON sidecar 才是权威数据，索引只是
// 可丢弃的目录。这里把「按分类 / 版本分组」「哪些版本建议保留」做成纯函数，
// 宿主只负责扫描文件，单测就能覆盖排序与保留规则。
//
// 保留规则（与旧版一致）：
//   * 最近 7 天用过的版本建议保留；
//   * 全局最近使用的那个版本建议保留；
//   * 其余不自动删除，只在界面里列出，由用户勾选。

#ifndef GRANCYPHER_CORE_CACHE_VERSIONS_H_
#define GRANCYPHER_CORE_CACHE_VERSIONS_H_

#include <cstdint>
#include <string>
#include <vector>

namespace grancypher {

struct CacheEntryInfo {
  std::string key;
  std::string url;
  std::string category;
  std::string version;
  int64_t length = 0;
  int64_t last_access_ms = 0;
};

struct CacheUsageGroup {
  std::string name;
  int64_t file_count = 0;
  int64_t bytes = 0;
};

struct CacheVersionPreview {
  std::string version;
  int64_t file_count = 0;
  int64_t bytes = 0;
  int64_t last_access_ms = 0;
  bool recommend_keep = false;
};

// 按总字节数降序；并列时按名字升序，保证界面顺序稳定。
std::vector<CacheUsageGroup> GroupCacheEntriesByCategory(
    const std::vector<CacheEntryInfo>& entries);
std::vector<CacheUsageGroup> GroupCacheEntriesByVersion(
    const std::vector<CacheEntryInfo>& entries);

// |now_ms| 是当前 UTC 毫秒。先取所有条目里最大的 last_access_ms 作为
// 「最近使用」，再按组算保留建议。
std::vector<CacheVersionPreview> BuildCacheVersionPreview(
    const std::vector<CacheEntryInfo>& entries,
    int64_t now_ms);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_CACHE_VERSIONS_H_
