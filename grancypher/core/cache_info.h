// Copyright 2026 Grancypher. All rights reserved.
//
// 缓存目录统计（设置「数据」页的缓存面板）。
//
// ===========================================================================
// 统计什么、不统计什么
// ===========================================================================
//
// CEF 的缓存落在 --disk-cache-dir 指定的缓存目录下：
//
//   <缓存目录>/Default/Cache         HTTP 磁盘缓存
//   <缓存目录>/Default/Code Cache    V8 编译缓存
//   <缓存目录>/Default/GPUCache      GPU 资源缓存
//   <缓存目录>/Default/DawnCache / GrShaderCache / ShaderCache  图形后端缓存
//   <缓存目录>/Default/Service Worker  离线脚本与 CacheStorage
//
// 这里只扫这些**缓存目录**，不把配置目录里的 Cookies、Local Storage、
// History 算进去——那些是「数据」，不是「缓存」，报大了会误导用户。
//
// 统计是纯文件系统操作，跑在后台线程；不依赖 Qt，便于单测。
// 目录不存在、文件被占用、权限不足都只跳过并保留已有计数，不抛异常。

#ifndef GRANCYPHER_CORE_CACHE_INFO_H_
#define GRANCYPHER_CORE_CACHE_INFO_H_

#include <cstdint>
#include <string>
#include <vector>

namespace grancypher {

struct CacheInfo {
  // 实际扫描的根目录（通常是 <缓存目录>/Default，不存在时退回 <缓存目录>）。
  // 失败时为空。
  std::string directory;
  // 根目录是否存在。false 时其余字段都是 0。
  bool exists = false;
  // 缓存文件数与总字节数（只算上面列出的缓存子目录）。
  std::uint64_t total_bytes = 0;
  int file_count = 0;
  // 扫描到的缓存子目录名（保持 kCacheSubdirs 的顺序）。
  std::vector<std::string> categories;
  // 根目录所在卷的可用字节数；取不到为 0。
  std::uint64_t free_bytes = 0;
};

// 传入缓存目录（即 --disk-cache-dir / CacheDirectory 的根，不是配置目录）。
CacheInfo MeasureCache(const std::string& cache_directory);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_CACHE_INFO_H_
