// Copyright 2026 Grancypher. All rights reserved.
//
// cache_policy 单测：准入规则必须与旧版逐条一致，宁可不缓存也不能缓存错。

#include "grancypher/core/cache_policy.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

constexpr char kAsset[] =
    "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/a.png";
constexpr char kAssetEn[] =
    "https://prd-game-a-granbluefantasy.akamaized.net/assets_en/123456/js/a.js";
constexpr char kSteam[] =
    "https://prd-game-a3-granbluefantasy-steam.akamaized.net/assets/123456/a.webp";

TEST(CachePolicyTest, ParsesHttpsUrlParts) {
  CacheUrlParts parts;
  ASSERT_TRUE(ParseCacheUrl(
      "https://user@Prd-Game-A1-GranblueFantasy.Akamaized.net:443/"
      "assets/123456/a.png?x=1#frag",
      &parts));
  EXPECT_EQ("https", parts.scheme);
  EXPECT_EQ("user", parts.userinfo);
  EXPECT_EQ("prd-game-a1-granbluefantasy.akamaized.net", parts.host);
  EXPECT_EQ(443, parts.port);
  EXPECT_TRUE(parts.default_port);
  EXPECT_EQ("/assets/123456/a.png", parts.path);
  EXPECT_EQ("x=1", parts.query);
  EXPECT_EQ("frag", parts.fragment);
}

TEST(CachePolicyTest, RejectsMalformedUrls) {
  CacheUrlParts parts;
  EXPECT_FALSE(ParseCacheUrl("", &parts));
  EXPECT_FALSE(ParseCacheUrl("https://", &parts));
  EXPECT_FALSE(ParseCacheUrl("https://host:abc/a", &parts));
  EXPECT_FALSE(ParseCacheUrl("https://host/a b", &parts));
  EXPECT_FALSE(ParseCacheUrl("https://host\\a", &parts));
  EXPECT_FALSE(ParseCacheUrl("1https://host/a", &parts));
}

TEST(CachePolicyTest, AcceptsOfficialCdnShapes) {
  EXPECT_TRUE(IsCacheableResourceUrl(kAsset));
  EXPECT_TRUE(IsCacheableResourceUrl(kAssetEn));
  EXPECT_TRUE(IsCacheableResourceUrl(kSteam));
  EXPECT_TRUE(IsCacheableResourceUrl(
      "https://prd-game-a-granbluefantasy.akamaized.net/assets/123456/a.css"));
  EXPECT_TRUE(IsCacheableResourceUrl(
      "https://prd-game-a12-granbluefantasy.akamaized.net/assets/123456/a.json"));
}

TEST(CachePolicyTest, AcceptsSafeVersionQueries) {
  const std::string base =
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/img/a.png";
  EXPECT_TRUE(IsCacheableResourceUrl(base + "?v=123456"));
  EXPECT_TRUE(IsCacheableResourceUrl(base + "?ver=123456"));
  EXPECT_TRUE(IsCacheableResourceUrl(base + "?VERSION=123456"));
  EXPECT_TRUE(IsCacheableResourceUrl(base + "?_=123456"));
  EXPECT_TRUE(IsCacheableResourceUrl(base + "?123456"));
  EXPECT_TRUE(IsCacheableResourceUrl(base + "?v=1&ver=2"));
  EXPECT_TRUE(IsCacheableResourceUrl(base + "?v=1&"));
}

TEST(CachePolicyTest, RejectsUnsafeOrUnversionedUrls) {
  const std::string base =
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/img/a.png";
  EXPECT_FALSE(IsCacheableResourceUrl(base));
  EXPECT_FALSE(IsCacheableResourceUrl(base + "?foo=1"));
  EXPECT_FALSE(IsCacheableResourceUrl(base + "?v="));
  EXPECT_FALSE(IsCacheableResourceUrl(base + "?=1"));
  EXPECT_FALSE(IsCacheableResourceUrl(base + "?v=1&foo=2"));
  EXPECT_FALSE(IsCacheableResourceUrl(base + "?v=1&x"));
  EXPECT_FALSE(IsCacheableResourceUrl(
      "http://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/a.png"));
  EXPECT_FALSE(IsCacheableResourceUrl(
      "https://evil.example.com/assets/123456/a.png"));
  EXPECT_FALSE(IsCacheableResourceUrl(
      "https://prd-game-a123-granbluefantasy.akamaized.net/assets/123456/a.png"));
  EXPECT_FALSE(IsCacheableResourceUrl(
      "https://prd-game-a1-granbluefantasy.akamaized.net/other/123456/a.png"));
  EXPECT_FALSE(IsCacheableResourceUrl(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/a.html"));
  EXPECT_FALSE(IsCacheableResourceUrl(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/a.png"));
}

TEST(CachePolicyTest, DescribesCategoryAndVersion) {
  const CacheResourceDescriptor png = DescribeCacheResource(kAsset);
  EXPECT_EQ("image", png.category);
  EXPECT_EQ("123456", png.version);

  const CacheResourceDescriptor js = DescribeCacheResource(kAssetEn);
  EXPECT_EQ("script", js.category);
  EXPECT_EQ("123456", js.version);

  const CacheResourceDescriptor query = DescribeCacheResource(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/a.png?v=12%33");
  EXPECT_EQ("query:123", query.version);

  const CacheResourceDescriptor unknown = DescribeCacheResource(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/a.png");
  EXPECT_EQ("unknown", unknown.version);

  EXPECT_EQ("style", DescribeCacheResource(
                         "https://prd-game-a1-granbluefantasy.akamaized.net/"
                         "assets/1/a.css").category);
  EXPECT_EQ("font", DescribeCacheResource(
                        "https://prd-game-a1-granbluefantasy.akamaized.net/"
                        "assets/1/a.woff2").category);
  EXPECT_EQ("audio", DescribeCacheResource(
                         "https://prd-game-a1-granbluefantasy.akamaized.net/"
                         "assets/1/a.mp3").category);
  EXPECT_EQ("video", DescribeCacheResource(
                         "https://prd-game-a1-granbluefantasy.akamaized.net/"
                         "assets/1/a.webm").category);
  EXPECT_EQ("data", DescribeCacheResource(
                        "https://prd-game-a1-granbluefantasy.akamaized.net/"
                        "assets/1/a.json").category);
  EXPECT_EQ("image", DescribeCacheResource(
                         "https://prd-game-a1-granbluefantasy.akamaized.net/"
                         "assets/1/a.bin",
                         "image/png")
                         .category);
}

TEST(CachePolicyTest, ClassifiesGamePages) {
  EXPECT_EQ(CachePageCategory::kHome,
            ClassifyGamePage("https://game.granbluefantasy.jp/#mypage"));
  EXPECT_EQ(CachePageCategory::kHome,
            ClassifyGamePage("https://game.granbluefantasy.jp/#/mypage"));
  EXPECT_EQ(CachePageCategory::kQuest,
            ClassifyGamePage(
                "https://game.granbluefantasy.jp/#quest/assist/123"));
  EXPECT_EQ(CachePageCategory::kParty,
            ClassifyGamePage("https://game.granbluefantasy.jp/#party"));
  EXPECT_EQ(CachePageCategory::kInventory,
            ClassifyGamePage("https://game.granbluefantasy.jp/#weapon"));
  EXPECT_EQ(CachePageCategory::kInventory,
            ClassifyGamePage("https://game.granbluefantasy.jp/#summon"));
  EXPECT_EQ(CachePageCategory::kBlocked,
            ClassifyGamePage("https://game.granbluefantasy.jp/#raid/1"));
  EXPECT_EQ(CachePageCategory::kBlocked,
            ClassifyGamePage("https://gbf.game.mbga.jp/#coopraid"));
  EXPECT_EQ(CachePageCategory::kNone,
            ClassifyGamePage("https://example.com/#mypage"));
  EXPECT_EQ(CachePageCategory::kNone,
            ClassifyGamePage("http://game.granbluefantasy.jp/#mypage"));
  EXPECT_EQ(CachePageCategory::kNone,
            ClassifyGamePage(
                "https://game.granbluefantasy.jp:8443/#mypage"));
}

TEST(CachePolicyTest, PageCategoryNamesRoundTrip) {
  const CachePageCategory categories[] = {
      CachePageCategory::kNone,    CachePageCategory::kBlocked,
      CachePageCategory::kHome,    CachePageCategory::kQuest,
      CachePageCategory::kParty,   CachePageCategory::kInventory,
  };
  for (CachePageCategory category : categories) {
    EXPECT_EQ(category,
              CachePageCategoryFromName(CachePageCategoryName(category)));
  }
  EXPECT_TRUE(IsLearnablePage(CachePageCategory::kHome));
  EXPECT_TRUE(IsLearnablePage(CachePageCategory::kInventory));
  EXPECT_FALSE(IsLearnablePage(CachePageCategory::kBlocked));
  EXPECT_FALSE(IsLearnablePage(CachePageCategory::kNone));
}

}  // namespace
}  // namespace grancypher
