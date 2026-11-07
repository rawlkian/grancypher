// Copyright 2026 Grancypher. All rights reserved.
//
// 内存热缓存（I3）：按字节计的 SLRU。
//
// 旧版 GbfResourceMemoryCache 的直接移植：
//   * 只收不超过 1 MiB 的、已经验证过的静态资源；
//   * 新条目先进 probation，命中一次晋升 protected；
//   * protected 超过上限 3/4 时把最旧的降回 probation；
//   * 淘汰先动 probation 尾部，再动 protected 尾部；
//   * Configure / Clear 递增 epoch，正在进行的读入不会把旧内容塞回新配置。
//
// 音频、视频和 Range 请求不走这里（由调用方判断），它们直接从磁盘读。

#ifndef GRANCYPHER_CORE_CACHE_MEMORY_H_
#define GRANCYPHER_CORE_CACHE_MEMORY_H_

#include <cstdint>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>

namespace grancypher {

struct MemoryCacheStatistics {
  bool enabled = false;
  int64_t bytes = 0;
  int64_t limit_bytes = 0;
  int entries = 0;
  int64_t hits = 0;
};

class ResourceMemoryCache {
 public:
  static constexpr int64_t kMaximumItemBytes = 1024 * 1024;

  ResourceMemoryCache() = default;
  ResourceMemoryCache(const ResourceMemoryCache&) = delete;
  ResourceMemoryCache& operator=(const ResourceMemoryCache&) = delete;

  // 只接受 32 / 64 / 128 MiB，其余按 64 处理（旧版同样夹取）。
  void Configure(bool enabled, int limit_mib);
  bool enabled() const;

  // 当前 epoch；长度不适合入缓存时返回 nullopt。
  std::optional<int64_t> AdmissionEpoch(int64_t length) const;

  // 命中时返回共享正文。|count_hit| = false 用于预热时的存在性检查，
  // 不计入命中统计。sha 对不上会顺手剔除该条目。
  std::shared_ptr<const std::string> Get(const std::string& key,
                                         const std::string& sha,
                                         bool count_hit = true);
  bool Contains(const std::string& key, const std::string& sha) const;

  void Add(const std::string& key,
           const std::string& sha,
           std::shared_ptr<const std::string> bytes,
           int64_t epoch);
  void Remove(const std::string& key);
  void Clear();

  MemoryCacheStatistics GetStatistics() const;

 private:
  struct Entry {
    std::shared_ptr<const std::string> bytes;
    std::string sha;
    std::list<std::string>::iterator node;
    bool protected_segment = false;
  };

  void RemoveLocked(const std::string& key);
  void ClearEntriesLocked();
  void DemoteProtectedLocked();

  mutable std::mutex gate_;
  std::unordered_map<std::string, Entry> entries_;
  std::list<std::string> probation_;
  std::list<std::string> protected_;
  int64_t bytes_ = 0;
  int64_t protected_bytes_ = 0;
  int64_t limit_ = 64 * 1024 * 1024;
  int64_t hits_ = 0;
  int64_t epoch_ = 0;
  bool enabled_ = false;
};

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_CACHE_MEMORY_H_
