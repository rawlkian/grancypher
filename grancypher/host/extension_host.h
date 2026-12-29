// Copyright 2026 Grancypher. All rights reserved.
//
// 扩展宿主：把扩展装进内核 / 从内核卸掉，顺带在扩展后台被叫醒之前把
// 「当前页面」垫片投进去。
//
// ===========================================================================
// 为什么必须异步
// ===========================================================================
//
// 扩展装卸只能走 CDP 的 `Extensions.*`（详见 docs/09-extension-loading.md）。
// 而这条路是 **browser 级 WebSocket**，且**绝不能在 UI 线程上同步等待**：
//
//   `/json/version` 这个请求要回 UI 线程去收集 target 信息。UI 线程如果正
//   阻塞在 recv 上等这个响应，就是自己等自己——死锁。表现是 TCP 连接
//   建立成功但一个字节都不回，非常难查。
//
// 所以所有装卸请求都排进队列，由一条工作线程串行执行，结果通过
// Snapshot() 让 UI 线程取。
//
// ===========================================================================
// 为什么是一条常驻线程 + 事件，而不是每批起一个线程
// ===========================================================================
//
// 启动时装一批、运行时又可能单独装/卸一个。每批各起线程会让「上一批还没
// 跑完就来了新请求」变成竞态：要么丢请求，要么得在 UI 线程上 join。
// 常驻线程 + 手动重置事件没有这两种问题，也和 ExtensionBadgeWatcher 用了
// 同一套模式。
//
// ===========================================================================
// 为什么不用 std::thread / std::mutex
// ===========================================================================
//
// MinGW + zig 的 libc++ 下 std::thread / std::mutex 依赖 winpthreads，
// 链接多一层不确定性，而这里的需求只有「起一个线程、串行跑任务、结果共享」。
// CreateThread + CRITICAL_SECTION 是零依赖的。

#ifndef GRANCYPHER_HOST_EXTENSION_HOST_H_
#define GRANCYPHER_HOST_EXTENSION_HOST_H_

#include <windows.h>

#include <string>
#include <vector>

namespace grancypher {

class BrowserCdp;

struct ExtensionLoadResult {
  std::string folder;        // 来源目录
  std::string extension_id;  // 内核分配的 ID（由目录路径决定，换目录就变）
  bool ok = false;
  std::string message;       // 失败原因，或成功时的扩展名
};

class ExtensionHost {
 public:
  ExtensionHost();
  ~ExtensionHost();

  ExtensionHost(const ExtensionHost&) = delete;
  ExtensionHost& operator=(const ExtensionHost&) = delete;

  // UI thread only. Cancel queued work and join the worker before CefShutdown.
  void Stop();

  // 装一批扩展（启动时用）。结果表会被这一批整体替换。
  //
  // |debug_port| 是内核的 remote-debugging 端口；为 0 时直接失败
  // （内核没开调试端点，装不了）。
  void LoadAsync(int debug_port, std::vector<std::string> folders);

  // 运行时安装单个扩展。结果合并进 Snapshot()，不影响已有条目。
  void InstallAsync(int debug_port, std::string folder);
  void ReloadUnpackedAsync(int debug_port, std::string folder);

  // 运行时卸载。成功后从 Snapshot() 里摘掉该 id 的条目。
  void UninstallAsync(int debug_port, std::string extension_id);

  // 扩展界面页（popup / 侧栏）刚打开：确保这个扩展的后台在被叫醒的第一句之前
  // 就装好「当前页面」垫片。原因和两条分支见 extension_badge.h 的
  // EnsureExtensionUiShim。
  //
  // 同一 URL 的请求在队列里只留最新的一条（重开弹窗不该排成一串按住房间）。
  // 这一条不改 Snapshot()，它只是把 JS 投进扩展后台。
  void ShimUiPageAsync(int debug_port,
                       std::string ui_page_url,
                       std::string current_page_url);

  // 等队列跑空。返回 true 表示已空闲（不代表每个扩展都成功，
  // 具体结果看 Snapshot）。超时返回 false。
  bool WaitForCompletion(int timeout_ms);

  // 线程安全的结果快照。
  std::vector<ExtensionLoadResult> Snapshot() const;

  bool running() const;

 private:
  enum class JobKind { kLoad, kInstall, kReloadUnpacked, kUninstall, kShimUi };
  struct Job {
    JobKind kind = JobKind::kLoad;
    int port = 0;
    std::vector<std::string> folders;
    std::string extension_id;
    std::string ui_page_url;
    std::string current_page_url;
  };

  static DWORD WINAPI ThreadProc(void* param);
  void Enqueue(Job job);
  void Run();
  void Process(const Job& job, BrowserCdp* cdp, const std::string& connect_error);

  mutable CRITICAL_SECTION lock_;
  HANDLE thread_ = nullptr;
  HANDLE wake_event_ = nullptr;
  HANDLE stop_event_ = nullptr;
  bool running_ = false;
  bool stopped_ = false;
  std::vector<Job> pending_;
  std::vector<ExtensionLoadResult> results_;
};

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_EXTENSION_HOST_H_
