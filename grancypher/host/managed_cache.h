// Copyright 2026 Grancypher. All rights reserved.
//
// 托管静态资源缓存（I1-I8）的宿主实现。
//
// 旧版 GbfResourceCacheService 的移植。目录布局、sidecar 文件格式、准入规则、
// 页面学习与版本清理都和旧版一致，这样同一份 profile 里的旧缓存可以直接复用：
//
//   <缓存目录>/ManagedResources/<sha 前 2 位>/<sha256(url)>.body
//   <缓存目录>/ManagedResources/<sha 前 2 位>/<sha256(url)>.json
//   <缓存目录>/ManagedResources/.cache-generation
//   <缓存目录>/ManagedResources/.cache-write.lock
//
// 与旧版的差异只在「目录」：旧版用 SQLite 当可丢弃索引，这里换成
// cache-host-*.json。正文与 sidecar 才是权威数据，索引丢了不影响命中。
//
// 线程约定：
//   * Configure / Tick / Observe* / Note* / 统计接口在 UI 线程调用；
//   * Create*Handler / Create*Filter 在 CEF IO 线程调用（内部自行加锁）；
//   * 文件写入、体检、版本清理在服务自己的后台线程执行。

#ifndef GRANCYPHER_HOST_MANAGED_CACHE_H_
#define GRANCYPHER_HOST_MANAGED_CACHE_H_

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "include/cef_request.h"
#include "include/cef_resource_handler.h"
#include "include/cef_response.h"
#include "include/cef_response_filter.h"

namespace grancypher {

inline constexpr int64_t kManagedCacheMinimumFreeSpace = 2LL * 1024 * 1024 * 1024;
inline constexpr int64_t kManagedCacheMaximumEntrySize = 123LL * 1024 * 1024;
inline constexpr int64_t kManagedCacheMaximumPrefetchBytes = 1024LL * 1024;
inline constexpr int kManagedCachePendingDownloads = 8;

struct ManagedCacheConfig {
  bool enabled = false;
  bool memory_enabled = false;
  int memory_limit_mib = 64;
  bool page_prefetch_enabled = false;
  bool dependency_prefetch_enabled = false;
  bool background_paused = false;
  // 独立缓存目录（不是 ManagedResources 本身）；默认 <data>/Cache。
  std::wstring cache_directory;
};

struct ManagedCacheStatistics {
  int64_t hits = 0;
  int64_t misses = 0;
  int64_t writes = 0;
  int64_t bytes_written = 0;
  int64_t bytes_served = 0;
  int64_t invalid_entries = 0;
  int64_t low_space_events = 0;
};

struct ManagedCacheUsageGroup {
  std::string name;
  int64_t file_count = 0;
  int64_t bytes = 0;
};

struct ManagedCacheDiskSpace {
  bool can_write = true;
  bool measurement_available = false;
  int64_t available_bytes = -1;
  int64_t total_bytes = -1;
  int64_t minimum_free_bytes = kManagedCacheMinimumFreeSpace;
};

struct ManagedCacheHealthSnapshot {
  bool valid = false;
  int64_t checked_at_ms = 0;
  int64_t checked_entries = 0;
  int64_t removed_entries = 0;
  int64_t removed_bytes = 0;
};

struct ManagedCacheMemoryStatistics {
  bool enabled = false;
  int64_t bytes = 0;
  int64_t limit_bytes = 0;
  int entries = 0;
  int64_t hits = 0;
};

struct ManagedCachePrefetchStatistics {
  bool enabled = false;
  bool dependency_enabled = false;
  std::string page;
  std::string predicted_page;
  bool safety_paused = false;
  int64_t learned_resources = 0;
  int64_t warmed_resources = 0;
  int64_t downloaded_resources = 0;
  int64_t scanned_sources = 0;
  int64_t found_resources = 0;
  int pending_references = 0;
};

struct ManagedCacheDownloadStatistics {
  bool manually_paused = false;
  bool foreground_busy = false;
  int pending = 0;
  int active = 0;
  int64_t downloaded_bytes = 0;
  int64_t foreground_merged = 0;
  int64_t background_merged = 0;
  int deferred_resources = 0;
};

struct ManagedCacheDashboard {
  bool enabled = false;
  ManagedCacheStatistics session;
  ManagedCacheStatistics cumulative;
  int64_t file_count = 0;
  int64_t total_bytes = 0;
  std::vector<ManagedCacheUsageGroup> categories;
  std::vector<ManagedCacheUsageGroup> versions;
  ManagedCacheDiskSpace disk;
  ManagedCacheHealthSnapshot last_health;
  ManagedCacheMemoryStatistics memory;
  ManagedCachePrefetchStatistics prefetch;
  ManagedCacheDownloadStatistics downloads;
};

// 版本清理用的条目。|stored_at| 原样保留 sidecar 里的字符串，删除前逐字段
// 比对，避免把预览之后重新写入/重新使用的文件删掉。
struct ManagedCacheCleanupEntry {
  std::string key;
  std::string version;
  int64_t length = 0;
  std::string sha256;
  std::string stored_at;
  int64_t last_access_ms = 0;
};

struct ManagedCacheVersionInfo {
  std::string version;
  int64_t file_count = 0;
  int64_t bytes = 0;
  int64_t last_access_ms = 0;
  bool recommend_keep = false;
};

struct ManagedCacheCleanupPreview {
  std::wstring root;
  std::vector<ManagedCacheVersionInfo> versions;
  std::vector<ManagedCacheCleanupEntry> entries;
};

struct ManagedCacheCleanupResult {
  int64_t removed_files = 0;
  int64_t removed_bytes = 0;
  int64_t skipped_files = 0;
};

// 配置 / 生命周期。重复调用会按新配置重建内存缓存与预取计划；
// |cache_directory| 变化会关闭旧目录的下载并清空统计。
void ConfigureManagedCache(const ManagedCacheConfig& config);
void ShutdownManagedCache();
bool IsManagedCacheConfigured();
ManagedCacheConfig CurrentManagedCacheConfig();

// UI 线程每秒调用一次：处理并发的回写、预取计划、后台下载与前台忙碌窗口。
void ManagedCacheTick();

// 页面感知。pane 是**窗格槽位**：每个外壳窗口占两格，槽位 = 窗口槽 * 2 +
// 窗格（0 主 / 1 副）。单窗口时就是 0 / 1。
void ObserveManagedCacheAddress(int pane, const std::string& url);
void SetManagedCachePaneActive(int pane, bool active);
void NoteManagedCacheNavigation(int pane, bool starting);
void NoteManagedCacheForegroundRequest();

// CEF 资源拦截。GetResourceRequestHandler 里返回的 CefResourceRequestHandler
// 直接调用下面三个函数。
bool ManagedCacheShouldIntercept(CefRefPtr<CefRequest> request,
                                 std::string* url);
CefRefPtr<CefResourceHandler> CreateManagedCacheResourceHandler(
    CefRefPtr<CefRequest> request);
CefRefPtr<CefResponseFilter> CreateManagedCacheResponseFilter(
    CefRefPtr<CefRequest> request,
    CefRefPtr<CefResponse> response);
// OnResourceLoadComplete 转发：采集的第二个定稿信号（请求是否真的跑完）。
// 只在 status == UR_SUCCESS 时认为正文是完整的传输。
void NoteManagedCacheLoadComplete(CefRefPtr<CefRequest> request,
                                  cef_urlrequest_status_t status,
                                  int64_t received_content_length);

// 「更新缓存 / 强制刷新」：随后 30 秒内的请求绕过缓存，重新从网络取。
void BeginManagedCacheRefresh();

// 管理操作。都在调用线程同步执行；界面应放到工作线程上，避免扫上万个文件
// 时卡住 UI。
ManagedCacheDashboard GetManagedCacheDashboard(bool refresh_aggregates);
ManagedCacheHealthSnapshot CheckManagedCacheHealth();
void ClearManagedCache();
ManagedCacheCleanupPreview GetManagedCacheVersionPreview();
ManagedCacheCleanupResult DeleteManagedCacheVersions(
    const ManagedCacheCleanupPreview& preview,
    const std::vector<std::string>& versions);

// 缓存正文路径（诊断用；不存在时返回空）。
std::wstring ManagedCacheRootDirectory();

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_MANAGED_CACHE_H_
