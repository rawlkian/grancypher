// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/core/cache_range.h"

#include <algorithm>
#include <cctype>
#include <limits>

namespace grancypher {
namespace {

constexpr CacheByteRange Bypass() {
  return CacheByteRange{CacheRangeKind::kBypass, 0, 0};
}

constexpr CacheByteRange Unsatisfiable() {
  return CacheByteRange{CacheRangeKind::kUnsatisfiable, 0, 0};
}

bool StartsWithNoCase(const std::string& text, const char* prefix) {
  size_t index = 0;
  for (; prefix[index] != '\0'; ++index) {
    if (index >= text.size() ||
        std::tolower(static_cast<unsigned char>(text[index])) !=
            std::tolower(static_cast<unsigned char>(prefix[index]))) {
      return false;
    }
  }
  return true;
}

std::string TrimWhitespace(const std::string& text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end &&
         std::isspace(static_cast<unsigned char>(text[begin])) != 0) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1])) != 0) {
    --end;
  }
  return text.substr(begin, end - begin);
}

// NumberStyles.None：只认十进制数字，不接受符号、空白、小数点。
bool ParseNonNegative(const std::string& text, int64_t* value) {
  if (text.empty()) {
    return false;
  }
  int64_t result = 0;
  for (char c : text) {
    if (c < '0' || c > '9') {
      return false;
    }
    const int digit = c - '0';
    if (result > (std::numeric_limits<int64_t>::max() - digit) / 10) {
      return false;
    }
    result = result * 10 + digit;
  }
  *value = result;
  return true;
}

}  // namespace

CacheByteRange ParseCacheRange(const std::string& header, int64_t total) {
  if (header.empty()) {
    return CacheByteRange{CacheRangeKind::kFull, 0, total};
  }
  if (total <= 0 || header.size() > 128 || !StartsWithNoCase(header, "bytes=")) {
    return Bypass();
  }
  const std::string value = TrimWhitespace(header.substr(6));
  const size_t dash = value.find('-');
  if (dash == std::string::npos || value.find(',') != std::string::npos ||
      value.find('-', dash + 1) != std::string::npos) {
    return Bypass();
  }

  if (dash == 0) {
    int64_t suffix = 0;
    if (!ParseNonNegative(value.substr(1), &suffix)) {
      return Bypass();
    }
    if (suffix == 0) {
      return Unsatisfiable();
    }
    const int64_t size = std::min(suffix, total);
    return CacheByteRange{CacheRangeKind::kPartial, total - size, size};
  }

  int64_t start = 0;
  if (!ParseNonNegative(value.substr(0, dash), &start)) {
    return Bypass();
  }
  int64_t last = total - 1;
  if (dash + 1 != value.size()) {
    if (!ParseNonNegative(value.substr(dash + 1), &last) || last < start) {
      return Bypass();
    }
  }
  if (start >= total) {
    return Unsatisfiable();
  }
  return CacheByteRange{CacheRangeKind::kPartial, start,
                        std::min(last, total - 1) - start + 1};
}

}  // namespace grancypher
