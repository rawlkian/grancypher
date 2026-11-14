// Copyright 2026 Grancypher. All rights reserved.
//
// update_check 单测：Release 解析规则逐条对齐旧版 UpdateService.ParseRelease。

#include "grancypher/core/update_check.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

AppVersion Version(int major, int minor, int build, int revision = 0) {
  return AppVersion{major, minor, build, revision};
}

const char kSha256[] =
    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";

std::string AssetEntry(const std::string& name,
                       const std::string& url,
                       long long size,
                       const std::string& digest) {
  return std::string("{\"name\":\"") + name +
         "\",\"browser_download_url\":\"" + url + "\",\"size\":" +
         std::to_string(size) + ",\"digest\":\"" + digest + "\"}";
}

std::string ReleaseJson(const std::string& tag,
                        const std::string& asset_name,
                        const std::string& url,
                        long long size,
                        const std::string& digest,
                        bool draft = false,
                        bool prerelease = false) {
  return std::string("{\"draft\":") + (draft ? "true" : "false") +
         ",\"prerelease\":" + (prerelease ? "true" : "false") +
         ",\"tag_name\":\"" + tag + "\",\"body\":\"更新说明\",\"assets\":[" +
         AssetEntry(asset_name, url, size, digest) + "]}";
}

std::string MultiAssetReleaseJson(const std::string& tag,
                                  const std::string& assets) {
  return std::string("{\"draft\":false,\"prerelease\":false,\"tag_name\":\"") +
         tag + "\",\"body\":\"更新说明\",\"assets\":[" + assets + "]}";
}

std::string DownloadUrl(const std::string& tag, const std::string& name) {
  return "https://github.com/rawlkian/grancypher-release/releases/download/" +
         tag + "/" + name;
}

TEST(UpdateCheckTest, ParsesVersionsWithOneToFourParts) {
  AppVersion version;
  ASSERT_TRUE(ParseAppVersion("1", &version));
  EXPECT_EQ(FormatAppVersion(version), "1.0.0");
  ASSERT_TRUE(ParseAppVersion("1.2", &version));
  EXPECT_EQ(FormatAppVersion(version), "1.2.0");
  ASSERT_TRUE(ParseAppVersion("0.5.6", &version));
  EXPECT_EQ(FormatAppVersion(version), "0.5.6");
  ASSERT_TRUE(ParseAppVersion("1.2.3.4", &version));
  EXPECT_EQ(FormatAppVersion(version), "1.2.3.4");
}

TEST(UpdateCheckTest, RejectsMalformedVersions) {
  AppVersion version;
  EXPECT_FALSE(ParseAppVersion("", &version));
  EXPECT_FALSE(ParseAppVersion("v1.2.3", &version));
  EXPECT_FALSE(ParseAppVersion("1..3", &version));
  EXPECT_FALSE(ParseAppVersion("1.2.3.", &version));
  EXPECT_FALSE(ParseAppVersion("1.2.3.4.5", &version));
  EXPECT_FALSE(ParseAppVersion("1.2.x", &version));
  EXPECT_FALSE(ParseAppVersion("2147483648", &version));
}

TEST(UpdateCheckTest, ComparesNormalizedVersions) {
  EXPECT_EQ(CompareAppVersion(Version(0, 5, 6), Version(0, 5, 6)), 0);
  EXPECT_TRUE(CompareAppVersion(Version(0, 5, 6), Version(0, 5, 7)) < 0);
  EXPECT_TRUE(CompareAppVersion(Version(1, 0, 0), Version(0, 9, 9)) > 0);
  EXPECT_TRUE(CompareAppVersion(Version(0, 5, 6, 1), Version(0, 5, 6)) > 0);
}

TEST(UpdateCheckTest, DraftAndPrereleaseAreIgnored) {
  AppRelease release;
  std::string error;
  const std::string url =
      "https://github.com/rawlkian/grancypher-release/releases/download/v0.5.7/"
      "Grancypher-v0.5.7-Portable-win-x64.zip";
  EXPECT_EQ(ParseLatestRelease(
                ReleaseJson("v0.5.7", "Grancypher-v0.5.7-Portable-win-x64.zip",
                            url, 1024, std::string("sha256:") + kSha256,
                            /*draft=*/true),
                Version(0, 5, 6), "x64", false, &release, &error),
            UpdateParseOutcome::kNoUpdate);
  EXPECT_EQ(ParseLatestRelease(
                ReleaseJson("v0.5.7", "Grancypher-v0.5.7-Portable-win-x64.zip",
                            url, 1024, std::string("sha256:") + kSha256,
                            /*draft=*/false, /*prerelease=*/true),
                Version(0, 5, 6), "x64", false, &release, &error),
            UpdateParseOutcome::kNoUpdate);
}

TEST(UpdateCheckTest, OlderOrSameVersionIsNoUpdate) {
  AppRelease release;
  std::string error;
  EXPECT_EQ(ParseLatestRelease(ReleaseJson("v0.5.6", "x", "", 1, ""),
                               Version(0, 5, 6), "x64", false, &release,
                               &error),
            UpdateParseOutcome::kNoUpdate);
  EXPECT_EQ(ParseLatestRelease(ReleaseJson("v0.5.5", "x", "", 1, ""),
                               Version(0, 5, 6), "x64", false, &release,
                               &error),
            UpdateParseOutcome::kNoUpdate);
}

TEST(UpdateCheckTest, PicksPortableAssetForCurrentArch) {
  AppRelease release;
  std::string error;
  const std::string url =
      "https://github.com/rawlkian/grancypher-release/releases/download/v0.5.7/"
      "Grancypher-v0.5.7-Portable-win-x64.zip";
  ASSERT_EQ(ParseLatestRelease(
                ReleaseJson("v0.5.7", "Grancypher-v0.5.7-Portable-win-x64.zip",
                            url, 4096, std::string("sha256:") + kSha256),
                Version(0, 5, 6), "x64", /*installer_installed=*/false,
                &release, &error),
            UpdateParseOutcome::kUpdate);
  ASSERT_TRUE(release.has_asset);
  EXPECT_EQ(release.version.build, 7);
  EXPECT_EQ(release.tag, "v0.5.7");
  EXPECT_EQ(release.page_url,
            "https://github.com/rawlkian/grancypher-release/releases/tag/"
            "v0.5.7");
  EXPECT_EQ(release.notes, "更新说明");
  EXPECT_EQ(release.asset.name, "Grancypher-v0.5.7-Portable-win-x64.zip");
  EXPECT_EQ(release.asset.url, url);
  EXPECT_EQ(release.asset.sha256, kSha256);
  EXPECT_EQ(release.asset.size, 4096);
  EXPECT_FALSE(release.asset.installer);
}

TEST(UpdateCheckTest, ExtractsCefRuntimeKeyFromProductVersion) {
  EXPECT_EQ(CefRuntimeKeyFromVersion(
                "156.0.14+g4fa4ab5+chromium-156.0.8078.48"),
            "156.0.8078.48");
  EXPECT_EQ(CefRuntimeKeyFromVersion("156.0.8078.48"), "156.0.8078.48");
  EXPECT_EQ(CefRuntimeKeyFromVersion("Chromium-156.0.8078.48"),
            "156.0.8078.48");
  EXPECT_EQ(CefRuntimeKeyFromVersion("156.0.14 "), "156.0.14");
  EXPECT_EQ(CefRuntimeKeyFromVersion(""), "");
  EXPECT_EQ(CefRuntimeKeyFromVersion("156.0"), "");
  EXPECT_EQ(CefRuntimeKeyFromVersion("not a version"), "");
}

TEST(UpdateCheckTest, PrefersAppAssetWhenCefKeyMatches) {
  const std::string app_name =
      "Grancypher-App-v0.5.7-cef156.0.8078.48-win-x64.zip";
  const std::string full_name =
      "Grancypher-v0.5.7-Setup-win-x64.exe";
  const std::string json = MultiAssetReleaseJson(
      "v0.5.7",
      AssetEntry(full_name, DownloadUrl("v0.5.7", full_name), 8192,
                 std::string("sha256:") + kSha256) +
          "," +
          AssetEntry(app_name, DownloadUrl("v0.5.7", app_name), 2048,
                     std::string("sha256:") + kSha256));
  AppRelease release;
  std::string error;
  ASSERT_EQ(ParseLatestRelease(json, Version(0, 5, 6), "x64",
                               /*installer_installed=*/true,
                               "156.0.8078.48", &release, &error),
            UpdateParseOutcome::kUpdate);
  ASSERT_TRUE(release.has_asset);
  EXPECT_EQ(release.asset.name, app_name);
  EXPECT_TRUE(release.asset.app_only);
  // App 包即使当前是安装版也按便携包解压覆盖。
  EXPECT_FALSE(release.asset.installer);
  EXPECT_EQ(release.asset.size, 2048);
}

TEST(UpdateCheckTest, FallsBackToFullAssetWhenCefKeyMismatches) {
  const std::string app_name =
      "Grancypher-App-v0.5.7-cef156.0.8078.48-win-x64.zip";
  const std::string full_name =
      "Grancypher-v0.5.7-Setup-win-x64.exe";
  const std::string json = MultiAssetReleaseJson(
      "v0.5.7",
      AssetEntry(app_name, DownloadUrl("v0.5.7", app_name), 2048,
                 std::string("sha256:") + kSha256) +
          "," +
          AssetEntry(full_name, DownloadUrl("v0.5.7", full_name), 8192,
                     std::string("sha256:") + kSha256));
  AppRelease release;
  std::string error;
  ASSERT_EQ(ParseLatestRelease(json, Version(0, 5, 6), "x64",
                               /*installer_installed=*/true, "156.0.9000.1",
                               &release, &error),
            UpdateParseOutcome::kUpdate);
  ASSERT_TRUE(release.has_asset);
  EXPECT_EQ(release.asset.name, full_name);
  EXPECT_FALSE(release.asset.app_only);
  EXPECT_TRUE(release.asset.installer);
}

TEST(UpdateCheckTest, InvalidAppAssetFallsBackToFullAsset) {
  const std::string app_name =
      "Grancypher-App-v0.5.7-cef156.0.8078.48-win-x64.zip";
  const std::string full_name =
      "Grancypher-v0.5.7-Portable-win-x64.zip";
  const std::string json = MultiAssetReleaseJson(
      "v0.5.7",
      AssetEntry(app_name, DownloadUrl("v0.5.7", app_name), 2048, "") + "," +
          AssetEntry(full_name, DownloadUrl("v0.5.7", full_name), 4096,
                     std::string("sha256:") + kSha256));
  AppRelease release;
  std::string error;
  ASSERT_EQ(ParseLatestRelease(json, Version(0, 5, 6), "x64", false,
                               "156.0.8078.48", &release, &error),
            UpdateParseOutcome::kUpdate);
  ASSERT_TRUE(release.has_asset);
  EXPECT_EQ(release.asset.name, full_name);
  EXPECT_FALSE(release.asset.app_only);
  EXPECT_FALSE(release.asset.installer);
}

TEST(UpdateCheckTest, InstallerInstallPicksSetupAsset) {
  AppRelease release;
  std::string error;
  const std::string url =
      "https://github.com/rawlkian/grancypher-release/releases/download/v0.5.7/"
      "Grancypher-v0.5.7-Setup-win-x64.exe";
  ASSERT_EQ(ParseLatestRelease(
                ReleaseJson("v0.5.7", "Grancypher-v0.5.7-Setup-win-x64.exe",
                            url, 8192, std::string("sha256:") + kSha256),
                Version(0, 5, 6), "x64", /*installer_installed=*/true,
                &release, &error),
            UpdateParseOutcome::kUpdate);
  ASSERT_TRUE(release.has_asset);
  EXPECT_TRUE(release.asset.installer);
}

TEST(UpdateCheckTest, LargeAssetSizeParsesAsNumber) {
  AppRelease release;
  std::string error;
  const std::string url =
      "https://github.com/rawlkian/grancypher-release/releases/download/v0.5.7/"
      "Grancypher-v0.5.7-Portable-win-x64.zip";
  // 20 MB：超出 int32 的 JSON 解析会走 DOUBLE 分支。
  ASSERT_EQ(ParseLatestRelease(
                ReleaseJson("v0.5.7", "Grancypher-v0.5.7-Portable-win-x64.zip",
                            url, 20LL * 1024 * 1024,
                            std::string("sha256:") + kSha256),
                Version(0, 5, 6), "x64", false, &release, &error),
            UpdateParseOutcome::kUpdate);
  ASSERT_TRUE(release.has_asset);
  EXPECT_EQ(release.asset.size, 20LL * 1024 * 1024);
}

TEST(UpdateCheckTest, BadAssetFieldsLeaveReleaseWithoutAsset) {
  const std::string expected =
      "Grancypher-v0.5.7-Portable-win-x64.zip";
  const std::string good_url =
      "https://github.com/rawlkian/grancypher-release/releases/download/v0.5.7/" +
      expected;
  const std::string good_digest = std::string("sha256:") + kSha256;
  const std::string bad_urls[] = {
      // 域名不是 github.com
      "https://evil.example/rawlkian/grancypher-release/releases/download/v0.5.7/" +
          expected,
      // https 外的 scheme
      "http://github.com/rawlkian/grancypher-release/releases/download/v0.5.7/" +
          expected,
      // 仓库路径不对
      "https://github.com/other/repo/releases/download/v0.5.7/" + expected,
  };
  for (const std::string& bad_url : bad_urls) {
    AppRelease release;
    std::string error;
    ASSERT_EQ(ParseLatestRelease(
                  ReleaseJson("v0.5.7", expected, bad_url, 1024, good_digest),
                  Version(0, 5, 6), "x64", false, &release, &error),
              UpdateParseOutcome::kUpdate);
    EXPECT_FALSE(release.has_asset) << bad_url;
  }

  const std::string bad_digests[] = {
      "", "sha256:", "sha1:" + std::string(kSha256),
      "sha256:xyz",
      // 64 个字符里混进非十六进制
      "sha256:" + std::string(63, 'a') + "g",
  };
  for (const std::string& bad_digest : bad_digests) {
    AppRelease release;
    std::string error;
    ASSERT_EQ(ParseLatestRelease(
                  ReleaseJson("v0.5.7", expected, good_url, 1024, bad_digest),
                  Version(0, 5, 6), "x64", false, &release, &error),
              UpdateParseOutcome::kUpdate);
    EXPECT_FALSE(release.has_asset) << bad_digest;
  }

  {
    AppRelease release;
    std::string error;
    ASSERT_EQ(ParseLatestRelease(
                  ReleaseJson("v0.5.7", expected, good_url, 0, good_digest),
                  Version(0, 5, 6), "x64", false, &release, &error),
              UpdateParseOutcome::kUpdate);
    EXPECT_FALSE(release.has_asset);
  }
  {
    AppRelease release;
    std::string error;
    ASSERT_EQ(ParseLatestRelease(
                  ReleaseJson("v0.5.7", expected, good_url,
                              2LL * 1024 * 1024 * 1024 + 1, good_digest),
                  Version(0, 5, 6), "x64", false, &release, &error),
              UpdateParseOutcome::kUpdate);
    EXPECT_FALSE(release.has_asset);
  }
}

TEST(UpdateCheckTest, InvalidJsonAndMissingFieldsAreErrors) {
  AppRelease release;
  std::string error;
  EXPECT_EQ(ParseLatestRelease("not json", Version(0, 5, 6), "x64", false,
                               &release, &error),
            UpdateParseOutcome::kInvalid);
  EXPECT_EQ(ParseLatestRelease("{\"tag_name\":\"v0.5.7\"}", Version(0, 5, 6),
                               "x64", false, &release, &error),
            UpdateParseOutcome::kInvalid);
  EXPECT_EQ(ParseLatestRelease(
                "{\"draft\":false,\"prerelease\":false,\"tag_name\":\"latest\","
                "\"assets\":[]}",
                Version(0, 5, 6), "x64", false, &release, &error),
            UpdateParseOutcome::kInvalid);
  EXPECT_EQ(ParseLatestRelease(
                "{\"draft\":false,\"prerelease\":false,\"tag_name\":\"v0.5.7\"}",
                Version(0, 5, 6), "x64", false, &release, &error),
            UpdateParseOutcome::kInvalid);
}

TEST(UpdateCheckTest, SkippedVersionMatchesIgnoringBuildZero) {
  EXPECT_TRUE(IsSkippedUpdate("0.5.7", Version(0, 5, 7, 0)));
  EXPECT_TRUE(IsSkippedUpdate("0.5.7.0", Version(0, 5, 7)));
  EXPECT_FALSE(IsSkippedUpdate("0.5.6", Version(0, 5, 7)));
  EXPECT_FALSE(IsSkippedUpdate("", Version(0, 5, 7)));
  EXPECT_FALSE(IsSkippedUpdate("not-a-version", Version(0, 5, 7)));
}

TEST(UpdateCheckTest, EscapesTagForReleasePage) {
  EXPECT_EQ(EscapeUrlComponent("v0.5.7"), "v0.5.7");
  EXPECT_EQ(EscapeUrlComponent("v0.5.7 beta/1"), "v0.5.7%20beta%2F1");
}

}  // namespace
}  // namespace grancypher
