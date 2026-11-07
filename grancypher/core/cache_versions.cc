// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/cache_versions.h"

#include <algorithm>
#include <map>
#include <utility>

namespace grancypher {
namespace {

constexpr int64_t kSevenDaysMs = 7LL * 24 * 60 * 60 * 1000;

std::vector<CacheUsageGroup> SortedGroups(
    const std::map<std::string, CacheUsageGroup>& groups) {
  std::vector<CacheUsageGroup> result;
  result.reserve(groups.size());
  for (const auto& entry : groups) {
    result.push_back(entry.second);
  }
  std::sort(result.begin(), result.end(),
            [](const CacheUsageGroup& left, const CacheUsageGroup& right) {
              if (left.bytes != right.bytes) {
                return left.bytes > right.bytes;
              }
              return left.name < right.name;
            });
  return result;
}

}  // namespace

std::vector<CacheUsageGroup> GroupCacheEntriesByCategory(
    const std::vector<CacheEntryInfo>& entries) {
  std::map<std::string, CacheUsageGroup> groups;
  for (const CacheEntryInfo& entry : entries) {
    CacheUsageGroup& group = groups[entry.category];
    group.name = entry.category;
    ++group.file_count;
    group.bytes += entry.length;
  }
  return SortedGroups(groups);
}

std::vector<CacheUsageGroup> GroupCacheEntriesByVersion(
    const std::vector<CacheEntryInfo>& entries) {
  std::map<std::string, CacheUsageGroup> groups;
  for (const CacheEntryInfo& entry : entries) {
    CacheUsageGroup& group = groups[entry.version];
    group.name = entry.version;
    ++group.file_count;
    group.bytes += entry.length;
  }
  return SortedGroups(groups);
}

std::vector<CacheVersionPreview> BuildCacheVersionPreview(
    const std::vector<CacheEntryInfo>& entries,
    int64_t now_ms) {
  int64_t latest_access = 0;
  for (const CacheEntryInfo& entry : entries) {
    latest_access = std::max(latest_access, entry.last_access_ms);
  }
  std::map<std::string, CacheVersionPreview> groups;
  for (const CacheEntryInfo& entry : entries) {
    CacheVersionPreview& group = groups[entry.version];
    group.version = entry.version;
    ++group.file_count;
    group.bytes += entry.length;
    group.last_access_ms = std::max(group.last_access_ms, entry.last_access_ms);
  }
  std::vector<CacheVersionPreview> result;
  result.reserve(groups.size());
  const int64_t cutoff = now_ms - kSevenDaysMs;
  for (auto& entry : groups) {
    CacheVersionPreview& group = entry.second;
    group.recommend_keep =
        group.last_access_ms >= cutoff || group.last_access_ms == latest_access;
    result.push_back(std::move(group));
  }
  std::sort(result.begin(), result.end(),
            [](const CacheVersionPreview& left,
               const CacheVersionPreview& right) {
              if (left.last_access_ms != right.last_access_ms) {
                return left.last_access_ms > right.last_access_ms;
              }
              return left.version < right.version;
            });
  return result;
}

}  // namespace grancypher
