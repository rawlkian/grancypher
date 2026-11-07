// Copyright 2026 Grancypher. All rights reserved.

#include "grancypher/host/kernel_process.h"

#include <algorithm>

namespace grancypher {

namespace {

std::wstring Utf8ToWide(const std::string& text) {
  if (text.empty()) {
    return std::wstring();
  }
  const int size = ::MultiByteToWideChar(CP_UTF8, 0, text.data(),
                                         static_cast<int>(text.size()),
                                         nullptr, 0);
  std::wstring out(static_cast<size_t>(size), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                        out.data(), size);
  return out;
}

std::wstring DirectoryOf(const std::wstring& path) {
  const size_t pos = path.find_last_of(L"\\/");
  return pos == std::wstring::npos ? std::wstring() : path.substr(0, pos);
}

// 内核进程创建后还没退出的状态检查。
bool ProcessStillAlive(HANDLE process) {
  if (process == nullptr) {
    return false;
  }
  return ::WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
}

struct FindWindowContext {
  DWORD process_id = 0;
  bool exclude_hidden = true;
  HWND result = nullptr;
};

BOOL CALLBACK FindWindowProc(HWND window, LPARAM param) {
  auto* context = reinterpret_cast<FindWindowContext*>(param);

  DWORD owner_pid = 0;
  ::GetWindowThreadProcessId(window, &owner_pid);
  if (owner_pid != context->process_id) {
    return TRUE;
  }
  if (::GetWindow(window, GW_OWNER) != nullptr) {
    return TRUE;  // 附属窗口，跳过
  }
  if (context->exclude_hidden && !::IsWindowVisible(window)) {
    return TRUE;
  }
  // 只要带标题的顶层窗口：Chromium 会创建若干无标题的辅助 HWND。
  if (::GetWindowTextLengthW(window) == 0) {
    return TRUE;
  }
  context->result = window;
  return FALSE;  // 找到了，停止枚举
}

}  // namespace

// ---------------------------------------------------------------------------
// 命令行转义
// ---------------------------------------------------------------------------

void AppendQuotedArgument(const std::wstring& argument,
                          std::wstring* command_line) {
  if (!command_line->empty()) {
    command_line->push_back(L' ');
  }

  // 不需要引号时原样追加。
  if (argument.find_first_of(L" \t\"") == std::wstring::npos) {
    command_line->append(argument);
    return;
  }

  command_line->push_back(L'"');
  size_t backslashes = 0;
  for (const wchar_t c : argument) {
    if (c == L'\\') {
      ++backslashes;
      continue;
    }
    if (c == L'"') {
      // 引号前的反斜杠要加倍，再补一个转义引号。
      command_line->append(backslashes * 2 + 1, L'\\');
      command_line->push_back(L'"');
      backslashes = 0;
      continue;
    }
    command_line->append(backslashes, L'\\');
    backslashes = 0;
    command_line->push_back(c);
  }
  // 收尾：末尾的反斜杠要加倍，否则会把闭合引号转义掉。
  command_line->append(backslashes * 2, L'\\');
  command_line->push_back(L'"');
}

std::wstring KernelProcess::BuildCommandLine(
    const KernelLaunchOptions& options) {
  std::wstring command_line;
  AppendQuotedArgument(options.executable, &command_line);
  for (const std::string& item : options.switches) {
    AppendQuotedArgument(Utf8ToWide(item), &command_line);
  }
  return command_line;
}

// ---------------------------------------------------------------------------
// 生命周期
// ---------------------------------------------------------------------------

KernelProcess::KernelProcess() = default;

KernelProcess::~KernelProcess() {
  Stop();
  CloseHandles();
}

bool KernelProcess::Start(const KernelLaunchOptions& options,
                          std::string* error) {
  if (process_ != nullptr) {
    if (error) {
      *error = "内核已经在运行。";
    }
    return false;
  }
  if (options.executable.empty()) {
    if (error) {
      *error = "没有指定内核可执行文件路径。";
    }
    return false;
  }

  std::wstring command_line = BuildCommandLine(options);

  std::wstring working_directory = options.working_directory;
  if (working_directory.empty()) {
    working_directory = DirectoryOf(options.executable);
  }

  STARTUPINFOW startup = {};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION info = {};

  // CreateProcessW 需要可写的命令行缓冲区。
  std::wstring mutable_command_line = command_line;
  const BOOL ok = ::CreateProcessW(
      options.executable.c_str(), mutable_command_line.data(),
      /*lpProcessAttributes=*/nullptr, /*lpThreadAttributes=*/nullptr,
      /*bInheritHandles=*/FALSE,
      /*dwCreationFlags=*/0,
      /*lpEnvironment=*/nullptr,
      working_directory.empty() ? nullptr : working_directory.c_str(),
      &startup, &info);

  if (!ok) {
    if (error) {
      *error = "启动内核失败（GetLastError=" +
               std::to_string(::GetLastError()) + "）：命令行=" +
               std::string(command_line.begin(), command_line.end());
    }
    return false;
  }

  process_ = info.hProcess;
  thread_ = info.hThread;
  process_id_ = info.dwProcessId;
  return true;
}

void KernelProcess::Stop() {
  if (process_ == nullptr) {
    return;
  }
  if (!ProcessStillAlive(process_)) {
    return;
  }

  // 先礼后兵：给内核一个正常退出的机会，让它把缓存和配置刷盘。
  const HWND window = WaitForMainWindow(0, /*exclude_hidden=*/false);
  if (window != nullptr) {
    ::PostMessageW(window, WM_CLOSE, 0, 0);
  }
  if (::WaitForSingleObject(process_, 5000) == WAIT_TIMEOUT) {
    ::TerminateProcess(process_, 0);
    ::WaitForSingleObject(process_, 2000);
  }
}

bool KernelProcess::IsRunning() const {
  return ProcessStillAlive(process_);
}

HWND KernelProcess::WaitForMainWindow(int timeout_ms, bool exclude_hidden) {
  if (process_ == nullptr) {
    return nullptr;
  }
  const ULONGLONG deadline = ::GetTickCount64() +
                             static_cast<ULONGLONG>(timeout_ms < 0 ? 0 : timeout_ms);
  while (true) {
    FindWindowContext context;
    context.process_id = process_id_;
    context.exclude_hidden = exclude_hidden;
    ::EnumWindows(&FindWindowProc, reinterpret_cast<LPARAM>(&context));
    if (context.result != nullptr) {
      return context.result;
    }
    if (::GetTickCount64() >= deadline) {
      return nullptr;
    }
    if (!ProcessStillAlive(process_)) {
      return nullptr;  // 进程已经死了，不用再等
    }
    ::Sleep(50);
  }
}

void KernelProcess::CloseHandles() {
  if (thread_ != nullptr) {
    ::CloseHandle(thread_);
    thread_ = nullptr;
  }
  if (process_ != nullptr) {
    ::CloseHandle(process_);
    process_ = nullptr;
  }
  process_id_ = 0;
}

}  // namespace grancypher
