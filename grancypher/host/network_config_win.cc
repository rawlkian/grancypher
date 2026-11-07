// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/network_config_win.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

namespace grancypher {
namespace {

std::string ToUtf8(const wchar_t* text) {
  if (text == nullptr || *text == L'\0') {
    return {};
  }
  const int size =
      WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  if (size <= 1) {
    return {};
  }
  std::string out(static_cast<std::size_t>(size), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), size, nullptr, nullptr);
  out.resize(static_cast<std::size_t>(size - 1));
  return out;
}

// IPv6 的链路本地地址不带 scope 就不完整，PowerShell 也会写成 fe80::1%12。
std::string FormatServerAddress(const IP_ADAPTER_DNS_SERVER_ADDRESS* server) {
  if (server == nullptr || server->Address.lpSockaddr == nullptr) {
    return {};
  }
  const sockaddr* address = server->Address.lpSockaddr;
  char buffer[INET6_ADDRSTRLEN] = {};
  if (address->sa_family == AF_INET) {
    const auto* v4 = reinterpret_cast<const sockaddr_in*>(address);
    if (InetNtopA(AF_INET, &v4->sin_addr, buffer, sizeof(buffer)) == nullptr) {
      return {};
    }
    return buffer;
  }
  if (address->sa_family == AF_INET6) {
    const auto* v6 = reinterpret_cast<const sockaddr_in6*>(address);
    if (InetNtopA(AF_INET6, &v6->sin6_addr, buffer, sizeof(buffer)) == nullptr) {
      return {};
    }
    std::string text = buffer;
    if (v6->sin6_scope_id != 0) {
      text += "%" + std::to_string(v6->sin6_scope_id);
    }
    return text;
  }
  return {};
}

std::string Join(const std::vector<std::string>& parts, const char* separator) {
  std::string out;
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (i != 0) {
      out += separator;
    }
    out += parts[i];
  }
  return out;
}

}  // namespace

std::vector<EnvironmentCheck> CollectNetworkConfigurationChecks() {
  ULONG size = 16 * 1024;
  std::vector<BYTE> buffer(size);
  ULONG result = ERROR_BUFFER_OVERFLOW;
  for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW;
       ++attempt) {
    result = GetAdaptersAddresses(
        AF_UNSPEC,
        GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
            GAA_FLAG_SKIP_FRIENDLY_NAME,
        nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data()), &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
      buffer.resize(size);
    }
  }

  if (result != NO_ERROR) {
    return {EnvironmentCheck{
        "网络", "网卡/DNS 配置", "WARN",
        "GetAdaptersAddresses 失败（错误码 " + std::to_string(result) +
            "），无法枚举网卡与 DNS 服务器。",
        "报告其余部分不受影响；可检查 IP Helper 服务（iphlpsvc）是否被禁用。"}};
  }

  std::vector<std::string> adapters;
  std::vector<std::string> dns_servers;
  for (IP_ADAPTER_ADDRESSES* adapter =
           reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buffer.data());
       adapter != nullptr; adapter = adapter->Next) {
    if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK ||
        adapter->IfType == IF_TYPE_TUNNEL) {
      // Get-NetAdapter 默认不列回环与 Teredo/ISATAP 这类隐藏隧道伪网卡。
      continue;
    }
    const std::string description = ToUtf8(adapter->Description);
    if (description.empty()) {
      continue;
    }
    if (adapter->OperStatus == IfOperStatusUp) {
      adapters.push_back(description + " / " +
                         FormatLinkSpeed(adapter->TransmitLinkSpeed));
    }
    // Get-DnsClientServerAddress 不按状态过滤：断开的有线网卡也可能配着 DNS。
    for (IP_ADAPTER_DNS_SERVER_ADDRESS* server = adapter->FirstDnsServerAddress;
         server != nullptr; server = server->Next) {
      const std::string address = FormatServerAddress(server);
      if (address.empty() ||
          std::find(dns_servers.begin(), dns_servers.end(), address) !=
              dns_servers.end()) {
        continue;
      }
      dns_servers.push_back(address);
    }
  }

  return {
      EnvironmentCheck{"网络", "活动网卡", "INFO",
                       adapters.empty() ? "没有处于 Up 状态的网卡"
                                        : Join(adapters, "; "),
                       ""},
      EnvironmentCheck{"网络", "DNS 服务器", "INFO",
                       dns_servers.empty() ? "没有读取到 DNS 服务器"
                                           : Join(dns_servers, ", "),
                       ""},
  };
}

}  // namespace grancypher
