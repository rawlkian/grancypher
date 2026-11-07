// Copyright 2026 Grancypher. All rights reserved.
//
// 环境报告里的「活动网卡」「DNS 服务器」两项。
//
// 旧版脚本用 Get-NetAdapter（Status -eq 'Up'）和 Get-DnsClientServerAddress
// 取这两项，输出形如 "Intel(R) Wi-Fi 6 AX201 160MHz / 1 Gbps" 与
// "192.168.1.1, fe80::1%12"。新版用 GetAdaptersAddresses 直接问 IP Helper，
// 不启动 PowerShell，也不需要管理员权限。
//
// FormatLinkSpeed 做成 inline，是为了让树外单测只依赖这个头文件，不必链接
// iphlpapi 或引入 Windows 头。

#ifndef GRANCYPHER_HOST_NETWORK_CONFIG_WIN_H_
#define GRANCYPHER_HOST_NETWORK_CONFIG_WIN_H_

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

#include "grancypher/core/environment_report.h"

namespace grancypher {

// 与 Get-NetAdapter 的 LinkSpeed 同形：1 Gbps / 2.5 Gbps / 100 Mbps。
// 0 表示系统没有报告速率。
inline std::string FormatLinkSpeed(std::uint64_t bits_per_second) {
  constexpr std::uint64_t kGbps = 1000ull * 1000ull * 1000ull;
  constexpr std::uint64_t kMbps = 1000ull * 1000ull;
  constexpr std::uint64_t kKbps = 1000ull;
  if (bits_per_second == 0) {
    return "未知";
  }
  const auto number = [](double value) {
    char buffer[32] = {};
    std::snprintf(buffer, sizeof(buffer), "%.3f", value);
    std::string text = buffer;
    while (!text.empty() && text.back() == '0') {
      text.pop_back();
    }
    if (!text.empty() && text.back() == '.') {
      text.pop_back();
    }
    return text;
  };
  if (bits_per_second >= kGbps) {
    return number(static_cast<double>(bits_per_second) / kGbps) + " Gbps";
  }
  if (bits_per_second >= kMbps) {
    return number(static_cast<double>(bits_per_second) / kMbps) + " Mbps";
  }
  if (bits_per_second >= kKbps) {
    return number(static_cast<double>(bits_per_second) / kKbps) + " Kbps";
  }
  return std::to_string(bits_per_second) + " bps";
}

// 只读快照，按旧版脚本的顺序产出「活动网卡」「DNS 服务器」两条 INFO。
// 枚举失败时返回一条 WARN，把错误码写进详情，不抛异常。
std::vector<EnvironmentCheck> CollectNetworkConfigurationChecks();

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_NETWORK_CONFIG_WIN_H_
