// Copyright 2026 Grancypher. All rights reserved.

#include "url_check.h"

#include <cstddef>
#include <utility>

namespace grancypher {
namespace {

char LowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

}  // namespace

bool ParseSchemeAndHost(const std::string& value,
                        std::string* scheme,
                        std::string* host) {
  // 空白与控制字符一律拒（.NET Uri 同样不接受）。
  for (char c : value) {
    if (c == ' ' || static_cast<unsigned char>(c) < 0x20) {
      return false;
    }
  }
  const size_t scheme_end = value.find("://");
  if (scheme_end == std::string::npos || scheme_end == 0) {
    return false;
  }
  const std::string raw_scheme = value.substr(0, scheme_end);
  const char first = raw_scheme[0];
  if (!((first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z'))) {
    return false;
  }
  for (char c : raw_scheme) {
    const bool allowed = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                         (c >= '0' && c <= '9') || c == '+' || c == '-' ||
                         c == '.';
    if (!allowed) {
      return false;
    }
  }

  std::string authority = value.substr(scheme_end + 3);
  const size_t authority_end = authority.find_first_of("/?#");
  if (authority_end != std::string::npos) {
    authority = authority.substr(0, authority_end);
  }
  // userinfo@host:port
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) {
    authority = authority.substr(at + 1);
  }
  if (authority.empty()) {
    return false;
  }
  std::string parsed_host = authority;
  if (parsed_host[0] == '[') {
    // IPv6 字面量：[::1]:1080
    const size_t close = parsed_host.find(']');
    if (close == std::string::npos) {
      return false;
    }
    parsed_host = parsed_host.substr(1, close - 1);
  } else {
    const size_t colon = parsed_host.rfind(':');
    if (colon != std::string::npos) {
      parsed_host = parsed_host.substr(0, colon);
    }
  }
  if (parsed_host.empty()) {
    return false;
  }
  std::string lowered;
  lowered.reserve(raw_scheme.size());
  for (char c : raw_scheme) {
    lowered += LowerAscii(c);
  }
  if (scheme) {
    *scheme = std::move(lowered);
  }
  if (host) {
    *host = std::move(parsed_host);
  }
  return true;
}

bool IsValidProxyServer(const std::string& value) {
  std::string scheme;
  if (!ParseSchemeAndHost(value, &scheme, nullptr)) {
    return false;
  }
  return scheme == "http" || scheme == "https" || scheme == "socks4" ||
         scheme == "socks5";
}

bool IsValidPacUrl(const std::string& value) {
  std::string scheme;
  if (!ParseSchemeAndHost(value, &scheme, nullptr)) {
    return false;
  }
  return scheme == "http" || scheme == "https";
}

std::string SecureMobageNavigationUrl(const std::string& value) {
  constexpr char origin[] = "http://www.mbga.jp/";
  if (value.size() < sizeof(origin) - 1) return {};
  for (size_t i = 0; i < sizeof(origin) - 1; ++i) {
    if (LowerAscii(value[i]) != origin[i]) return {};
  }
  return "https" + value.substr(4);
}

bool IsHttpUrl(const std::string& value) {
  std::string scheme;
  if (!ParseSchemeAndHost(value, &scheme, nullptr)) {
    return false;
  }
  return scheme == "http" || scheme == "https";
}

}  // namespace grancypher
