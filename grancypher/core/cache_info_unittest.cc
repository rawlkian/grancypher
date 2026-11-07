// Copyright 2026 Grancypher. All rights reserved.
//
// cache_info 单测：缓存面板报的数字要能对上，别把 Cookies / 设置文件算进去。

#include "grancypher/core/cache_info.h"

#include <filesystem>
#include <fstream>
#include <random>
#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

namespace fs = std::filesystem;

class TempTree {
 public:
  TempTree() {
    std::random_device device;
    path_ = fs::temp_directory_path() /
            ("grancypher_cache_info_" + std::to_string(device()) + "_" +
             std::to_string(device()));
    fs::create_directories(path_);
  }
  ~TempTree() {
    std::error_code code;
    fs::remove_all(path_, code);
  }

  TempTree(const TempTree&) = delete;
  TempTree& operator=(const TempTree&) = delete;

  const fs::path& path() const { return path_; }

  void Write(const fs::path& relative, size_t bytes) const {
    const fs::path target = path_ / relative;
    fs::create_directories(target.parent_path());
    std::ofstream out(target, std::ios::binary);
    out.write(std::string(bytes, 'x').data(),
              static_cast<std::streamsize>(bytes));
  }

 private:
  fs::path path_;
};

bool EndsWith(const std::string& value, const std::string& suffix) {
  return value.size() >= suffix.size() &&
         value.compare(value.size() - suffix.size(), suffix.size(), suffix) ==
             0;
}

TEST(CacheInfoTest, MissingDirectoryIsReportedAsNotExisting) {
  const CacheInfo info = MeasureCache("");
  EXPECT_FALSE(info.exists);
  EXPECT_EQ(0, info.file_count);
  EXPECT_TRUE(info.categories.empty());
}

TEST(CacheInfoTest, CountsOnlyCacheSubdirectories) {
  TempTree tree;
  tree.Write("Default/Cache/one.bin", 100);
  tree.Write("Default/Cache/sub/two.bin", 50);
  tree.Write("Default/Code Cache/three.bin", 10);
  // 下面这些是数据不是缓存，不应该被算进去。
  tree.Write("Default/Cookies", 999);
  tree.Write("Default/Local Storage/leveldb/data", 777);
  tree.Write("Default/History", 555);

  const CacheInfo info = MeasureCache(tree.path().string());

  ASSERT_TRUE(info.exists);
  EXPECT_TRUE(EndsWith(info.directory, "Default"));
  EXPECT_EQ(160u, info.total_bytes);
  EXPECT_EQ(3, info.file_count);
  ASSERT_EQ(2u, info.categories.size());
  EXPECT_EQ("Cache", info.categories[0]);
  EXPECT_EQ("Code Cache", info.categories[1]);
}

TEST(CacheInfoTest, FallsBackToProfileRootWhenDefaultIsAbsent) {
  TempTree tree;
  tree.Write("Cache/only.bin", 32);

  const CacheInfo info = MeasureCache(tree.path().string());

  ASSERT_TRUE(info.exists);
  EXPECT_FALSE(EndsWith(info.directory, "Default"));
  EXPECT_EQ(32u, info.total_bytes);
  EXPECT_EQ(1, info.file_count);
  ASSERT_EQ(1u, info.categories.size());
  EXPECT_EQ("Cache", info.categories[0]);
}

TEST(CacheInfoTest, ExistingButEmptyRootHasNoCategories) {
  TempTree tree;
  fs::create_directories(tree.path() / "Default");

  const CacheInfo info = MeasureCache(tree.path().string());

  ASSERT_TRUE(info.exists);
  EXPECT_EQ(0u, info.total_bytes);
  EXPECT_EQ(0, info.file_count);
  EXPECT_TRUE(info.categories.empty());
}

}  // namespace
}  // namespace grancypher
