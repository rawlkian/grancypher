// Copyright 2026 Grancypher. All rights reserved.

#include "kernel_command_line.h"

#include <cstddef>
#include <utility>

#include "grancypher/core/url_check.h"

namespace grancypher {
namespace {

std::string Join(const std::vector<std::string>& parts) {
  std::string out;
  for (size_t i = 0; i < parts.size(); ++i) {
    if (i != 0) {
      out += ',';
    }
    out += parts[i];
  }
  return out;
}

}  // namespace

// ---------------------------------------------------------------------------
// KernelPaths
// ---------------------------------------------------------------------------

// static
KernelPaths KernelPaths::ForProfile(const base::FilePath& cookies_directory,
                                    const base::FilePath& cache_directory) {
  KernelPaths paths;
  paths.user_data_dir =
      cookies_directory.Append(FILE_PATH_LITERAL("EBWebView"));
  paths.cache_dir = cache_directory;
  return paths;
}

// ---------------------------------------------------------------------------
// SwitchList
// ---------------------------------------------------------------------------

void SwitchList::Add(std::string text) {
  if (!text.empty()) {
    switches_.push_back(std::move(text));
  }
}

void SwitchList::DisableFeature(std::string feature) {
  if (!feature.empty()) {
    disabled_features_.push_back(std::move(feature));
  }
}

void SwitchList::EnableFeature(std::string feature) {
  if (!feature.empty()) {
    enabled_features_.push_back(std::move(feature));
  }
}

std::vector<std::string> SwitchList::Build() const {
  std::vector<std::string> out = switches_;
  // 必须合并成一条：Chromium 只认最后一次出现的 --disable-features。
  if (!disabled_features_.empty()) {
    out.push_back("--disable-features=" + Join(disabled_features_));
  }
  if (!enabled_features_.empty()) {
    out.push_back("--enable-features=" + Join(enabled_features_));
  }
  return out;
}

// ---------------------------------------------------------------------------
// 命令行
// ---------------------------------------------------------------------------

std::vector<std::string> BuildKernelSwitches(const AppSettings& settings,
                                             const KernelPaths& paths,
                                             const std::string& chrome_version) {
  SwitchList list;

  // 每个配置一套独立数据目录（对应 E2：两个账户互不影响登录）。
  if (!paths.user_data_dir.empty()) {
    list.Add("--user-data-dir=" + paths.user_data_dir.AsUTF8Unsafe());
  }
  // 注意这里没有引号——旧版那对引号是给 WebView2 的解析器看的。
  if (!paths.cache_dir.empty()) {
    list.Add("--disk-cache-dir=" + paths.cache_dir.AsUTF8Unsafe());
  }

  // 扩展用 chrome.debugger 时不弹「正在调试此浏览器」提示条。
  if (settings.silent_debugger_extension_api_enabled) {
    list.Add("--silent-debugger-extension-api");
  }

  // 默认路径必须和旧版 WebView2 一样：外壳不覆盖内核的图形选择。之前按
  // 设置注入 --use-angle / --force-high-performance-gpu，A 卡用户被钉在一条
  // 坏路径上（cef_internal.log 里 eglCreateContext 失败，随后整局软件合成）。
  // 现在这些覆盖只在开发者模式下放行；软件渲染仍是显式选项，不能忽略。
  if (!settings.hardware_acceleration_enabled) {
    list.Add("--disable-gpu");
    list.Add("--disable-gpu-compositing");
  } else if (settings.developer_mode) {
    if (!settings.graphics_adapter_id.empty() ||
        settings.graphics_backend == BrowserGraphicsBackend::kDirect3D11) {
      list.Add("--use-angle=d3d11");
    } else if (settings.graphics_backend == BrowserGraphicsBackend::kOpenGL) {
      list.Add("--use-angle=gl");
    }
    if (settings.graphics_adapter_id.empty() &&
        settings.prefer_high_performance_gpu) {
      list.Add("--force-high-performance-gpu");
    }
  }

  // 代理四模式。系统模式不加任何开关，交给内核读系统代理设置；
  // 直接连接显式关掉代理；手动/PAC 的地址不合法时不传开关，而不是传一个
  // Chromium 会报错的值。
  switch (settings.proxy_mode) {
    case ProxyMode::kSystem:
      break;
    case ProxyMode::kDirect:
      list.Add("--no-proxy-server");
      break;
    case ProxyMode::kManual:
      if (IsValidProxyServer(settings.manual_proxy)) {
        list.Add("--proxy-server=" + settings.manual_proxy);
      }
      break;
    case ProxyMode::kPac:
      if (IsValidPacUrl(settings.pac_url)) {
        list.Add("--proxy-pac-url=" + settings.pac_url);
      }
      break;
  }

  const std::string user_agent =
      UserAgentForMode(settings.user_agent_mode, chrome_version);
  if (!user_agent.empty()) {
    list.Add("--user-agent=" + user_agent);
  }

  return list.Build();
}

std::vector<std::string> BuildEmbeddedSwitches() {
  return {
      "--no-first-run",
      "--no-default-browser-check",
      "--disable-background-mode",
  };
}

std::string UserAgentForMode(BrowserUserAgentMode mode,
                             const std::string& chrome_version) {
  switch (mode) {
    case BrowserUserAgentMode::kAndroidChrome:
      return "Mozilla/5.0 (Linux; Android 10; K) AppleWebKit/537.36 "
             "(KHTML, like Gecko) Chrome/" +
             chrome_version + " Mobile Safari/537.36";
    case BrowserUserAgentMode::kIosSafari:
      // 旧版写死 iOS 17.5，不跟内核版本走——iOS Safari 的版本与 Chrome 无关。
      return "Mozilla/5.0 (iPhone; CPU iPhone OS 17_5 like Mac OS X) "
             "AppleWebKit/605.1.15 (KHTML, like Gecko) Version/17.5 "
             "Mobile/15E148 Safari/604.1";
    case BrowserUserAgentMode::kDefault:
      return std::string();
  }
  return std::string();
}

}  // namespace grancypher
