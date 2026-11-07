// Copyright 2026 Grancypher. All rights reserved.
//
// cache_versions 单测：分类/版本分组与「建议保留」规则。

#include "grancypher/core/cache_versions.h"

#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

constexpr int64_t kNow = 1800000000000;

CacheEntryInfo Entry(const std::string& key,
                     const std::string& category,
                     const std::string& version,
                     int64_t length,
                     int64_t last_access) {
  CacheEntryInfo entry;
  entry.key = key;
  entry.category = category;
  entry.version = version;
  entry.length = length;
  entry.last_access_ms = last_access;
  return entry;
}

TEST(CacheVersionsTest, GroupsByCategorySortedByBytes) {
  const std::vector<CacheEntryInfo> entries = {
      Entry("a", "image", "1", 100, 10),
      Entry("b", "image", "1", 200, 20),
      Entry("c", "script", "1", 500, 30),
  };
  const std::vector<CacheUsageGroup> groups =
      GroupCacheEntriesByCategory(entries);
  ASSERT_EQ(2u, groups.size());
  EXPECT_EQ("script", groups[0].name);
  EXPECT_EQ(1, groups[0].file_count);
  EXPECT_EQ(500, groups[0].bytes);
  EXPECT_EQ("image", groups[1].name);
  EXPECT_EQ(2, groups[1].file_count);
  EXPECT_EQ(300, groups[1].bytes);
}

TEST(CacheVersionsTest, GroupsByVersionAndBreaksTiesByName) {
  const std::vector<CacheEntryInfo> entries = {
      Entry("a", "image", "b", 100, 10),
      Entry("b", "image", "a", 100, 20),
      Entry("c", "script", "c", 300, 30),
  };
  const std::vector<CacheUsageGroup> groups =
      GroupCacheEntriesByVersion(entries);
  ASSERT_EQ(3u, groups.size());
  EXPECT_EQ("c", groups[0].name);
  EXPECT_EQ("a", groups[1].name);
  EXPECT_EQ("b", groups[2].name);
}

TEST(CacheVersionsTest, RecommendsLatestAndRecentVersions) {
  const std::vector<CacheEntryInfo> entries = {
      Entry("a", "image", "latest", 100, kNow),
      Entry("b", "image", "recent", 100, kNow - 2LL * 24 * 60 * 60 * 1000),
      Entry("c", "image", "old", 100, kNow - 30LL * 24 * 60 * 60 * 1000),
  };
  const std::vector<CacheVersionPreview> preview =
      BuildCacheVersionPreview(entries, kNow);
  ASSERT_EQ(3u, preview.size());
  EXPECT_EQ("latest", preview[0].version);
  EXPECT_TRUE(preview[0].recommend_keep);
  EXPECT_EQ("recent", preview[1].version);
  EXPECT_TRUE(preview[1].recommend_keep);
  EXPECT_EQ("old", preview[2].version);
  EXPECT_FALSE(preview[2].recommend_keep);
}

TEST(CacheVersionsTest, LatestVersionStaysRecommendedEvenIfOldClock) {
  const std::vector<CacheEntryInfo> entries = {
      Entry("a", "image", "only", 100, kNow - 90LL * 24 * 60 * 60 * 1000),
  };
  const std::vector<CacheVersionPreview> preview =
      BuildCacheVersionPreview(entries, kNow);
  ASSERT_EQ(1u, preview.size());
  EXPECT_TRUE(preview[0].recommend_keep);
  EXPECT_EQ(100, preview[0].bytes);
  EXPECT_EQ(1, preview[0].file_count);
}

}  // namespace
}  // namespace grancypher
