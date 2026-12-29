// Copyright 2026 Grancypher. All rights reserved.

// browser_cdp.h 要用 winsock2，而 Windows 要求它先于 windows.h。
#include <winsock2.h>

#include "grancypher/host/extension_host.h"

#include <algorithm>
#include <map>

#include "include/cef_parser.h"

#include "grancypher/host/browser_cdp.h"
#include "grancypher/host/extension_badge.h"
#include "grancypher/host/host_log.h"

namespace grancypher {
namespace {

std::wstring CanonicalExtensionFolder(const std::string& folder) {
  std::wstring path = CefString(folder).ToWString();
  const DWORD needed = ::GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
  if (needed) {
    std::wstring absolute(needed, L'\0');
    const DWORD length = ::GetFullPathNameW(path.c_str(), needed, absolute.data(), nullptr);
    if (length && length < needed) {
      absolute.resize(length);
      path = std::move(absolute);
    }
  }
  std::replace(path.begin(), path.end(), L'/', L'\\');
  while (path.size() > 3 && path.back() == L'\\') path.pop_back();
  if (!path.empty()) ::CharLowerBuffW(path.data(), static_cast<DWORD>(path.size()));
  return path;
}

struct RegisteredExtension {
  std::string id;
  bool enabled = false;
};

bool ReadRegisteredExtensions(
    BrowserCdp* cdp,
    std::map<std::wstring, RegisteredExtension>* installed,
    std::string* error) {
  std::string json;
  if (!cdp || !cdp->GetExtensions(&json, error)) return false;
  const auto value = CefParseJSON(json, JSON_PARSER_RFC);
  const auto root = value && value->GetType() == VTYPE_DICTIONARY
      ? value->GetDictionary() : nullptr;
  const auto result = root ? root->GetDictionary("result") : nullptr;
  const auto list = result ? result->GetList("extensions") : nullptr;
  if (!list) {
    *error = "Extensions.getExtensions 返回了无效的注册表";
    return false;
  }
  for (size_t index = 0; index < list->GetSize(); ++index) {
    const auto entry = list->GetDictionary(index);
    if (!entry) continue;
    const auto id = entry->GetString("id").ToString();
    const auto path = entry->GetString("path").ToString();
    if (!id.empty() && !path.empty())
      (*installed)[CanonicalExtensionFolder(path)] = {id, entry->GetBool("enabled")};
  }
  return true;
}

}  // namespace

ExtensionHost::ExtensionHost() {
  ::InitializeCriticalSection(&lock_);
  wake_event_ = ::CreateEventW(nullptr, FALSE, FALSE, nullptr);
  stop_event_ = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

ExtensionHost::~ExtensionHost() {
  Stop();
  if (wake_event_ != nullptr) {
    ::CloseHandle(wake_event_);
    wake_event_ = nullptr;
  }
  if (stop_event_ != nullptr) {
    ::CloseHandle(stop_event_);
    stop_event_ = nullptr;
  }
  ::DeleteCriticalSection(&lock_);
}

void ExtensionHost::Stop() {
  ::EnterCriticalSection(&lock_);
  stopped_ = true;
  pending_.clear();
  const HANDLE worker = thread_;
  thread_ = nullptr;
  ::LeaveCriticalSection(&lock_);
  if (worker != nullptr) {
    ::SetEvent(stop_event_);
    ::WaitForSingleObject(worker, INFINITE);
    ::CloseHandle(worker);
  }
  ::EnterCriticalSection(&lock_);
  running_ = false;
  ::LeaveCriticalSection(&lock_);
}

bool ExtensionHost::running() const {
  ::EnterCriticalSection(&lock_);
  const bool running = running_;
  ::LeaveCriticalSection(&lock_);
  return running;
}

void ExtensionHost::LoadAsync(int debug_port,
                              std::vector<std::string> folders) {
  if (folders.empty()) {
    return;
  }
  if (debug_port <= 0) {
    LogApp("内核没有开调试端点，无法加载扩展");
    return;
  }
  Job job;
  job.kind = JobKind::kLoad;
  job.port = debug_port;
  job.folders = std::move(folders);
  Enqueue(std::move(job));
}

void ExtensionHost::InstallAsync(int debug_port, std::string folder) {
  if (folder.empty()) {
    return;
  }
  if (debug_port <= 0) {
    LogApp("内核没有开调试端点，无法加载扩展");
    return;
  }
  Job job;
  job.kind = JobKind::kInstall;
  job.port = debug_port;
  job.folders.push_back(std::move(folder));
  Enqueue(std::move(job));
}

void ExtensionHost::ReloadUnpackedAsync(int debug_port, std::string folder) {
  if (folder.empty() || debug_port <= 0) return;
  Job job;
  job.kind = JobKind::kReloadUnpacked;
  job.port = debug_port;
  job.folders.push_back(std::move(folder));
  Enqueue(std::move(job));
}

void ExtensionHost::UninstallAsync(int debug_port, std::string extension_id) {
  if (extension_id.empty() || debug_port <= 0) {
    return;
  }
  Job job;
  job.kind = JobKind::kUninstall;
  job.port = debug_port;
  job.extension_id = std::move(extension_id);
  Enqueue(std::move(job));
}

void ExtensionHost::ShimUiPageAsync(int debug_port,
                                    std::string ui_page_url,
                                    std::string current_page_url) {
  if (ui_page_url.empty() || debug_port <= 0) {
    return;
  }
  {
    // 队列里已经排着同一个界面页的：把「用户在看哪个网页」换成最新的一份就够，
    // 再排一条只是多按一会儿住房间。反过来（先判后写）有竞态，但那只会让同一
    // 个垫片多投一次——它自己带哨兵，重复投是空操作。
    ::EnterCriticalSection(&lock_);
    for (Job& pending : pending_) {
      if (pending.kind != JobKind::kShimUi || pending.ui_page_url != ui_page_url) {
        continue;
      }
      pending.current_page_url = current_page_url;
      pending.port = debug_port;
      ::LeaveCriticalSection(&lock_);
      return;
    }
    ::LeaveCriticalSection(&lock_);
  }
  Job job;
  job.kind = JobKind::kShimUi;
  job.port = debug_port;
  job.ui_page_url = std::move(ui_page_url);
  job.current_page_url = std::move(current_page_url);
  Enqueue(std::move(job));
}

void ExtensionHost::Enqueue(Job job) {
  ::EnterCriticalSection(&lock_);
  if (stopped_ || wake_event_ == nullptr || stop_event_ == nullptr) {
    ::LeaveCriticalSection(&lock_);
    return;
  }
  if (thread_ == nullptr) {
    thread_ = ::CreateThread(nullptr, 0, &ExtensionHost::ThreadProc, this, 0,
                             nullptr);
    if (thread_ == nullptr) {
      ::LeaveCriticalSection(&lock_);
      LogApp("创建扩展工作线程失败");
      return;
    }
  }
  pending_.push_back(std::move(job));
  running_ = true;
  ::SetEvent(wake_event_);
  ::LeaveCriticalSection(&lock_);
}

DWORD WINAPI ExtensionHost::ThreadProc(void* param) {
  static_cast<ExtensionHost*>(param)->Run();
  return 0;
}

void ExtensionHost::Run() {
  // 停止时 UI 线程会等待这个线程，而它的每条 CDP 命令都要回
  // UI 线程应答。装上打断事件，析构叫停后本线程最多一个切片就能收住——
  // 否则就是「UI 等线程、线程等 UI」各熬满超时。见 browser_cdp.h。
  SetCdpInterruptEvent(stop_event_);
  BrowserCdp cdp;
  int connected_port = -1;
  std::string connect_error = "内核调试端点未连接";
  HANDLE handles[2] = {stop_event_, wake_event_};

  for (;;) {
    const DWORD signaled =
        ::WaitForMultipleObjects(2, handles, FALSE, INFINITE);
    if (signaled != WAIT_OBJECT_0 + 1) {
      break;  // stop_event_ 或异常
    }

    for (;;) {
      Job job;
      {
        ::EnterCriticalSection(&lock_);
        if (pending_.empty()) {
          running_ = false;
          ::LeaveCriticalSection(&lock_);
          break;
        }
        job = std::move(pending_.front());
        pending_.erase(pending_.begin());
        ::LeaveCriticalSection(&lock_);
      }
      if (::WaitForSingleObject(stop_event_, 0) == WAIT_OBJECT_0) {
        break;
      }

      if (job.port != connected_port) {
        cdp.Close();
        connected_port = -1;
        std::string error;
        if (cdp.Connect(job.port, &error, 8000)) {
          connected_port = job.port;
        } else {
          connect_error = error;
          LogApp("连不上内核调试端点: " + error);
        }
      }
      Process(job, job.port == connected_port ? &cdp : nullptr, connect_error);
    }
  }
  cdp.Close();
}

void ExtensionHost::Process(const Job& job,
                            BrowserCdp* cdp,
                            const std::string& connect_error) {
  if (job.kind == JobKind::kUninstall) {
    if (cdp == nullptr) {
      LogApp("卸载扩展失败: " + connect_error);
      return;
    }
    std::string error;
    if (!cdp->Uninstall(job.extension_id, &error)) {
      LogApp("卸载扩展失败 " + job.extension_id + ": " + error);
      return;
    }
    LogApp("扩展已卸载 id=" + job.extension_id);
    ::EnterCriticalSection(&lock_);
    results_.erase(
        std::remove_if(results_.begin(), results_.end(),
                       [&](const ExtensionLoadResult& result) {
                         return result.extension_id == job.extension_id;
                       }),
        results_.end());
    ::LeaveCriticalSection(&lock_);
    return;
  }

  if (job.kind == JobKind::kShimUi) {
    if (cdp == nullptr) {
      LogApp("扩展后台垫片未就位: " + connect_error);
      return;
    }
    std::string error;
    if (!EnsureExtensionUiShim(cdp, job.ui_page_url, job.current_page_url,
                               stop_event_, &error)) {
      LogApp("扩展后台垫片未就位 " + job.ui_page_url + ": " + error);
    }
    return;
  }

  LogApp("开始加载 " + std::to_string(job.folders.size()) + " 个扩展，端口 " +
         std::to_string(job.port));

  // Native installs are already restored by Chromium. Reinstalling them via
  // CDP marks them INSTALLED_VIA_CDP; Chromium then deletes their preferences
  // on the next startup, including user-script/file/site grants.
  std::map<std::wstring, RegisteredExtension> registered;
  std::string registry_error;
  const bool registry_read = ReadRegisteredExtensions(cdp, &registered, &registry_error);

  // 这一轮里有要**新装**的扩展，才值得让内核把新出生的 target 全按住：第一笔
  // `setIcon` 就写在 worker 的第一句里，晚一步就只能等轮询补，而轮询要一秒以后。
  // 已注册的那些是内核自己 restore 的，出生在我们连上调试端点之前，按不住。
  bool needs_injection = false;
  if (registry_read) {
    for (const std::string& folder : job.folders) {
      if (job.kind == JobKind::kReloadUnpacked ||
          registered.find(CanonicalExtensionFolder(folder)) == registered.end()) {
        needs_injection = true;
        break;
      }
    }
  }
  std::string injection_error;
  const bool armed = needs_injection && BeginStartupHold(cdp, &injection_error);
  if (needs_injection && !armed) {
    LogApp("扩展启动暂停未就位: " + injection_error);
  }

  std::vector<ExtensionLoadResult> results;
  for (const std::string& folder : job.folders) {
    ExtensionLoadResult result;
    result.folder = folder;
    std::string error;
    bool freshly_loaded = false;
    const auto existing = registered.find(CanonicalExtensionFolder(folder));
    if (cdp == nullptr) {
      result.ok = false;
      result.message = connect_error;
    } else if (!registry_read) {
      // An unavailable registry must not turn a persistent native install into
      // a transient CDP install just because its existing state is unknown.
      result.ok = false;
      result.message = "无法读取内核扩展注册表：" + registry_error;
      LogApp(result.message);
    } else if (existing != registered.end() && job.kind != JobKind::kReloadUnpacked) {
      result.extension_id = existing->second.id;
      result.ok = existing->second.enabled;
      result.message = result.ok ? "使用内核已加载的扩展" : "扩展已在内核中停用";
      LogApp(result.message + " id=" + result.extension_id + " 来源 " + folder);
    } else if (cdp->LoadUnpacked(folder, &result.extension_id, &error)) {
      result.ok = true;
      result.message = "已装载";
      freshly_loaded = true;
      LogApp("扩展已装载 id=" + result.extension_id + " 来源 " + folder);
    } else {
      result.ok = false;
      result.message = error;
      LogApp("扩展装载失败 " + folder + ": " + error);
    }
    // 图标记录器：新装的扩展走「停在第一行前注入」，接得住启动那一笔；它没成
    // （或者这个扩展是内核 restore 的、根本按不住）就退回事后补装——事后那条
    // 只能接住下一次写入，见 extension_badge.h。
    if (result.ok && !result.extension_id.empty()) {
      bool injected = false;
      if (armed && freshly_loaded) {
        std::string reason;
        injected = PatchIconRecorderBeforeStart(cdp, result.extension_id, folder,
                                                stop_event_, &reason);
        if (!injected) {
          LogApp("扩展图标记录器未抢先就位 " + result.extension_id + ": " + reason);
        }
      }
      if (!injected) {
        PatchExtensionIconRecorder(job.port, result.extension_id, stop_event_);
      }
    }
    results.push_back(std::move(result));
  }
  if (armed) {
    FinishStartupHold(cdp);
  }

  ::EnterCriticalSection(&lock_);
  if (job.kind == JobKind::kLoad) {
    results_ = std::move(results);
  } else {
    // 单个安装：同目录的旧条目（例如上一次失败）先摘掉再放新的。
    for (ExtensionLoadResult& result : results) {
      results_.erase(std::remove_if(results_.begin(), results_.end(),
                                    [&](const ExtensionLoadResult& old) {
                                      return old.folder == result.folder;
                                    }),
                     results_.end());
      results_.push_back(std::move(result));
    }
  }
  ::LeaveCriticalSection(&lock_);
  LogApp("扩展加载结束");
}

bool ExtensionHost::WaitForCompletion(int timeout_ms) {
  const ULONGLONG deadline =
      ::GetTickCount64() + static_cast<ULONGLONG>(timeout_ms);
  for (;;) {
    bool idle = false;
    {
      ::EnterCriticalSection(&lock_);
      idle = pending_.empty() && !running_;
      ::LeaveCriticalSection(&lock_);
    }
    if (idle) {
      return true;
    }
    if (::GetTickCount64() >= deadline) {
      return false;
    }
    ::Sleep(10);
  }
}

std::vector<ExtensionLoadResult> ExtensionHost::Snapshot() const {
  ::EnterCriticalSection(&lock_);
  std::vector<ExtensionLoadResult> copy = results_;
  ::LeaveCriticalSection(&lock_);
  return copy;
}

}  // namespace grancypher
