// Copyright 2026 Grancypher. All rights reserved.
//
// 外壳日志。宿主侧模块共用一条日志线，用 tag 区分来源，方便按前缀 grep：
//
//   [cef]    内核生命周期
//   [cdp]    进程内 CDP 通道
//   [app]    启动编排
//   [win]    窗口状态
//   [page]   页面注入脚本
//
// 落盘位置（对齐旧版 DebugLogService / RuntimeLogService）：
//
//   grancypher_host.log          程序当前目录，仅启用运行日志或 Debug 时写入。
//   <profile>/Logs/app-YYYYMMDD.log
//                                「记录程序运行日志」打开时写，按天切分。
//   <profile>/Logs/debug.log     profile 下存在 debug.enabled 标记时写。
//                                标记由竖栏菜单「开启 Debug 模式」创建，
//                                跨重启保持，直到手动关闭。
//
// debug.log 每行带进程号和 ISO 8601 本地时间；app 日志每行带 ISO 8601
// 本地时间。grancypher_host.log 保持原来的 `[tag] 消息` 格式不变。
//
// 关闭运行日志和 Debug 时不写日志文件，也不构造日志消息。

#ifndef GRANCYPHER_HOST_HOST_LOG_H_
#define GRANCYPHER_HOST_HOST_LOG_H_

#include <windows.h>

#include <atomic>
#include <string>

namespace grancypher {

inline std::atomic_bool g_runtime_log_enabled{false};
inline std::atomic_bool g_debug_log_enabled{false};
inline std::wstring g_host_profile_directory;
inline std::wstring g_host_log_directory;

inline void SetRuntimeLogEnabled(bool enabled) {
  g_runtime_log_enabled.store(enabled, std::memory_order_relaxed);
}

inline bool RuntimeLogEnabled() {
  return g_runtime_log_enabled.load(std::memory_order_relaxed);
}

inline bool DebugLogEnabled() {
  return g_debug_log_enabled.load(std::memory_order_relaxed);
}

// UTF-16 → UTF-8。日志只收窄字符，转换散落在各处迟早出编码事故。
inline std::string Narrow(const std::wstring& text) {
  if (text.empty()) {
    return std::string();
  }
  const int needed = ::WideCharToMultiByte(
      CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
      nullptr, nullptr);
  if (needed <= 0) {
    return std::string();
  }
  std::string out(static_cast<size_t>(needed), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), needed, nullptr, nullptr);
  return out;
}

// ISO 8601 本地时间（旧版 DateTimeOffset.Now:O 的可读子集）：
//   2026-10-31T00:07:44.123+08:00
inline std::wstring HostLogTimestamp() {
  SYSTEMTIME local{};
  ::GetLocalTime(&local);
  TIME_ZONE_INFORMATION zone{};
  const DWORD state = ::GetTimeZoneInformation(&zone);
  LONG bias = zone.Bias;
  if (state == TIME_ZONE_ID_DAYLIGHT) {
    bias += zone.DaylightBias;
  }
  // Windows 的 bias 是「UTC = 本地 + bias」，日志要的是本地相对 UTC 的偏移。
  int offset_minutes = -static_cast<int>(bias);
  const wchar_t sign = offset_minutes >= 0 ? L'+' : L'-';
  if (offset_minutes < 0) {
    offset_minutes = -offset_minutes;
  }
  wchar_t buffer[64] = {};
  ::swprintf(buffer, 64,
             L"%04u-%02u-%02uT%02u:%02u:%02u.%03u%c%02d:%02d",
             local.wYear, local.wMonth, local.wDay, local.wHour,
             local.wMinute, local.wSecond, local.wMilliseconds, sign,
             offset_minutes / 60, offset_minutes % 60);
  return buffer;
}

inline void AppendFileLine(const std::wstring& path, const std::string& line) {
  HANDLE file = ::CreateFileW(path.c_str(), FILE_APPEND_DATA,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                              OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return;
  }
  DWORD written = 0;
  ::WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written,
              nullptr);
  ::CloseHandle(file);
}

inline void EnsureHostLogDirectory() {
  if (!g_host_log_directory.empty()) {
    ::CreateDirectoryW(g_host_log_directory.c_str(), nullptr);
  }
}

inline std::wstring DebugMarkerPath() {
  if (g_host_profile_directory.empty()) {
    return std::wstring();
  }
  return g_host_profile_directory + L"\\debug.enabled";
}

inline std::wstring DebugLogPath() {
  if (g_host_log_directory.empty()) {
    return std::wstring();
  }
  return g_host_log_directory + L"\\debug.log";
}

inline std::wstring RuntimeLogPath() {
  if (g_host_log_directory.empty()) {
    return std::wstring();
  }
  SYSTEMTIME local{};
  ::GetLocalTime(&local);
  wchar_t name[32] = {};
  ::swprintf(name, 32, L"app-%04u%02u%02u.log", local.wYear, local.wMonth,
             local.wDay);
  return g_host_log_directory + L"\\" + name;
}

// 启动时在配置目录确定后调用一次。runtime_enabled 传当前设置值；
// debug 模式由 debug.enabled 标记文件决定，天然跨重启。
inline void ConfigureHostLog(const std::wstring& profile_directory,
                             bool runtime_enabled) {
  g_host_profile_directory = profile_directory;
  g_host_log_directory =
      profile_directory.empty() ? std::wstring() : profile_directory + L"\\Logs";
  SetRuntimeLogEnabled(runtime_enabled);
  const std::wstring marker = DebugMarkerPath();
  const bool debug =
      !marker.empty() &&
      ::GetFileAttributesW(marker.c_str()) != INVALID_FILE_ATTRIBUTES;
  g_debug_log_enabled.store(debug, std::memory_order_relaxed);
}

inline void AppendDebugLine(const char* tag, const std::string& text) {
  if (!DebugLogEnabled() || DebugLogPath().empty()) {
    return;
  }
  EnsureHostLogDirectory();
  std::string line = Narrow(HostLogTimestamp());
  line += " [PID ";
  line += std::to_string(::GetCurrentProcessId());
  line += "] [";
  line += tag;
  line += "] ";
  line += text;
  line += "\r\n";
  AppendFileLine(DebugLogPath(), line);
}

// 开启 / 关闭 Debug 模式。返回值表示操作是否成功。
//
// 开启：创建 debug.enabled（内容 "enabled"）并写一行启用记录；
// 关闭：先写停用记录，再删标记——顺序与旧版 DebugLogService 一致，
// 否则关掉后最后那行「已关闭」不会落盘。
inline bool SetDebugLogEnabled(bool enabled) {
  if (enabled) {
    if (g_host_profile_directory.empty() || DebugLogPath().empty()) {
      return false;
    }
    ::CreateDirectoryW(g_host_profile_directory.c_str(), nullptr);
    EnsureHostLogDirectory();
    HANDLE marker = ::CreateFileW(DebugMarkerPath().c_str(), GENERIC_WRITE, 0,
                                  nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL,
                                  nullptr);
    if (marker == INVALID_HANDLE_VALUE) {
      return false;
    }
    const char kEnabled[] = "enabled";
    DWORD written = 0;
    ::WriteFile(marker, kEnabled, sizeof(kEnabled) - 1, &written, nullptr);
    ::CloseHandle(marker);
    g_debug_log_enabled.store(true, std::memory_order_relaxed);
    AppendDebugLine("app", "Debug logging enabled.");
    return true;
  }

  if (DebugLogEnabled()) {
    AppendDebugLine("app", "Debug logging disabled by user.");
  }
  g_debug_log_enabled.store(false, std::memory_order_relaxed);
  const std::wstring marker = DebugMarkerPath();
  if (!marker.empty()) {
    ::DeleteFileW(marker.c_str());
  }
  return true;
}

inline bool HostLogEnabled() {
  return RuntimeLogEnabled() || DebugLogEnabled();
}

inline void AppendLogLine(const char* tag, const std::string& text) {
  if (!HostLogEnabled()) return;
  std::string tagged = "[";
  tagged += tag;
  tagged += "] ";
  tagged += text;
  AppendFileLine(L"grancypher_host.log", tagged + "\r\n");

  if (DebugLogEnabled()) {
    AppendDebugLine(tag, text);
  }
  if (RuntimeLogEnabled() && !RuntimeLogPath().empty()) {
    EnsureHostLogDirectory();
    AppendFileLine(RuntimeLogPath(),
                   Narrow(HostLogTimestamp()) + " " + tagged + "\r\n");
  }
}

inline void LogCef(const std::string& text) { AppendLogLine("cef", text); }
// CDP / 页面脚本是高详细度日志：只在「运行日志」或「Debug 模式」打开时记，
// 否则每次启动都会写几千行。
inline void LogCdp(const std::string& text) {
  if (RuntimeLogEnabled() || DebugLogEnabled()) AppendLogLine("cdp", text);
}
inline void LogApp(const std::string& text) { AppendLogLine("app", text); }
inline void LogWin(const std::string& text) { AppendLogLine("win", text); }
inline void LogPage(const std::string& text) {
  if (RuntimeLogEnabled() || DebugLogEnabled()) AppendLogLine("page", text);
}

// Evaluate diagnostic expressions only when the user has enabled logging.
template <class Message>
inline void LogIfEnabled(const char* tag, Message&& message) {
  if (HostLogEnabled()) AppendLogLine(tag, message());
}

}  // namespace grancypher

// Keep qualified calls (grancypher::LogApp(...)) valid as well.
#define LogApp(...) LogIfEnabled("app", [&]() { return (__VA_ARGS__); })
#define LogCef(...) LogIfEnabled("cef", [&]() { return (__VA_ARGS__); })
#define LogWin(...) LogIfEnabled("win", [&]() { return (__VA_ARGS__); })
#define LogCdp(...) LogIfEnabled("cdp", [&]() { return (__VA_ARGS__); })
#define LogPage(...) LogIfEnabled("page", [&]() { return (__VA_ARGS__); })

#endif  // GRANCYPHER_HOST_HOST_LOG_H_
