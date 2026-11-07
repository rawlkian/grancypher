// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/cache_policy.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <utility>
#include <vector>

namespace grancypher {
namespace {

constexpr const char* kStaticExtensions[] = {
    ".css", ".js",  ".mjs",  ".png",  ".jpg",  ".jpeg", ".gif",  ".webp",
    ".svg", ".woff", ".woff2", ".ttf", ".otf", ".mp3",  ".m4a",  ".aac",
    ".ogg", ".wav", ".mp4",  ".webm", ".json",
};

char LowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string LowerAscii(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (char c : text) {
    out.push_back(LowerAscii(c));
  }
  return out;
}

bool EqualsNoCase(const std::string& left, const std::string& right) {
  if (left.size() != right.size()) {
    return false;
  }
  for (size_t i = 0; i < left.size(); ++i) {
    if (LowerAscii(left[i]) != LowerAscii(right[i])) {
      return false;
    }
  }
  return true;
}

bool StartsWithNoCase(const std::string& text, const char* prefix) {
  const size_t length = std::char_traits<char>::length(prefix);
  return text.size() >= length &&
         EqualsNoCase(text.substr(0, length), std::string(prefix));
}

bool EndsWithNoCase(const std::string& text, const char* suffix) {
  const size_t length = std::char_traits<char>::length(suffix);
  return text.size() >= length &&
         EqualsNoCase(text.substr(text.size() - length), std::string(suffix));
}

bool IsAsciiDigit(char c) {
  return c >= '0' && c <= '9';
}

bool AllAsciiDigits(const std::string& text) {
  if (text.empty()) {
    return false;
  }
  for (char c : text) {
    if (!IsAsciiDigit(c)) {
      return false;
    }
  }
  return true;
}

// 逐位累加，超出 65535 立即返回，避免 std::atoi 的溢出未定义行为。
int ParsePortDigits(const std::string& text) {
  int port = 0;
  for (char c : text) {
    port = port * 10 + (c - '0');
    if (port > 65535) {
      return 65536;
    }
  }
  return port;
}

std::vector<std::string> SplitPathSegments(const std::string& path) {
  std::vector<std::string> segments;
  size_t begin = 0;
  while (begin <= path.size()) {
    const size_t end = path.find('/', begin);
    const std::string piece =
        path.substr(begin, end == std::string::npos ? std::string::npos
                                                    : end - begin);
    if (!piece.empty()) {
      segments.push_back(piece);
    }
    if (end == std::string::npos) {
      break;
    }
    begin = end + 1;
  }
  return segments;
}

bool IsStaticExtension(const std::string& extension) {
  for (const char* allowed : kStaticExtensions) {
    if (extension == allowed) {
      return true;
    }
  }
  return false;
}

bool IsGbfAssetHost(const std::string& host) {
  constexpr char kPrefix[] = "prd-game-a";
  constexpr char kNormalSuffix[] = "-granbluefantasy.akamaized.net";
  constexpr char kSteamSuffix[] =
      "-granbluefantasy-steam.akamaized.net";
  if (!StartsWithNoCase(host, kPrefix)) {
    return false;
  }
  const bool steam = EndsWithNoCase(host, kSteamSuffix);
  const char* suffix = steam ? kSteamSuffix : kNormalSuffix;
  if (!EndsWithNoCase(host, suffix)) {
    return false;
  }
  const size_t prefix_length = std::char_traits<char>::length(kPrefix);
  const size_t suffix_length = std::char_traits<char>::length(suffix);
  if (host.size() < prefix_length + suffix_length) {
    return false;
  }
  const std::string shard =
      host.substr(prefix_length, host.size() - prefix_length - suffix_length);
  // 旧版正则 prd-game-a[0-9]{0,2}：分片号可以缺席。
  return shard.empty() || (shard.size() <= 2 && AllAsciiDigits(shard));
}

// 旧版 HasSafeVersionQuery：空查询串合法但不算版本；整串 >=6 位数字算；
// 其余参数名只允许 v / ver / version / _，值不能为空。
bool HasSafeVersionQuery(const std::string& query, bool* has_version) {
  *has_version = false;
  if (query.empty()) {
    return true;
  }
  if (query.size() >= 6 && AllAsciiDigits(query)) {
    *has_version = true;
    return true;
  }
  size_t begin = 0;
  while (begin <= query.size()) {
    const size_t end = query.find('&', begin);
    const std::string item =
        query.substr(begin, end == std::string::npos ? std::string::npos
                                                     : end - begin);
    if (!item.empty()) {
      const size_t separator = item.find('=');
      if (separator == std::string::npos || separator == 0 ||
          separator + 1 == item.size()) {
        return false;
      }
      const std::string name = item.substr(0, separator);
      const bool version = EqualsNoCase(name, "v") ||
                           EqualsNoCase(name, "ver") ||
                           EqualsNoCase(name, "version") || name == "_";
      if (!version) {
        return false;
      }
      *has_version = true;
    }
    if (end == std::string::npos) {
      break;
    }
    begin = end + 1;
  }
  return true;
}

// Uri.UnescapeDataString 的最小等价实现：只处理 %HH，'+' 保持原样。
std::string PercentDecode(const std::string& text) {
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') {
          return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
          return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
          return c - 'A' + 10;
        }
        return -1;
      };
      const int high = hex(text[i + 1]);
      const int low = hex(text[i + 2]);
      if (high >= 0 && low >= 0) {
        out.push_back(static_cast<char>((high << 4) | low));
        i += 2;
        continue;
      }
    }
    out.push_back(text[i]);
  }
  return out;
}

bool PathHasVersionSegment(const std::vector<std::string>& segments) {
  for (size_t i = 1; i < segments.size(); ++i) {
    if (segments[i].size() >= 6 && AllAsciiDigits(segments[i])) {
      return true;
    }
  }
  return false;
}

}  // namespace

bool ParseCacheUrl(const std::string& url, CacheUrlParts* parts) {
  if (parts == nullptr) {
    return false;
  }
  CacheUrlParts parsed;
  for (char c : url) {
    if (c == ' ' || static_cast<unsigned char>(c) < 0x20 ||
        c == '\\' || static_cast<unsigned char>(c) == 0x7f) {
      return false;
    }
  }
  const size_t scheme_end = url.find("://");
  if (scheme_end == std::string::npos || scheme_end == 0) {
    return false;
  }
  const std::string raw_scheme = url.substr(0, scheme_end);
  const char first = raw_scheme[0];
  if (!std::isalpha(static_cast<unsigned char>(first))) {
    return false;
  }
  for (char c : raw_scheme) {
    const bool allowed =
        std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-' ||
        c == '.';
    if (!allowed) {
      return false;
    }
  }
  parsed.scheme = LowerAscii(raw_scheme);

  size_t cursor = scheme_end + 3;
  const size_t authority_end = url.find_first_of("/?#", cursor);
  const std::string authority =
      url.substr(cursor, authority_end == std::string::npos
                             ? std::string::npos
                             : authority_end - cursor);
  if (authority.empty()) {
    return false;
  }
  std::string host_port = authority;
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) {
    parsed.userinfo = authority.substr(0, at);
    host_port = authority.substr(at + 1);
  }
  if (host_port.empty()) {
    return false;
  }
  if (host_port[0] == '[') {
    const size_t close = host_port.find(']');
    if (close == std::string::npos) {
      return false;
    }
    parsed.host = LowerAscii(host_port.substr(1, close - 1));
    const std::string rest = host_port.substr(close + 1);
    if (!rest.empty()) {
      if (rest[0] != ':') {
        return false;
      }
      const std::string port_text = rest.substr(1);
      if (!AllAsciiDigits(port_text)) {
        return false;
      }
      parsed.port = ParsePortDigits(port_text);
    }
  } else {
    const size_t colon = host_port.rfind(':');
    std::string host = host_port;
    if (colon != std::string::npos) {
      host = host_port.substr(0, colon);
      const std::string port_text = host_port.substr(colon + 1);
      if (!AllAsciiDigits(port_text)) {
        return false;
      }
      parsed.port = ParsePortDigits(port_text);
    }
    if (host.empty()) {
      return false;
    }
    parsed.host = LowerAscii(host);
  }
  if (parsed.port < 0 || parsed.port > 65535) {
    return false;
  }
  parsed.default_port = parsed.port == 0 || parsed.port == 443;

  cursor = authority_end == std::string::npos ? url.size() : authority_end;
  const size_t fragment_start =
      cursor < url.size() && url[cursor] == '#'
          ? cursor
          : url.find('#', cursor);
  const size_t query_start =
      cursor < url.size() && url[cursor] == '?'
          ? cursor
          : url.find('?', cursor);
  size_t path_end = url.size();
  if (query_start != std::string::npos &&
      (fragment_start == std::string::npos || query_start < fragment_start)) {
    parsed.query = url.substr(query_start + 1,
                              (fragment_start == std::string::npos
                                   ? url.size()
                                   : fragment_start) -
                                  query_start - 1);
    path_end = query_start;
  } else if (fragment_start != std::string::npos) {
    path_end = fragment_start;
  }
  if (fragment_start != std::string::npos) {
    parsed.fragment = url.substr(fragment_start + 1);
  }
  if (cursor < path_end) {
    parsed.path = url.substr(cursor, path_end - cursor);
  }
  *parts = std::move(parsed);
  return true;
}

std::string CachePathExtension(const std::string& path) {
  const size_t slash = path.rfind('/');
  const size_t begin = slash == std::string::npos ? 0 : slash + 1;
  const size_t dot = path.rfind('.');
  if (dot == std::string::npos || dot < begin || dot + 1 >= path.size()) {
    return std::string();
  }
  return LowerAscii(path.substr(dot));
}

bool IsCacheableResourceUrl(const std::string& url) {
  CacheUrlParts parts;
  if (!ParseCacheUrl(url, &parts) || parts.scheme != "https") {
    return false;
  }
  if (!IsGbfAssetHost(parts.host)) {
    return false;
  }
  const std::string extension = CachePathExtension(parts.path);
  if (!IsStaticExtension(extension)) {
    return false;
  }
  const std::vector<std::string> segments = SplitPathSegments(parts.path);
  if (segments.size() < 2 ||
      (!EqualsNoCase(segments[0], "assets") &&
       !EqualsNoCase(segments[0], "assets_en"))) {
    return false;
  }
  bool versioned_query = false;
  return HasSafeVersionQuery(parts.query, &versioned_query) &&
         (PathHasVersionSegment(segments) || versioned_query);
}

CacheResourceDescriptor DescribeCacheResource(const std::string& url,
                                              const std::string& content_type) {
  CacheResourceDescriptor descriptor;
  CacheUrlParts parts;
  if (!ParseCacheUrl(url, &parts)) {
    descriptor.category = "other";
    descriptor.version = "unknown";
    return descriptor;
  }
  const std::string extension = CachePathExtension(parts.path);
  if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
      extension == ".gif" || extension == ".webp" || extension == ".svg") {
    descriptor.category = "image";
  } else if (extension == ".js" || extension == ".mjs") {
    descriptor.category = "script";
  } else if (extension == ".css") {
    descriptor.category = "style";
  } else if (extension == ".woff" || extension == ".woff2" ||
             extension == ".ttf" || extension == ".otf") {
    descriptor.category = "font";
  } else if (extension == ".mp3" || extension == ".m4a" ||
             extension == ".aac" || extension == ".ogg" ||
             extension == ".wav") {
    descriptor.category = "audio";
  } else if (extension == ".mp4" || extension == ".webm") {
    descriptor.category = "video";
  } else if (extension == ".json") {
    descriptor.category = "data";
  } else if (StartsWithNoCase(content_type, "image/")) {
    descriptor.category = "image";
  } else {
    descriptor.category = "other";
  }

  const std::vector<std::string> segments = SplitPathSegments(parts.path);
  for (size_t i = 1; i < segments.size(); ++i) {
    if (segments[i].size() >= 6 && AllAsciiDigits(segments[i])) {
      descriptor.version = segments[i];
      return descriptor;
    }
  }
  if (!parts.query.empty()) {
    const size_t amp = parts.query.find('&');
    const std::string item = parts.query.substr(0, amp);
    const size_t separator = item.find('=');
    if (separator != std::string::npos && separator > 0 &&
        separator + 1 < item.size()) {
      descriptor.version = "query:" + PercentDecode(item.substr(separator + 1));
    } else if (item.size() >= 6 && AllAsciiDigits(item)) {
      descriptor.version = "query:" + item;
    }
  }
  if (descriptor.version.empty()) {
    descriptor.version = "unknown";
  }
  return descriptor;
}

bool IsLearnablePage(CachePageCategory category) {
  return category == CachePageCategory::kHome ||
         category == CachePageCategory::kQuest ||
         category == CachePageCategory::kParty ||
         category == CachePageCategory::kInventory;
}

std::string CachePageCategoryName(CachePageCategory category) {
  switch (category) {
    case CachePageCategory::kHome:
      return "home";
    case CachePageCategory::kQuest:
      return "quest";
    case CachePageCategory::kParty:
      return "party";
    case CachePageCategory::kInventory:
      return "inventory";
    case CachePageCategory::kBlocked:
      return "blocked";
    case CachePageCategory::kNone:
      break;
  }
  return "none";
}

CachePageCategory CachePageCategoryFromName(const std::string& name) {
  if (name == "home") {
    return CachePageCategory::kHome;
  }
  if (name == "quest") {
    return CachePageCategory::kQuest;
  }
  if (name == "party") {
    return CachePageCategory::kParty;
  }
  if (name == "inventory") {
    return CachePageCategory::kInventory;
  }
  if (name == "blocked") {
    return CachePageCategory::kBlocked;
  }
  return CachePageCategory::kNone;
}

bool IsGameDocumentUrl(const std::string& url) {
  CacheUrlParts parts;
  if (!ParseCacheUrl(url, &parts) || parts.scheme != "https" ||
      !parts.default_port) {
    return false;
  }
  return parts.host == "game.granbluefantasy.jp" ||
         parts.host == "gbf.game.mbga.jp";
}

CachePageCategory ClassifyGamePage(const std::string& url) {
  if (!IsGameDocumentUrl(url)) {
    return CachePageCategory::kNone;
  }
  CacheUrlParts parts;
  if (!ParseCacheUrl(url, &parts)) {
    return CachePageCategory::kNone;
  }
  size_t begin = 0;
  while (begin < parts.fragment.size() &&
         (parts.fragment[begin] == '#' || parts.fragment[begin] == '/')) {
    ++begin;
  }
  size_t end = begin;
  while (end < parts.fragment.size() && parts.fragment[end] != '/' &&
         parts.fragment[end] != '?' && parts.fragment[end] != '&') {
    ++end;
  }
  const std::string route = parts.fragment.substr(begin, end - begin);
  if (route == "mypage") {
    return CachePageCategory::kHome;
  }
  if (route == "quest") {
    return CachePageCategory::kQuest;
  }
  if (route == "party") {
    return CachePageCategory::kParty;
  }
  if (route == "weapon" || route == "summon") {
    return CachePageCategory::kInventory;
  }
  return CachePageCategory::kBlocked;
}

}  // namespace grancypher
