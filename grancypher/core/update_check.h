// Copyright 2026 Grancypher. All rights reserved.
//
// 启动检查更新（K1）的纯逻辑：解析 GitHub Release JSON、比版本、挑资产。
// 对应旧版 `Services/UpdateService.cs` 的 `ParseRelease`。
//
// 这里只做「该不该提示」和「哪个包属于我」，不发请求、不下载、不安装。
// 发请求在 `host/update_service.*`（QtNetwork），下载与安装是 K2，另行处理。

#ifndef GRANCYPHER_CORE_UPDATE_CHECK_H_
#define GRANCYPHER_CORE_UPDATE_CHECK_H_

#include <optional>
#include <string>

namespace grancypher {

// 当前程序版本，用于关于、环境报告和更新检查。
inline constexpr char kAppVersion[] = "1.0.20";

// 更新仓库。和旧版同一个 Release 仓库。
inline constexpr char kReleaseRepository[] = "rawlkian/grancypher-release";

struct AppVersion {
  int major = 0;
  int minor = 0;
  int build = 0;
  int revision = 0;
};

// 接受 "1"、"1.2"、"1.2.3"、"1.2.3.4"。前导 v/V 由调用方去掉。
bool ParseAppVersion(const std::string& text, AppVersion* out);

// 负数比较：a<b 返回 -1，相等 0，a>b 返回 1。
int CompareAppVersion(const AppVersion& left, const AppVersion& right);

// "1.2.3" 这样写出来（丢掉恒为 0 的 Revision）。
std::string FormatAppVersion(const AppVersion& version);

struct UpdateAsset {
  std::string name;
  std::string url;
  std::string sha256;
  long long size = 0;
  bool installer = false;
  // true 表示这是只含程序本体的增量包（不含 CEF），解压覆盖即可。
  bool app_only = false;
};

struct AppRelease {
  AppVersion version;
  // 原始 tag（保留 v 前缀），用来拼发布页地址和日志。
  std::string tag;
  std::string page_url;
  std::string notes;
  // 没有匹配当前架构 / 安装形态的包时为 false，此时只提示「查看发布说明」。
  bool has_asset = false;
  UpdateAsset asset;
};

enum class UpdateParseOutcome {
  // draft / prerelease / 版本不比当前新。
  kNoUpdate,
  // 解析成功且确实是新版本。
  kUpdate,
  // 数据不合法（缺字段、版本号格式错、金额越界等）。
  kInvalid,
};

// 从 libcef.dll 的 ProductVersion 里取运行时 key：
// "156.0.14+g4fa4ab5+chromium-156.0.8078.48" -> "156.0.8078.48"。
// 取不到合法的三段以上版本号时返回空串（调用方随后只找全量包）。
std::string CefRuntimeKeyFromVersion(const std::string& product_version);

// |architecture| 取 "x64" / "arm64"；|installer_installed| 为真时找 Setup，
// 否则找 Portable。
//
// |cef_runtime_key| 非空时优先选
// `Grancypher-App-<tag>-cef<key>-win-<arch>.zip`；没有或字段不合法就回退到
// 全量包。App 包永远按便携包处理（installer=false），即使当前是安装版。
UpdateParseOutcome ParseLatestRelease(const std::string& json,
                                      const AppVersion& current,
                                      const std::string& architecture,
                                      bool installer_installed,
                                      const std::string& cef_runtime_key,
                                      AppRelease* release,
                                      std::string* error);

// 老调用方不关心 App 包。
inline UpdateParseOutcome ParseLatestRelease(const std::string& json,
                                             const AppVersion& current,
                                             const std::string& architecture,
                                             bool installer_installed,
                                             AppRelease* release,
                                             std::string* error) {
  return ParseLatestRelease(json, current, architecture, installer_installed,
                            std::string(), release, error);
}

// 用户点过「跳过此版本」就不再提示同一个版本。|skipped| 是 settings 里
// 存的字符串，可能为空或格式不对（格式不对视为没跳过）。
bool IsSkippedUpdate(const std::string& skipped, const AppVersion& release);

// 简单百分号编码，只保留 RFC 3986 unreserved。用于发布页 URL 里的 tag。
std::string EscapeUrlComponent(const std::string& value);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_UPDATE_CHECK_H_
