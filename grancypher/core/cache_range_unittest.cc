// Copyright 2026 Grancypher. All rights reserved.
//
// cache_range 单测：只接受单段 bytes，432 边界都要对。

#include "grancypher/core/cache_range.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

TEST(CacheRangeTest, EmptyHeaderIsFull) {
  const CacheByteRange range = ParseCacheRange("", 100);
  EXPECT_EQ(CacheRangeKind::kFull, range.kind);
  EXPECT_EQ(0, range.start);
  EXPECT_EQ(100, range.length);
}

TEST(CacheRangeTest, ParsesClosedAndOpenRanges) {
  CacheByteRange range = ParseCacheRange("bytes=10-19", 100);
  EXPECT_EQ(CacheRangeKind::kPartial, range.kind);
  EXPECT_EQ(10, range.start);
  EXPECT_EQ(10, range.length);

  range = ParseCacheRange("bytes=90-", 100);
  EXPECT_EQ(CacheRangeKind::kPartial, range.kind);
  EXPECT_EQ(90, range.start);
  EXPECT_EQ(10, range.length);

  range = ParseCacheRange("BYTES=0-999", 100);
  EXPECT_EQ(CacheRangeKind::kPartial, range.kind);
  EXPECT_EQ(0, range.start);
  EXPECT_EQ(100, range.length);
}

TEST(CacheRangeTest, ParsesSuffixRanges) {
  CacheByteRange range = ParseCacheRange("bytes=-10", 100);
  EXPECT_EQ(CacheRangeKind::kPartial, range.kind);
  EXPECT_EQ(90, range.start);
  EXPECT_EQ(10, range.length);

  range = ParseCacheRange("bytes=-200", 100);
  EXPECT_EQ(CacheRangeKind::kPartial, range.kind);
  EXPECT_EQ(0, range.start);
  EXPECT_EQ(100, range.length);
}

TEST(CacheRangeTest, ReportsUnsatisfiable) {
  EXPECT_EQ(CacheRangeKind::kUnsatisfiable,
            ParseCacheRange("bytes=-0", 100).kind);
  EXPECT_EQ(CacheRangeKind::kUnsatisfiable,
            ParseCacheRange("bytes=100-", 100).kind);
  EXPECT_EQ(CacheRangeKind::kUnsatisfiable,
            ParseCacheRange("bytes=200-300", 100).kind);
}

TEST(CacheRangeTest, BypassesMalformedRanges) {
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("items=0-1", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("bytes=0-1,3-4", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("bytes=1-2-3", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("bytes=a-2", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("bytes=5-2", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("bytes=+1-2", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("bytes=-", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass,
            ParseCacheRange("bytes=99999999999999999999-", 100).kind);
  EXPECT_EQ(CacheRangeKind::kBypass, ParseCacheRange("bytes=0-1", 0).kind);
  std::string long_header = "bytes=0-1";
  long_header += std::string(140, ' ');
  EXPECT_EQ(CacheRangeKind::kBypass,
            ParseCacheRange(long_header, 100).kind);
}

TEST(CacheRangeTest, TrimsWhitespaceAroundValue) {
  const CacheByteRange range = ParseCacheRange("bytes= 10-19 ", 100);
  EXPECT_EQ(CacheRangeKind::kPartial, range.kind);
  EXPECT_EQ(10, range.start);
  EXPECT_EQ(10, range.length);
}

}  // namespace
}  // namespace grancypher
