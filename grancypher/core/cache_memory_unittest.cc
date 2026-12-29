// Copyright 2026 Grancypher. All rights reserved.
//
// cache_memory 单测：SLRU 的准入、晋升、淘汰与 epoch 失效。

#include "grancypher/core/cache_memory.h"

#include <memory>
#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

std::shared_ptr<const std::string> Bytes(size_t size, char fill = 'x') {
  return std::make_shared<const std::string>(size, fill);
}

TEST(CacheMemoryTest, DisabledCacheRejectsEverything) {
  ResourceMemoryCache cache;
  cache.Configure(false, 64);
  EXPECT_FALSE(cache.AdmissionEpoch(100).has_value());
  cache.Add("k", "sha", Bytes(100), 0);
  EXPECT_EQ(nullptr, cache.Get("k", "sha"));
  const MemoryCacheStatistics stats = cache.GetStatistics();
  EXPECT_FALSE(stats.enabled);
  EXPECT_EQ(0, stats.entries);
}

TEST(CacheMemoryTest, StoresAndCountsHits) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  const auto epoch = cache.AdmissionEpoch(1024);
  ASSERT_TRUE(epoch.has_value());
  auto bytes = Bytes(1024);
  cache.Add("k", "sha", bytes, *epoch);
  EXPECT_TRUE(cache.Contains("k", "sha"));
  EXPECT_FALSE(cache.Contains("k", "other"));

  const auto first = cache.Get("k", "sha");
  ASSERT_NE(nullptr, first);
  EXPECT_EQ(*bytes, *first);
  EXPECT_NE(nullptr, cache.Get("k", "sha", /*count_hit=*/false));

  const MemoryCacheStatistics stats = cache.GetStatistics();
  EXPECT_TRUE(stats.enabled);
  EXPECT_EQ(1, stats.entries);
  EXPECT_EQ(1024, stats.bytes);
  EXPECT_EQ(32 * 1024 * 1024, stats.limit_bytes);
  EXPECT_EQ(1, stats.hits);
}

TEST(CacheMemoryTest, ShaMismatchRemovesEntry) {
  ResourceMemoryCache cache;
  cache.Configure(true, 64);
  const auto epoch = cache.AdmissionEpoch(10);
  cache.Add("k", "sha", Bytes(10), *epoch);
  EXPECT_EQ(nullptr, cache.Get("k", "different"));
  EXPECT_EQ(0, cache.GetStatistics().entries);
}

TEST(CacheMemoryTest, ConfigureInvalidatesOldEpoch) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  const auto old_epoch = cache.AdmissionEpoch(10);
  ASSERT_TRUE(old_epoch.has_value());
  cache.Configure(true, 64);
  EXPECT_NE(*old_epoch, *cache.AdmissionEpoch(10));
  cache.Add("k", "sha", Bytes(10), *old_epoch);
  EXPECT_FALSE(cache.Contains("k", "sha"));
}

TEST(CacheMemoryTest, RejectsOversizedItems) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  EXPECT_FALSE(cache.AdmissionEpoch(0).has_value());
  EXPECT_FALSE(
      cache.AdmissionEpoch(ResourceMemoryCache::kMaximumItemBytes + 1)
          .has_value());
  EXPECT_TRUE(
      cache.AdmissionEpoch(ResourceMemoryCache::kMaximumItemBytes).has_value());
  const auto epoch = cache.AdmissionEpoch(ResourceMemoryCache::kMaximumItemBytes);
  cache.Add("big", "sha",
            Bytes(ResourceMemoryCache::kMaximumItemBytes + 1), *epoch);
  EXPECT_FALSE(cache.Contains("big", "sha"));
}

TEST(CacheMemoryTest, EvictsOldestProbationFirst) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  constexpr size_t kSize = 900 * 1024;
  const auto epoch = cache.AdmissionEpoch(kSize);
  for (int i = 0; i < 40; ++i) {
    cache.Add("k" + std::to_string(i), "sha", Bytes(kSize, 'a'),
              *epoch);
  }
  const MemoryCacheStatistics stats = cache.GetStatistics();
  EXPECT_LE(stats.bytes, stats.limit_bytes);
  EXPECT_FALSE(cache.Contains("k0", "sha"));
  EXPECT_TRUE(cache.Contains("k39", "sha"));
}

TEST(CacheMemoryTest, PromoteOnHitAndDemoteWhenProtectedOverflows) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  constexpr size_t kSize = 900 * 1024;
  const auto epoch = cache.AdmissionEpoch(kSize);
  for (int i = 0; i < 30; ++i) {
    cache.Add("k" + std::to_string(i), "sha", Bytes(kSize, 'b'), *epoch);
    EXPECT_NE(nullptr, cache.Get("k" + std::to_string(i), "sha"));
  }
  // 30 × 900 KiB = 26.4 MiB > 24 MiB（32 MiB 的 3/4），必须已经降级，
  // 总占用仍然不超过上限。
  const MemoryCacheStatistics stats = cache.GetStatistics();
  EXPECT_LE(stats.bytes, stats.limit_bytes);
  EXPECT_EQ(30, stats.entries);
  EXPECT_EQ(30, stats.hits);
}

TEST(CacheMemoryTest, ClearResetsEntriesButKeepsHitCounter) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  const auto epoch = cache.AdmissionEpoch(10);
  cache.Add("k", "sha", Bytes(10), *epoch);
  EXPECT_NE(nullptr, cache.Get("k", "sha"));
  cache.Clear();
  EXPECT_FALSE(cache.Contains("k", "sha"));
  EXPECT_EQ(0, cache.GetStatistics().entries);
  EXPECT_EQ(1, cache.GetStatistics().hits);
  cache.Add("k", "sha", Bytes(10), *epoch);
  EXPECT_FALSE(cache.Contains("k", "sha"));
}

TEST(CacheMemoryTest, RefreshingProtectedEntryKeepsItAheadOfDemotedEntry) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  const auto bytes = Bytes(ResourceMemoryCache::kMaximumItemBytes);
  const auto epoch = cache.AdmissionEpoch(bytes->size());
  ASSERT_TRUE(epoch.has_value());
  for (int i = 0; i < 32; ++i) {
    cache.Add(std::to_string(i), "sha", bytes, *epoch);
  }
  for (int i = 0; i < 24; ++i) {
    EXPECT_EQ(bytes, cache.Get(std::to_string(i), "sha"));
  }
  EXPECT_EQ(bytes, cache.Get("0", "sha"));
  EXPECT_EQ(bytes, cache.Get("24", "sha"));
  for (int i = 32; i < 40; ++i) {
    cache.Add(std::to_string(i), "sha", bytes, *epoch);
  }
  EXPECT_TRUE(cache.Contains("0", "sha"));
  EXPECT_FALSE(cache.Contains("1", "sha"));
  cache.Remove("0");
  cache.Remove("24");
  EXPECT_EQ(30, cache.GetStatistics().entries);
}

TEST(CacheMemoryTest, RemoveDropsBytes) {
  ResourceMemoryCache cache;
  cache.Configure(true, 32);
  const auto epoch = cache.AdmissionEpoch(100);
  cache.Add("a", "sha", Bytes(100), *epoch);
  cache.Add("b", "sha", Bytes(200), *epoch);
  cache.Remove("a");
  const MemoryCacheStatistics stats = cache.GetStatistics();
  EXPECT_EQ(1, stats.entries);
  EXPECT_EQ(200, stats.bytes);
}

}  // namespace
}  // namespace grancypher
