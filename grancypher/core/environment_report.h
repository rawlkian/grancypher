// Copyright 2026 Grancypher. All rights reserved.
//
// 环境检查报告（L3）。
//
// 旧版是发行包里的一对脚本：Check-Grancypher.cmd + Test-GrancypherEnvironment.ps1。
// 那套脚本检查的是 .NET / Windows App SDK / WebView2 —— 新版换成了 Qt 6 +
// 预编译 Chromium，这三样都不再是依赖，所以不能照抄检查项，只能照抄**用途**：
// 把「程序、系统、依赖、路径、配置」的当前状态收集成一份可以贴进 issue 的
// 快照（txt + json）。
//
// 这个模块只负责**纯逻辑**：给定一组已经采集好的值，产出检查项、摘要、
// 退出码与两种文本格式。读注册表、磁盘、Qt/CEF 版本由宿主完成，保证单测
// 不依赖 Windows 或 Qt。
//
// 不采集的内容（有意为之）：
//   * 代理用户名/密码、Cookies、登录态、书签内容、设置文件全文
//   * 任何需要管理员权限才能读的东西
// 报告里只出现「有没有配置」，不出现「配置了什么凭据」。

#ifndef GRANCYPHER_CORE_ENVIRONMENT_REPORT_H_
#define GRANCYPHER_CORE_ENVIRONMENT_REPORT_H_

#include <cstdint>
#include <string>
#include <vector>
#include "grancypher/core/app_settings.h"

namespace grancypher {

// 宿主采集到的原始值。缺失的字段留空 / 置 0，报告会写「未知」而不是报错。
struct EnvironmentReportInput {
  std::string app_version;
  std::string os_caption;
  std::string os_version;
  int os_build = 0;
  std::string os_arch;
  int process_bits = 0;
  std::string qt_version;
  std::string cef_version;

  std::string profile_name;
  std::string profile_directory;
  std::string data_directory;
  std::string log_path;
  std::uint64_t disk_free_bytes = 0;
  std::uint64_t disk_total_bytes = 0;

  // 已经是给人看的名字（System / Manual / Pac），不在这里做枚举转换。
  std::string proxy_mode;
  bool proxy_configured = false;
  std::string user_agent_mode;
  bool user_agent_overridden = false;
  std::string graphics_backend;

  int extension_count = 0;
};

struct EnvironmentCheck {
  std::string category;
  std::string name;
  // PASS / WARN / FAIL / INFO，与旧版脚本的四种标记一致。
  std::string status;
  std::string detail;
  std::string advice;
};

struct EnvironmentReport {
  std::string generated_at;
  std::string summary;
  int fail_count = 0;
  int warn_count = 0;
  // 0 = 通过；1 = 有 FAIL；2 = 只有 WARN 或无法确认。
  int exit_code = 0;
  std::vector<EnvironmentCheck> checks;
};

// |generated_at| 由调用方传入 ISO 8601 字符串，便于单测固定时间。
EnvironmentReport BuildEnvironmentReport(const EnvironmentReportInput& input,
                                         const std::string& generated_at,
                                         const std::vector<EnvironmentCheck>& network_checks = {});

// 旧版脚本的文本报告格式：标题、时间、摘要、限制，然后逐条
// [STATUS] 分类 / 名称: 详情，有建议时缩进一行。
std::string EnvironmentReportText(const EnvironmentReport& report,
    AppLanguage language = AppLanguage::kSimplifiedChinese);

// 与文本报告同源的 JSON（字段名沿用旧版脚本的 PascalCase）。
std::string EnvironmentReportJson(const EnvironmentReport& report,
    AppLanguage language = AppLanguage::kSimplifiedChinese);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_ENVIRONMENT_REPORT_H_
