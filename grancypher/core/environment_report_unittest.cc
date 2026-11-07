// Copyright 2026 Grancypher. All rights reserved.
//
// environment_report 单测：检查项、退出码、摘要与两种输出格式。
// 目的不是复刻旧版 PowerShell 的每一条 .NET 检查，而是保证新版的
// 快照「不漏关键项、不把未知当通过、不泄露凭据」。

#include "grancypher/core/environment_report.h"

#include <string>

#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

EnvironmentReportInput HealthyInput() {
  EnvironmentReportInput input;
  input.app_version = "0.5.6";
  input.os_caption = "Windows 11 Pro";
  input.os_version = "10.0.22631";
  input.os_build = 22631;
  input.os_arch = "AMD64";
  input.process_bits = 64;
  input.qt_version = "6.8.3";
  input.cef_version = "156.0.10";
  input.profile_name = "Default";
  input.profile_directory = "C:/Users/test/AppData/Local/Grancypher/Profiles/Default";
  input.data_directory = "C:/Users/test/AppData/Local/Grancypher";
  input.log_path = "D:/Apps/Grancypher/grancypher_host.log";
  input.disk_free_bytes = 10ull << 30;
  input.disk_total_bytes = 100ull << 30;
  input.proxy_mode = "System";
  input.proxy_configured = false;
  input.user_agent_mode = "默认";
  input.user_agent_overridden = false;
  input.graphics_backend = "默认（内核自选）";
  input.extension_count = 2;
  return input;
}

const EnvironmentCheck* FindCheck(const EnvironmentReport& report,
                                  const std::string& category,
                                  const std::string& name) {
  for (const EnvironmentCheck& check : report.checks) {
    if (check.category == category && check.name == name) {
      return &check;
    }
  }
  return nullptr;
}

TEST(EnvironmentReportTest, HealthyInputPasses) {
  const EnvironmentReport report =
      BuildEnvironmentReport(HealthyInput(), "2026-10-30T12:00:00+08:00");

  EXPECT_EQ(report.fail_count, 0);
  EXPECT_EQ(report.warn_count, 0);
  EXPECT_EQ(report.exit_code, 0);
  EXPECT_NE(report.summary.find("0 项不满足"), std::string::npos);
  EXPECT_NE(report.summary.find("退出码 0"), std::string::npos);

  const EnvironmentCheck* app = FindCheck(report, "程序", "Grancypher");
  ASSERT_NE(app, nullptr);
  EXPECT_EQ(app->status, "PASS");
  EXPECT_NE(app->detail.find("0.5.6"), std::string::npos);

  const EnvironmentCheck* system = FindCheck(report, "系统", "Windows 版本");
  ASSERT_NE(system, nullptr);
  EXPECT_EQ(system->status, "PASS");
  EXPECT_NE(system->detail.find("22631"), std::string::npos);

  const EnvironmentCheck* disk = FindCheck(report, "配置", "磁盘剩余");
  ASSERT_NE(disk, nullptr);
  EXPECT_EQ(disk->status, "PASS");
  EXPECT_NE(disk->detail.find("10.0 GiB"), std::string::npos);

  const EnvironmentCheck* proxy = FindCheck(report, "网络", "代理");
  ASSERT_NE(proxy, nullptr);
  EXPECT_EQ(proxy->status, "INFO");
  EXPECT_EQ(proxy->detail.find("密码"), std::string::npos);
}

TEST(EnvironmentReportTest, ProblemsFailAndWarn) {
  EnvironmentReportInput input = HealthyInput();
  input.app_version.clear();
  input.os_build = 10240;
  input.process_bits = 32;
  input.disk_free_bytes = 100ull << 20;
  input.profile_name.clear();
  input.profile_directory.clear();

  const EnvironmentReport report =
      BuildEnvironmentReport(input, "2026-10-30T12:00:00+08:00");

  EXPECT_EQ(report.fail_count, 1);
  EXPECT_TRUE(report.warn_count > 0);
  EXPECT_EQ(report.exit_code, 1);
  EXPECT_NE(report.summary.find("1 项不满足"), std::string::npos);

  const EnvironmentCheck* system = FindCheck(report, "系统", "Windows 版本");
  ASSERT_NE(system, nullptr);
  EXPECT_EQ(system->status, "FAIL");
  EXPECT_NE(system->advice.find("17763"), std::string::npos);

  const EnvironmentCheck* disk = FindCheck(report, "配置", "磁盘剩余");
  ASSERT_NE(disk, nullptr);
  EXPECT_EQ(disk->status, "WARN");

  const EnvironmentCheck* app = FindCheck(report, "程序", "Grancypher");
  ASSERT_NE(app, nullptr);
  EXPECT_EQ(app->status, "WARN");
}

TEST(EnvironmentReportTest, UnknownDiskIsInfoNotWarning) {
  EnvironmentReportInput input = HealthyInput();
  input.disk_free_bytes = 0;
  input.disk_total_bytes = 0;

  const EnvironmentReport report =
      BuildEnvironmentReport(input, "2026-10-30T12:00:00+08:00");
  const EnvironmentCheck* disk = FindCheck(report, "配置", "磁盘剩余");
  ASSERT_NE(disk, nullptr);
  EXPECT_EQ(disk->status, "INFO");
  EXPECT_EQ(report.exit_code, 0);
}

TEST(EnvironmentReportTest, TextFormatLooksLikeLegacyReport) {
  const EnvironmentReport report =
      BuildEnvironmentReport(HealthyInput(), "2026-10-30T12:00:00+08:00");
  const std::string text = EnvironmentReportText(report);

  EXPECT_EQ(text.rfind("Grancypher 运行环境检查\n", 0), 0u);
  EXPECT_NE(text.find("时间：2026-10-30T12:00:00+08:00"), std::string::npos);
  EXPECT_NE(text.find("[PASS] 程序 / Grancypher: 版本 0.5.6"), std::string::npos);
  EXPECT_NE(text.find("  说明/建议：本报告不读取代理用户名或密码。"),
            std::string::npos);
  // 中文必须是原样 UTF-8，不是转义或乱码。
  EXPECT_NE(text.find("程序 / Grancypher"), std::string::npos);
}

TEST(EnvironmentReportTest, JsonEscapesButKeepsUtf8) {
  EnvironmentReport report;
  report.generated_at = "2026-10-30T12:00:00+08:00";
  report.summary = "ok";
  EnvironmentCheck check;
  check.category = "配置";
  check.name = "路径";
  check.status = "INFO";
  check.detail = "C:\\path\\\"quoted\"\nline\u0001";
  check.advice = "中文建议";
  report.checks.push_back(check);

  const std::string json = EnvironmentReportJson(report);
  EXPECT_NE(json.find("\"Category\": \"配置\""), std::string::npos);
  EXPECT_NE(json.find("C:\\\\path\\\\\\\"quoted\\\"\\nline\\u0001"),
            std::string::npos);
  EXPECT_NE(json.find("\"Advice\": \"中文建议\""), std::string::npos);
  EXPECT_NE(json.find("\"ExitCode\": 0"), std::string::npos);
}

TEST(EnvironmentReportTest, NetworkFailuresAffectSummaryAndBothFormats) {
  auto report = BuildEnvironmentReport(HealthyInput(), "fixed", {
      {"网络", "fixture DNS", "PASS", "127.0.0.1", ""},
      {"网络", "fixture HTTPS", "WARN", "HTTP 503", "检查服务状态"}});
  EXPECT_EQ(1, report.warn_count);
  EXPECT_EQ(2, report.exit_code);
  EXPECT_NE(std::string::npos, EnvironmentReportText(report).find("HTTP 503"));
  EXPECT_NE(std::string::npos, EnvironmentReportJson(report).find("fixture HTTPS"));
}

}  // namespace
}  // namespace grancypher
