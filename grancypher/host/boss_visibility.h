#ifndef GRANCYPHER_HOST_BOSS_VISIBILITY_H_
#define GRANCYPHER_HOST_BOSS_VISIBILITY_H_

#include <windows.h>
#include <tlhelp32.h>
#include <utility>
#include <set>
#include <string>
#include <vector>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>

namespace grancypher {
// Track native top-level windows as well as Qt dialogs and tools. Snapshot all
// visible windows before hiding owners, since Windows can hide owned popups too.
class BossVisibility {
 public:
  explicit BossVisibility(HWND excluded) : excluded_(excluded) {
    timer_.setInterval(50);
    QObject::connect(&timer_, &QTimer::timeout, [this] { HideVisible(); });
  }
  void Toggle() {
    if (!hidden_) {
      foreground_ = GetForegroundWindow();
      hidden_ = true;
      HideVisible();
      timer_.start();
      return;
    }
    timer_.stop();
    hidden_ = false;
    auto saved = std::move(saved_);
    saved_.clear();
    for (auto it = saved.rbegin(); it != saved.rend(); ++it) {
      const auto& entry = *it;
      DWORD pid = 0;
      const DWORD thread = GetWindowThreadProcessId(entry.handle, &pid);
      if (pid != entry.pid || thread != entry.thread || !IsWindow(entry.handle)) continue;
      if (!entry.was_qt || entry.qt) ShowWindow(entry.handle, SW_SHOWNA);
    }
    if (IsWindow(foreground_) && IsWindowVisible(foreground_))
      SetForegroundWindow(foreground_);
  }
 private:
  struct Entry {
    HWND handle;
    DWORD pid;
    DWORD thread;
    QPointer<QWidget> qt;
    bool was_qt;
  };
  std::set<DWORD> RelatedProcesses() {
    wchar_t current[32768]{};
    GetModuleFileNameW(nullptr, current, 32768);
    const std::wstring executable(current);
    const auto slash = executable.find_last_of(L"\\/");
    const auto directory = executable.substr(0, slash + 1);
    const std::set<std::wstring> names{L"grancypher.exe", L"grancypher_qt.exe", L"chrome.exe"};
    std::set<DWORD> result{GetCurrentProcessId()};
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return result;
    PROCESSENTRY32W process{};
    process.dwSize = sizeof(process);
    if (Process32FirstW(snapshot, &process)) do {
      bool candidate = !_wcsicmp(process.szExeFile, executable.substr(slash + 1).c_str());
      for (const auto& name : names) candidate |= !_wcsicmp(process.szExeFile, name.c_str());
      if (!candidate) continue;
      HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process.th32ProcessID);
      if (!handle) continue;
      wchar_t path[32768]{};
      DWORD length = 32768;
      if (QueryFullProcessImageNameW(handle, 0, path, &length)) {
        bool related = !_wcsicmp(path, executable.c_str());
        for (const auto& name : names) related |= !_wcsicmp(path, (directory + name).c_str());
        if (related) result.insert(process.th32ProcessID);
      }
      CloseHandle(handle);
    } while (Process32NextW(snapshot, &process));
    CloseHandle(snapshot);
    return result;
  }
  void HideVisible() {
    const auto processes = RelatedProcesses();
    struct Scan { BossVisibility* self; const std::set<DWORD>* processes; std::vector<Entry> entries; };
    Scan scan{this, &processes, {}};
    EnumWindows([](HWND handle, LPARAM value) -> BOOL {
      auto& scan = *reinterpret_cast<Scan*>(value);
      DWORD pid = 0;
      const auto thread = GetWindowThreadProcessId(handle, &pid);
      if (handle == scan.self->excluded_ || !IsWindowVisible(handle) ||
          !scan.processes->contains(pid)) return TRUE;
      auto* widget = pid == GetCurrentProcessId() ? QWidget::find(reinterpret_cast<WId>(handle)) : nullptr;
      scan.entries.push_back({handle, pid, thread, widget, widget != nullptr});
      return TRUE;
    }, reinterpret_cast<LPARAM>(&scan));
    for (const auto& entry : scan.entries) {
      bool recorded = false;
      for (const auto& old : saved_) if (old.handle == entry.handle && old.pid == entry.pid && old.thread == entry.thread) recorded = true;
      if (!recorded) saved_.push_back(entry);
    }
    for (const auto& entry : scan.entries) {
      // QWidget::hide() can exit QDialog::exec(); hide only the native surface.
      ShowWindow(entry.handle, SW_HIDE);
    }
  }
  HWND excluded_ = nullptr;
  HWND foreground_ = nullptr;
  bool hidden_ = false;
  QTimer timer_;
  std::vector<Entry> saved_;
};
}  // namespace grancypher
#endif
