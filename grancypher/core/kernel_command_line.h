// Copyright 2026 Grancypher. All rights reserved.
//
// 内核命令行组装。对应旧版：
//   Services/BrowserEnvironmentService.cs  CreateBrowserArguments
//   Services/BrowserUserAgentService.cs    Apply
//
// 外壳与内核之间只有两样硬契约：命令行开关、CDP。这个文件是前者。
//
// 从 WebView2 换到自编译 Chromium，有三处不能照抄：
//
//   1. **引号要拿掉。** 旧版把参数拼成一整串交给 WebView2 的
//      AdditionalBrowserArguments，所以 --disk-cache-dir="{path}" 里带引号
//      （由 WebView2 的解析器剥掉）。新版是真 argv 数组，引号会变成路径的
//      一部分，缓存目录就建到奇怪的地方去了。
//
//   2. **--allowlisted-extension-id 要删掉。** 那是 WebView2 特有的白名单：
//      不白名单就不让扩展用 chrome.debugger。完整 Chromium 里 chrome.debugger
//      是原生能力，只要 manifest 声明了 debugger 权限即可——这正是换内核要
//      解放的那部分工作量（太郎不用再改 background.js）。
//
//   3. **--disable-features 必须合并成一条。** Chromium 读这个开关只取最后
//      一次出现的值，分两条写会互相覆盖。旧版只有一条所以没暴露问题，新版
//      还会加别的 feature 开关，必须先在 SwitchList 里攒起来再合并。

#ifndef GRANCYPHER_CORE_KERNEL_COMMAND_LINE_H_
#define GRANCYPHER_CORE_KERNEL_COMMAND_LINE_H_

#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "grancypher/core/app_settings.h"

namespace grancypher {

// 内核需要的两个数据目录。对应旧版
// CoreWebView2Environment.CreateWithOptionsAsync(userDataFolder) + --disk-cache-dir。
struct KernelPaths {
  base::FilePath user_data_dir;
  base::FilePath cache_dir;

  // 由配置的 Cookies 目录推出内核数据目录。
  //
  // WebView2 的 user data folder 里真正当 Chromium user-data-dir 用的是
  // 再下面一层的 EBWebView。直接指到那一层，磁盘布局与旧版逐字节一致，
  // 升级后 Cookie / LocalStorage / IndexedDB 全部沿用——用户不用重新登录。
  // 指到上一层的话 Chromium 会另建一套 Default/，登录状态就断了。
  static KernelPaths ForProfile(const base::FilePath& cookies_directory,
                                const base::FilePath& cache_directory);
};

// 攒开关的小工具。存在的唯一理由是把同名的 feature 开关合并成一条。
class SwitchList {
 public:
  // |text| 为空时忽略（对应旧版 .Where(x => x.Length > 0)）。
  void Add(std::string text);
  void DisableFeature(std::string feature);
  void EnableFeature(std::string feature);

  // 顺序：先按加入顺序输出普通开关，再把合并后的 feature 开关追加在末尾。
  // Chromium 不关心顺序，这里只保证输出稳定、可比对。
  std::vector<std::string> Build() const;

 private:
  std::vector<std::string> switches_;
  std::vector<std::string> disabled_features_;
  std::vector<std::string> enabled_features_;
};

// 按设置生成内核命令行。|chrome_version| 形如 "140.0.7339.80"，
// 只用于拼 UA，取 version_info::GetVersionNumber() 即可。
std::vector<std::string> BuildKernelSwitches(const AppSettings& settings,
                                             const KernelPaths& paths,
                                             const std::string& chrome_version);

// 内嵌 Chromium 需要、而 WebView2 时代由运行时隐式兜住的最小集合。
// 这三条都不是"功能"，而是"别把嵌入式程序当成日常浏览器"：
//   --no-first-run / --no-default-browser-check  不弹首次运行向导与默认浏览器提示
//   --disable-background-mode                    窗口关掉就退，不驻留后台
// S1 验证时如果还冒出别的浏览器化行为，往这里加。
std::vector<std::string> BuildEmbeddedSwitches();

// 对应旧版 BrowserUserAgentService.Apply。kDefault 返回空串（沿用原生身份）。
// 旧版是逐个 WebView 设 Settings.UserAgent；新版走进程级 --user-agent。
// 若以后需要同进程内不同 UA，改用 CDP Emulation.setUserAgentOverride。
std::string UserAgentForMode(BrowserUserAgentMode mode,
                             const std::string& chrome_version);

// 代理串校验见 url_check.h（IsValidProxyServer / IsValidPacUrl）。

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_KERNEL_COMMAND_LINE_H_
