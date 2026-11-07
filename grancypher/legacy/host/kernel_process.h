// Copyright 2026 Grancypher. All rights reserved.
//
// 内核进程的启动与生命周期。
//
// 这一层刻意**不依赖 base/**：只用 std + Win32。原因是它将来可能被单独
// 复用（比如做一个诊断工具），而且进程创建这块的逻辑跟 Chromium 无关，
// 引 base 进来只会让编译变重。
//
// 两个必须记住的坑：
//
//   1. CreateProcessW 收的是**一整条命令行字符串**，不是 argv 数组。
//      所以每个参数都要按 CommandLineToArgvW 的逆规则转义——含空格的
//      参数要加引号，引号本身要反斜杠转义。少这一步，路径里带空格
//      （"C:\Program Files\..."）就启动失败。core 里的
//      BuildKernelSwitches 返回的是**未加引号**的开关列表，正是为了让
//      这一层统一做转义。
//
//   2. 内核的窗口不是立刻出现的。--app 模式启动后要等几百毫秒到几秒
//      才有顶层窗口。WaitForMainWindow 用 EnumWindows 按进程 ID 轮询，
//      不要用 FindWindow 按标题找——标题会随页面加载变化。

#ifndef GC_HOST_KERNEL_PROCESS_H_
#define GC_HOST_KERNEL_PROCESS_H_

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace grancypher {

struct KernelLaunchOptions {
  // chrome.exe 的绝对路径。
  std::wstring executable;
  // 传给内核的开关，**不带引号**，由 Start() 负责转义拼接。
  // 通常来自 core 的 BuildKernelSwitches()。
  std::vector<std::string> switches;
  // 工作目录；为空则用可执行文件所在目录。
  std::wstring working_directory;
};

class KernelProcess {
 public:
  KernelProcess();
  ~KernelProcess();

  KernelProcess(const KernelProcess&) = delete;
  KernelProcess& operator=(const KernelProcess&) = delete;

  // 启动内核。失败时把原因写进 error。
  bool Start(const KernelLaunchOptions& options, std::string* error);

  // 请求退出：先试 WM_CLOSE，超时再 TerminateProcess。
  // 析构时会自动调用，所以正常路径不需要手动调。
  void Stop();

  bool IsRunning() const;

  uint32_t process_id() const { return process_id_; }
  HANDLE process_handle() const { return process_; }

  // 轮询等待内核的顶层窗口出现。超时返回 nullptr。
  // exclude_hidden=true 时跳过不可见窗口（Chromium 会创建一些隐藏的辅助窗口）。
  HWND WaitForMainWindow(int timeout_ms, bool exclude_hidden = true);

  // 把启动用的完整命令行暴露出来，方便诊断日志和单测。
  static std::wstring BuildCommandLine(const KernelLaunchOptions& options);

 private:
  void CloseHandles();

  HANDLE process_ = nullptr;
  HANDLE thread_ = nullptr;
  uint32_t process_id_ = 0;
};

// 按 CommandLineToArgvW 的规则把一个参数转义后追加到命令行。
// 单独暴露是为了能写单测——这块逻辑错一次就要排查半天。
void AppendQuotedArgument(const std::wstring& argument, std::wstring* command_line);

}  // namespace grancypher

#endif  // GC_HOST_KERNEL_PROCESS_H_
