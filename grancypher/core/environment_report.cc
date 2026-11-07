// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/environment_report.h"
#include "grancypher/core/localization.h"

#include <cstdio>
#include <cstdint>
#include <string>

namespace grancypher {
namespace {

constexpr char kLimitations[] =
    "安装记录不等于程序实际启动成功；本报告不读取账户密码、Cookies、"
    "书签内容或代理凭据，也不修改任何设置。磁盘与系统信息是本次检测的快照。";

// 与资源管理器一致，按 1024 进位。
std::string FormatBytes(std::uint64_t bytes) {
  constexpr double kKiB = 1024.0;
  constexpr double kMiB = kKiB * 1024.0;
  constexpr double kGiB = kMiB * 1024.0;
  char buffer[64] = {};
  if (bytes >= static_cast<std::uint64_t>(kGiB)) {
    std::snprintf(buffer, sizeof(buffer), "%.1f GiB",
                  static_cast<double>(bytes) / kGiB);
  } else if (bytes >= static_cast<std::uint64_t>(kMiB)) {
    std::snprintf(buffer, sizeof(buffer), "%.1f MiB",
                  static_cast<double>(bytes) / kMiB);
  } else if (bytes >= static_cast<std::uint64_t>(kKiB)) {
    std::snprintf(buffer, sizeof(buffer), "%.1f KiB",
                  static_cast<double>(bytes) / kKiB);
  } else {
    std::snprintf(buffer, sizeof(buffer), "%llu B",
                  static_cast<unsigned long long>(bytes));
  }
  return buffer;
}

std::string OrUnknown(const std::string& value) {
  return value.empty() ? "未知" : value;
}

void Add(std::vector<EnvironmentCheck>* checks,
         std::string category,
         std::string name,
         std::string status,
         std::string detail,
         std::string advice = {}) {
  checks->push_back(EnvironmentCheck{std::move(category), std::move(name),
                                     std::move(status), std::move(detail),
                                     std::move(advice)});
}

std::string EscapeJson(const std::string& value) {
  std::string out;
  out.reserve(value.size() + 8);
  for (const unsigned char ch : value) {
    switch (ch) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\b':
        out += "\\b";
        break;
      case '\f':
        out += "\\f";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        if (ch < 0x20) {
          char buffer[8] = {};
          std::snprintf(buffer, sizeof(buffer), "\\u%04x", ch);
          out += buffer;
        } else {
          // UTF-8 字节原样透传，JSON 允许非 ASCII 字符。
          out.push_back(static_cast<char>(ch));
        }
        break;
    }
  }
  return out;
}

}  // namespace

EnvironmentReport BuildEnvironmentReport(const EnvironmentReportInput& input,
                                         const std::string& generated_at,
                                         const std::vector<EnvironmentCheck>& network_checks) {
  EnvironmentReport report;
  report.generated_at = generated_at;

  // ---- 程序 ----
  Add(&report.checks, "程序", "Grancypher",
      input.app_version.empty() ? "WARN" : "PASS",
      "版本 " + OrUnknown(input.app_version) + "；" +
          (input.process_bits > 0
               ? std::to_string(input.process_bits) + " 位进程"
               : std::string("进程位数未知")),
      input.app_version.empty() ? "无法读取程序版本，请确认发行包完整。" : "");
  Add(&report.checks, "程序", "Qt",
      input.qt_version.empty() ? "WARN" : "INFO",
      "Qt " + OrUnknown(input.qt_version));
  Add(&report.checks, "程序", "Chromium（CEF）",
      input.cef_version.empty() ? "WARN" : "INFO",
      "CEF " + OrUnknown(input.cef_version));

  // ---- 系统 ----
  {
    std::string detail = OrUnknown(input.os_caption);
    if (!input.os_version.empty()) {
      detail += "；" + input.os_version;
    }
    if (input.os_build > 0) {
      detail += "；build " + std::to_string(input.os_build);
    }
    detail += "；" + OrUnknown(input.os_arch);
    std::string status = "PASS";
    std::string advice;
    if (input.os_build <= 0) {
      status = "WARN";
      advice = "无法读取 Windows build，可能影响兼容性判断。";
    } else if (input.os_build < 17763) {
      status = "FAIL";
      advice = "最低要求 Windows 10 1809 / build 17763。";
    }
    Add(&report.checks, "系统", "Windows 版本", status, detail, advice);
  }
  {
    const bool is_64 = input.process_bits == 64;
    Add(&report.checks, "系统", "架构兼容性", is_64 ? "PASS" : "WARN",
        is_64 ? "64 位进程" : "当前进程不是 64 位",
        is_64 ? "" : "新版只发布 x64 / arm64 构建，32 位进程不受支持。");
  }

  // ---- 配置与路径 ----
  Add(&report.checks, "配置", "当前配置", input.profile_name.empty() ? "WARN"
                                                                    : "INFO",
      OrUnknown(input.profile_name),
      input.profile_name.empty() ? "没有解析到启动配置名。" : "");
  Add(&report.checks, "配置", "配置目录", input.profile_directory.empty()
                                            ? "WARN"
                                            : "INFO",
      OrUnknown(input.profile_directory));
  Add(&report.checks, "配置", "数据根目录", input.data_directory.empty()
                                              ? "WARN"
                                              : "INFO",
      OrUnknown(input.data_directory));
  Add(&report.checks, "配置", "日志文件", input.log_path.empty() ? "WARN"
                                                                : "INFO",
      OrUnknown(input.log_path));

  {
    std::string detail;
    std::string status = "INFO";
    std::string advice;
    if (input.disk_free_bytes == 0) {
      detail = "磁盘剩余空间未知";
    } else {
      detail = "可用 " + FormatBytes(input.disk_free_bytes);
      if (input.disk_total_bytes > 0) {
        detail += " / 总计 " + FormatBytes(input.disk_total_bytes);
      }
      if (input.disk_free_bytes < (512ull << 20)) {
        status = "WARN";
        advice = "剩余空间不足 512 MiB，缓存与更新解压可能失败。";
      } else {
        status = "PASS";
      }
    }
    Add(&report.checks, "配置", "磁盘剩余", status, detail, advice);
  }

  // ---- 网络 ----
  {
    std::string detail = "模式 " + OrUnknown(input.proxy_mode);
    detail += input.proxy_configured ? "；已配置代理地址" : "；未配置代理地址";
    Add(&report.checks, "网络", "代理", "INFO", detail,
        "本报告不读取代理用户名或密码。");
  }
  Add(&report.checks, "网络", "User-Agent", "INFO",
      "模式 " + OrUnknown(input.user_agent_mode) +
          (input.user_agent_overridden ? "（已覆盖）" : ""));

  // ---- 图形 ----
  Add(&report.checks, "图形", "后端", "INFO",
      OrUnknown(input.graphics_backend));

  // ---- 扩展与脚本 ----
  Add(&report.checks, "扩展", "已加载目录", "INFO",
      std::to_string(input.extension_count) + " 个");

  report.checks.insert(report.checks.end(), network_checks.begin(), network_checks.end());
  report.fail_count = 0;
  report.warn_count = 0;
  for (const EnvironmentCheck& check : report.checks) {
    if (check.status == "FAIL") {
      ++report.fail_count;
    } else if (check.status == "WARN") {
      ++report.warn_count;
    }
  }
  report.exit_code = report.fail_count > 0 ? 1 : (report.warn_count > 0 ? 2 : 0);

  report.summary = "检查结束：" + std::to_string(report.fail_count) +
                   " 项不满足，" + std::to_string(report.warn_count) +
                   " 项需关注。退出码 " + std::to_string(report.exit_code) +
                   "（0=检查通过；1=依赖/系统不满足；2=需关注或无法确认）。";
  return report;
}

std::string EnvironmentReportText(const EnvironmentReport& report, AppLanguage language) {
  std::string out = Localize("Grancypher 运行环境检查\n", language);
  out += Localize("时间：", language) + report.generated_at + "\n";
  out += report.summary + "\n";
  out += Localize(kLimitations, language);
  out += "\n\n";
  for (const EnvironmentCheck& check : report.checks) {
    out += "[" + check.status + "] " + check.category + " / " + check.name +
           ": " + check.detail + "\n";
    if (!check.advice.empty()) {
      out += Localize("  说明/建议：", language) + check.advice + "\n";
    }
  }
  return out;
}

std::string EnvironmentReportJson(const EnvironmentReport& report, AppLanguage language) {
  std::string out = "{\n";
  out += "  \"GeneratedAt\": \"" + EscapeJson(report.generated_at) + "\",\n";
  out += "  \"Summary\": \"" + EscapeJson(report.summary) + "\",\n";
  out += "  \"ExitCode\": " + std::to_string(report.exit_code) + ",\n";
  out += "  \"FailCount\": " + std::to_string(report.fail_count) + ",\n";
  out += "  \"WarnCount\": " + std::to_string(report.warn_count) + ",\n";
  out += "  \"Limitations\": \"" + EscapeJson(Localize(kLimitations, language)) + "\",\n";
  out += "  \"Checks\": [\n";
  for (size_t i = 0; i < report.checks.size(); ++i) {
    const EnvironmentCheck& check = report.checks[i];
    out += "    {\"Category\": \"" + EscapeJson(check.category) +
           "\", \"Name\": \"" + EscapeJson(check.name) + "\", \"Status\": \"" +
           EscapeJson(check.status) + "\", \"Detail\": \"" +
           EscapeJson(check.detail) + "\", \"Advice\": \"" +
           EscapeJson(check.advice) + "\"}";
    if (i + 1 < report.checks.size()) {
      out += ",";
    }
    out += "\n";
  }
  out += "  ]\n}\n";
  return out;
}

}  // namespace grancypher
