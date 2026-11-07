// Copyright 2026 Grancypher. All rights reserved.
//
// 依赖预取用的「有界字面量读取器」（I7）。
//
// 旧版 GbfResourceCacheDependencyParser 的移植。它不是 JavaScript 解释器：
//   * 只从 .js / .mjs / .json 的字符串字面量里找地址；
//   * 不执行代码、不推断资源名、不读动态 API 结果；
//   * 相对地址按源文件解析，只继承**源文件自己的**版本查询参数；
//   * 目标必须与源文件同版本、不是音视频、不是源文件自己；
//   * 最多 32 条，单条最长 2048 字节。
//
// 这样即使页面被篡改，也只会多下载官方 CDN 上本来就存在的静态文件。

#ifndef GRANCYPHER_CORE_CACHE_DEPENDENCY_H_
#define GRANCYPHER_CORE_CACHE_DEPENDENCY_H_

#include <string>
#include <vector>

namespace grancypher {

inline constexpr int kMaximumCacheDependencySourceBytes = 1024 * 1024;
inline constexpr int kMaximumCacheDependencyReferences = 32;

bool IsCacheDependencySource(const std::string& url);

// |text| 是源文件正文（调用方保证不超过 1 MiB）。返回去重后的绝对地址。
std::vector<std::string> ExtractCacheDependencies(const std::string& source_url,
                                                  const std::string& text);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_CACHE_DEPENDENCY_H_
