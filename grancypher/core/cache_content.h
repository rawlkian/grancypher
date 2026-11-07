// Copyright 2026 Grancypher. All rights reserved.
//
// 缓存正文的内容校验（I1）。
//
// 旧版 GbfResourceContentValidator 的移植。命中靠 sidecar 长度做快速校验；
// 这个更严格的魔数检查用在**写入时**和**手动体检**，防止把登录页 HTML、
// 错误页或伪装成图片的脚本写进缓存。
//
// 前缀是正文开头的 512 字节，和旧版一致。

#ifndef GRANCYPHER_CORE_CACHE_CONTENT_H_
#define GRANCYPHER_CORE_CACHE_CONTENT_H_

#include <cstddef>
#include <cstdint>
#include <string>

namespace grancypher {

// |prefix| / |prefix_size| 是正文开头（最多 512 字节），|length| 是完整
// 正文长度。URL 决定该用什么魔数。
bool IsValidCacheContent(const std::string& url,
                         const std::string& content_type,
                         const uint8_t* prefix,
                         size_t prefix_size,
                         int64_t length);

// 判断一段前缀是否像 HTML（写入前用来挡住错误页）。
bool LooksLikeHtmlDocument(const uint8_t* prefix, size_t prefix_size);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_CACHE_CONTENT_H_
