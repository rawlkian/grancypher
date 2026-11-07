// Copyright 2026 Grancypher. All rights reserved.
//
// 进程名伪装（以 chrome.exe 名称运行）。
//
// Windows 没有「给运行中的进程改名」的公开接口：任务管理器、加速器的
// 进程列表看到的都是映像文件的名字。所以启用时在程序目录里给当前 exe
// 建一个 chrome.exe 硬链接，再用它重新拉起自己。CEF 的 renderer / GPU /
// utility 子进程也用主 exe，因此同样显示为 chrome.exe。

#ifndef GRANCYPHER_HOST_PROCESS_DISGUISE_H_
#define GRANCYPHER_HOST_PROCESS_DISGUISE_H_

#include <string>
#include <vector>

namespace grancypher {

// 启动期的伪装处理。必须在 CEF 子进程检测之后、Qt / CEF 初始化之前调用：
// 子进程（renderer / GPU / utility）不能重新拉起自己。
//
// 返回 true 表示已经拉起替代进程，调用方应立即退出（return 0）。返回
// false 时按当前进程继续启动；|error| 非空表示伪装切换失败的原因（只写
// 日志，不阻断启动）。
bool ApplyProcessDisguiseAtStartup(const std::vector<std::string>& arguments,
                                   std::string* error);

// 当前进程的「原始」可执行文件名（不含目录）。
//
// 伪装状态下返回 chrome.exe 指向的原始文件名（例如 grancypher_qt.exe），
// 否则返回当前模块名。更新包按程序名校验和重启，必须用原始名字，否则会
// 误报「更新包缺少 chrome.exe」。取不到时返回空串。
std::wstring OriginalExecutableFileName();

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_PROCESS_DISGUISE_H_
