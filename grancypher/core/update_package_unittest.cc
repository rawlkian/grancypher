// Copyright 2026 Grancypher. All rights reserved.
//
// update_package 单测：更新包（Portable zip）条目校验，逐条对齐旧版
// UpdateService.ExtractPortable 的拒绝条件。

#include "grancypher/core/update_package.h"

#include <string>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

constexpr long long kGiB = 1024LL * 1024 * 1024;

PayloadEntry File(std::string name, long long size = 1024) {
  PayloadEntry entry;
  entry.name = std::move(name);
  entry.size = size;
  return entry;
}

PayloadEntry Dir(std::string name) {
  PayloadEntry entry;
  entry.name = std::move(name);
  entry.is_dir = true;
  return entry;
}

bool Validate(const std::vector<PayloadEntry>& entries,
              std::string* prefix,
              std::string* error) {
  return ValidateUpdatePayload(entries, "grancypher_qt.exe", prefix, error);
}

TEST(UpdatePackageTest, AcceptsPayloadAtArchiveRoot) {
  std::string prefix = "unset";
  std::string error = "unset";
  EXPECT_TRUE(Validate({File("grancypher_qt.exe"),
                        File("Qt6Core.dll"),
                        File("lib/Qt6Widgets.dll")},
                       &prefix, &error));
  EXPECT_EQ(prefix, "");
  EXPECT_TRUE(error.empty());
}

TEST(UpdatePackageTest, AcceptsPayloadInSingleTopDirectory) {
  std::string prefix;
  std::string error;
  // 包里常见的目录占位条目不应影响校验，也不参与重复路径判断。
  EXPECT_TRUE(Validate({Dir("Grancypher/"),
                        File("Grancypher/grancypher_qt.exe"),
                        File("Grancypher\\resources\\app.dat"),
                        Dir("Grancypher/resources/")},
                       &prefix, &error));
  EXPECT_EQ(prefix, "Grancypher/");
  EXPECT_TRUE(error.empty());
}

TEST(UpdatePackageTest, RejectsMissingExecutable) {
  std::string error;
  EXPECT_FALSE(Validate({File("Qt6Core.dll")}, nullptr, &error));
  EXPECT_FALSE(error.empty());
  error.clear();
  EXPECT_FALSE(Validate({}, nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsMultipleExecutables) {
  std::string error;
  EXPECT_FALSE(Validate({File("a/grancypher_qt.exe"),
                         File("b/GRANCYPHER_QT.EXE")},
                        nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, ExeNameMustMatchRunningProgram) {
  std::string error;
  // 旧版 C# 包里的 Grancypher.exe 不能被当成可更新载荷。
  EXPECT_FALSE(ValidateUpdatePayload({File("Grancypher.exe")},
                                     "grancypher_qt.exe", nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsFilesOutsideExecutableDirectory) {
  std::string error;
  EXPECT_FALSE(Validate({Dir("Grancypher/"),
                         File("Grancypher/grancypher_qt.exe"),
                         File("other.dll")},
                        nullptr, &error));
  EXPECT_FALSE(error.empty());
  error.clear();
  EXPECT_FALSE(Validate({Dir("Grancypher/"),
                         File("Grancypher/grancypher_qt.exe"),
                         File("Grancypher2/x.dll")},
                        nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsPathTraversal) {
  std::string error;
  EXPECT_FALSE(Validate({Dir("Grancypher/"),
                         File("Grancypher/grancypher_qt.exe"),
                         File("Grancypher/../evil.dll")},
                        nullptr, &error));
  EXPECT_FALSE(error.empty());
  // 目录条目同样会落地（QZipReader extractAll 会建目录），不能放过。
  error.clear();
  EXPECT_FALSE(Validate({Dir("Grancypher/"),
                         File("Grancypher/grancypher_qt.exe"),
                         Dir("Grancypher/../../outside/")},
                        nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsAbsolutePaths) {
  std::string error;
  EXPECT_FALSE(Validate({File("/grancypher_qt.exe")}, nullptr, &error));
  EXPECT_FALSE(error.empty());
  error.clear();
  EXPECT_FALSE(Validate({File("C:/grancypher_qt.exe")}, nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsReservedDeviceNames) {
  std::string error;
  EXPECT_FALSE(Validate({File("grancypher_qt.exe"), File("NUL.dll")}, nullptr,
                        &error));
  EXPECT_FALSE(error.empty());
  error.clear();
  EXPECT_FALSE(Validate({File("grancypher_qt.exe"), File("sub/com1.txt")},
                        nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsUserDataTargets) {
  for (const char* name : {"settings.json", "bookmarks.json", "shell_ui.json",
                           "Profiles/state.bin", "WebView2/x", "Cache/x",
                           "Logs/host.log", "unins000.exe", "unins000.dat"}) {
    std::string error;
    EXPECT_FALSE(Validate({File("grancypher_qt.exe"), File(name)}, nullptr,
                          &error))
        << name;
    EXPECT_FALSE(error.empty()) << name;
  }
}

TEST(UpdatePackageTest, RejectsSymbolicLinks) {
  PayloadEntry link = File("grancypher_qt.exe");
  link.is_symlink = true;
  std::string error;
  EXPECT_FALSE(Validate({link}, nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsOversizedPayload) {
  std::string error;
  EXPECT_FALSE(Validate(
      {File("grancypher_qt.exe"), File("big.bin", 4 * kGiB + 1)}, nullptr,
      &error));
  EXPECT_FALSE(error.empty());
  // 恰好 4 GiB 仍然允许（上限是「超过」才拒）。
  error.clear();
  EXPECT_TRUE(Validate({File("grancypher_qt.exe"),
                        File("big.bin", 4 * kGiB - 1024)},
                       nullptr, &error));
}

TEST(UpdatePackageTest, RejectsDuplicatePathsIgnoringCase) {
  std::string error;
  EXPECT_FALSE(Validate({File("grancypher_qt.exe"), File("Qt6Core.dll"),
                         File("qt6core.DLL")},
                        nullptr, &error));
  EXPECT_FALSE(error.empty());
}

TEST(UpdatePackageTest, RejectsTrailingDotSpaceAndInvalidChars) {
  std::string error;
  EXPECT_FALSE(Validate({File("grancypher_qt.exe"), File("data.")}, nullptr,
                        &error));
  error.clear();
  EXPECT_FALSE(Validate({File("grancypher_qt.exe"), File("data ")}, nullptr,
                        &error));
  error.clear();
  EXPECT_FALSE(Validate({File("grancypher_qt.exe"), File("Qt6<Core>.dll")},
                        nullptr, &error));
}

TEST(UpdatePackageTest, IsSafePayloadPathRules) {
  std::string error;
  EXPECT_FALSE(IsSafePayloadPath("", &error));
  EXPECT_FALSE(IsSafePayloadPath(".", &error));
  EXPECT_FALSE(IsSafePayloadPath("..", &error));
  EXPECT_FALSE(IsSafePayloadPath("a//b", &error));
  EXPECT_FALSE(IsSafePayloadPath("a/./b", &error));
  EXPECT_FALSE(IsSafePayloadPath("a/..\\b", &error));
  EXPECT_FALSE(IsSafePayloadPath("\\\\server\\share\\x", &error));
  EXPECT_FALSE(IsSafePayloadPath("a:b", &error));
  EXPECT_TRUE(IsSafePayloadPath("lib/Qt6Core.dll", &error));
  EXPECT_TRUE(IsSafePayloadPath("lib\\Qt6Core.dll", &error));
}

}  // namespace
}  // namespace grancypher
