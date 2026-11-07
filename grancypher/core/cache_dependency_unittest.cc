// Copyright 2026 Grancypher. All rights reserved.
//
// cache_dependency 单测：有界字面量读取器不执行代码，只收明确地址。

#include "grancypher/core/cache_dependency.h"

#include <algorithm>
#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

constexpr char kSource[] =
    "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/js/app.js";

bool Contains(const std::vector<std::string>& values,
              const std::string& value) {
  return std::find(values.begin(), values.end(), value) != values.end();
}

TEST(CacheDependencyTest, OnlyScriptAndDataSourcesQualify) {
  EXPECT_TRUE(IsCacheDependencySource(kSource));
  EXPECT_TRUE(IsCacheDependencySource(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/a.json"));
  EXPECT_FALSE(IsCacheDependencySource(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/a.css"));
  EXPECT_FALSE(IsCacheDependencySource(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/a.png"));
  EXPECT_FALSE(IsCacheDependencySource(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/a.js"));
  EXPECT_FALSE(IsCacheDependencySource(
      "https://prd-game-a1-granbluefantasy.akamaized.net:8443/assets/"
      "123456/a.js"));
  EXPECT_FALSE(IsCacheDependencySource(
      "https://user@prd-game-a1-granbluefantasy.akamaized.net/assets/"
      "123456/a.js"));
  EXPECT_FALSE(IsCacheDependencySource(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/"
      "123456/a.js#frag"));
}

TEST(CacheDependencyTest, ResolvesRelativeAndRootPaths) {
  const std::vector<std::string> refs = ExtractCacheDependencies(
      kSource,
      "'../img/a.png'; \"/assets/123456/data/b.json\"; "
      "'//prd-game-a1-granbluefantasy.akamaized.net/assets/123456/c.css';");
  ASSERT_EQ(3u, refs.size());
  EXPECT_TRUE(Contains(
      refs,
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/a.png"));
  EXPECT_TRUE(Contains(
      refs,
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/data/b.json"));
  EXPECT_TRUE(Contains(
      refs,
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/c.css"));
}

TEST(CacheDependencyTest, NormalizesDotSegments) {
  const std::vector<std::string> refs =
      ExtractCacheDependencies(kSource, "'./../img/./a.png'");
  ASSERT_EQ(1u, refs.size());
  EXPECT_EQ(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/a.png",
      refs[0]);
}

TEST(CacheDependencyTest, InheritsSourceVersionQueryOnlyWhenNeeded) {
  constexpr char kSourceQuery[] =
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/js/app.js"
      "?v=123456";
  const std::vector<std::string> refs =
      ExtractCacheDependencies(kSourceQuery, "'img/a.png'");
  ASSERT_EQ(1u, refs.size());
  EXPECT_EQ(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/js/img/a.png"
      "?v=123456",
      refs[0]);

  // 目标自己带版本段时不再继承查询；旧版把 "123456" 与 "query:123456"
  // 视为不同版本，因此这个依赖会被放弃。
  const std::vector<std::string> versioned = ExtractCacheDependencies(
      kSourceQuery, "'/assets/123456/img/b.png'");
  EXPECT_TRUE(versioned.empty());
}

TEST(CacheDependencyTest, RejectsOtherVersionsAndMedia) {
  const std::vector<std::string> refs = ExtractCacheDependencies(
      kSource,
      "'https://prd-game-a1-granbluefantasy.akamaized.net/assets/999999/a.png';"
      "'../audio/a.mp3';"
      "'../video/a.webm';"
      "'https://example.com/assets/123456/a.png';");
  EXPECT_TRUE(refs.empty());
}

TEST(CacheDependencyTest, SkipsCommentsTemplatesAndConcatenation) {
  const std::vector<std::string> refs = ExtractCacheDependencies(
      kSource,
      "// '../img/comment.png'\n"
      "/* '../img/block.png' */\n"
      "const t = `../img/template.png`;\n"
      "const a = '../img/a.png' + '?v=1';\n"
      "'../img/real.png';");
  ASSERT_EQ(1u, refs.size());
  EXPECT_EQ(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/real.png",
      refs[0]);
}

TEST(CacheDependencyTest, CapsAtThirtyTwoUniqueReferences) {
  std::string source;
  for (int i = 0; i < 40; ++i) {
    source += "'../img/" + std::to_string(i) + ".png';";
  }
  const std::vector<std::string> refs =
      ExtractCacheDependencies(kSource, source);
  EXPECT_EQ(kMaximumCacheDependencyReferences,
            static_cast<int>(refs.size()));
  EXPECT_TRUE(Contains(
      refs,
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/0.png"));
  EXPECT_FALSE(Contains(
      refs,
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/39.png"));
}

TEST(CacheDependencyTest, ParsesJsonStringsRecursively) {
  const std::vector<std::string> refs = ExtractCacheDependencies(
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/data/"
      "index.json",
      R"({"files":["../img/a.png",{"deep":"../img/b.png"}],"count":2})");
  ASSERT_EQ(2u, refs.size());
  EXPECT_TRUE(Contains(
      refs,
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/a.png"));
  EXPECT_TRUE(Contains(
      refs,
      "https://prd-game-a1-granbluefantasy.akamaized.net/assets/123456/img/b.png"));
}

TEST(CacheDependencyTest, IgnoresOversizedOrInvalidInput) {
  EXPECT_TRUE(ExtractCacheDependencies(kSource, std::string(1024 * 1024 + 1, 'x'))
                  .empty());
  EXPECT_TRUE(ExtractCacheDependencies(kSource, "").empty());
  EXPECT_TRUE(ExtractCacheDependencies(
                  "https://prd-game-a1-granbluefantasy.akamaized.net/assets/"
                  "123456/a.css",
                  "'../img/a.png'")
                  .empty());
}

}  // namespace
}  // namespace grancypher
