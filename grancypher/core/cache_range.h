// Copyright 2026 Grancypher. All rights reserved.
//
// 托管缓存命中时的 Range 处理（I1）。
//
// 与旧版 CacheByteRange.Parse 一致：只接受单段 bytes 请求。多段、格式
// 错误、超长头一律 Bypass（交回内核正常处理），不猜用户想要哪一段。

#ifndef GRANCYPHER_CORE_CACHE_RANGE_H_
#define GRANCYPHER_CORE_CACHE_RANGE_H_

#include <cstdint>
#include <string>

namespace grancypher {

enum class CacheRangeKind {
  kFull,
  kPartial,
  kUnsatisfiable,
  kBypass,
};

struct CacheByteRange {
  CacheRangeKind kind = CacheRangeKind::kFull;
  int64_t start = 0;
  int64_t length = 0;
};

// |total| 是缓存正文的字节数。|header| 为空表示整个资源。
CacheByteRange ParseCacheRange(const std::string& header, int64_t total);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_CACHE_RANGE_H_
