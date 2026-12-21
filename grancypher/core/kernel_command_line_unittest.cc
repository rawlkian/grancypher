// Copyright 2026 Grancypher. All rights reserved.
//
// kernel_command_line 单测。
//
// 命令行是外壳与内核之间唯一的硬契约，写错的表现都很隐蔽：
// 引号多一个 → 缓存目录建到奇怪的地方；--disable-features 分两条写 →
// 后一条静默覆盖前一条；socks5 被判非法 → 代理默默失效。所以这里逐条钉住。

#include "grancypher/core/kernel_command_line.h"

#include <algorithm>
#include <string>
#include <vector>

#include "base/files/file_path.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace grancypher {
namespace {

constexpr char kVersion[] = "140.0.7339.80";

bool HasSwitch(const std::vector<std::string>& switches,
               const std::string& expected) {
  return std::find(switches.begin(), switches.end(), expected) !=
         switches.end();
}

size_t CountWithPrefix(const std::vector<std::string>& switches,
                       const std::string& prefix) {
  size_t count = 0;
  for (const std::string& value : switches) {
    if (value.rfind(prefix, 0) == 0) {
      ++count;
    }
  }
  return count;
}

std::string FindWithPrefix(const std::vector<std::string>& switches,
                           const std::string& prefix) {
  for (const std::string& value : switches) {
    if (value.rfind(prefix, 0) == 0) {
      return value;
    }
  }
  return std::string();
}

// 用反斜杠：真实路径来自 %LOCALAPPDATA%，全是反斜杠。写成正斜杠会踩到
// FilePath::Append 的一个真实行为——它只在末尾「不是分隔符」时补上平台
// 分隔符（Windows 是 '\'），所以 "C:/a" 追加 "b" 得到的是 "C:/a\b"，
// 正斜杠不会自动传播。测试里用正斜杠等于在测一个生产环境不存在的输入。
KernelPaths SamplePaths() {
  return KernelPaths::ForProfile(
      base::FilePath(FILE_PATH_LITERAL("C:\\d\\Profiles\\Default\\WebView2")),
      base::FilePath(FILE_PATH_LITERAL("C:\\d\\Cache")));
}

AppSettings QuietSettings() {
  // 关掉所有默认会加开关的项，方便逐条只测一个变量。
  AppSettings settings;
  settings.silent_debugger_extension_api_enabled = false;
  settings.graphics_backend = BrowserGraphicsBackend::kDefault;
  settings.proxy_mode = ProxyMode::kSystem;
  settings.user_agent_mode = BrowserUserAgentMode::kDefault;
  return settings;
}

// ---------------------------------------------------------------------------
// 数据目录
// ---------------------------------------------------------------------------

TEST(KernelPathsTest, PointsAtWebView2InnerDirectory) {
  const KernelPaths paths = KernelPaths::ForProfile(
      base::FilePath(FILE_PATH_LITERAL("C:\\d\\Profiles\\Default\\WebView2")),
      base::FilePath(FILE_PATH_LITERAL("C:\\d\\Cache")));
  // 必须指到 EBWebView 这一层：它才是 WebView2 里真正的 Chromium
  // user-data-dir。指到上一层，Chromium 会另建 Default/，登录状态就断了。
  EXPECT_EQ("C:\\d\\Profiles\\Default\\WebView2\\EBWebView",
            paths.user_data_dir.AsUTF8Unsafe());
  EXPECT_EQ("C:\\d\\Cache", paths.cache_dir.AsUTF8Unsafe());
}

// ---------------------------------------------------------------------------
// SwitchList
// ---------------------------------------------------------------------------

TEST(SwitchListTest, MergesFeaturesIntoOneSwitch) {
  SwitchList list;
  list.DisableFeature("ConsumeCodeCacheOffThread");
  list.DisableFeature("Translate");
  list.EnableFeature("SomeFeature");
  const std::vector<std::string> built = list.Build();

  // 分两条写会被 Chromium 的「只取最后一次」静默覆盖。
  EXPECT_EQ(1u, CountWithPrefix(built, "--disable-features="));
  EXPECT_EQ(1u, CountWithPrefix(built, "--enable-features="));
  EXPECT_TRUE(HasSwitch(built, "--disable-features=ConsumeCodeCacheOffThread,Translate"));
  EXPECT_TRUE(HasSwitch(built, "--enable-features=SomeFeature"));
}

TEST(SwitchListTest, IgnoresEmptyEntries) {
  SwitchList list;
  list.Add("");
  list.DisableFeature("");
  EXPECT_TRUE(list.Build().empty());
}

TEST(SwitchListTest, KeepsInsertionOrder) {
  SwitchList list;
  list.Add("--a=1");
  list.Add("--b=2");
  const std::vector<std::string> built = list.Build();
  ASSERT_EQ(2u, built.size());
  EXPECT_EQ("--a=1", built[0]);
  EXPECT_EQ("--b=2", built[1]);
}

// ---------------------------------------------------------------------------
// 数据目录开关
// ---------------------------------------------------------------------------

TEST(KernelCommandLineTest, EmitsDataDirectorySwitchesWithoutQuotes) {
  const std::vector<std::string> switches =
      BuildKernelSwitches(QuietSettings(), SamplePaths(), kVersion);

  EXPECT_TRUE(HasSwitch(
      switches,
      "--user-data-dir=C:\\d\\Profiles\\Default\\WebView2\\EBWebView"));
  // 旧版写的是 --disk-cache-dir="{path}"，那对引号是给 WebView2 的解析器看的。
  // 真 argv 数组里带引号会变成路径的一部分。
  EXPECT_TRUE(HasSwitch(switches, "--disk-cache-dir=C:\\d\\Cache"));
  for (const std::string& value : switches) {
    EXPECT_EQ(std::string::npos, value.find('"')) << value;
  }
}

TEST(KernelCommandLineTest, OmitsEmptyDirectories) {
  const std::vector<std::string> switches =
      BuildKernelSwitches(QuietSettings(), KernelPaths(), kVersion);
  EXPECT_EQ(0u, CountWithPrefix(switches, "--user-data-dir="));
  EXPECT_EQ(0u, CountWithPrefix(switches, "--disk-cache-dir="));
}

// ---------------------------------------------------------------------------
// WebView2 专属开关必须消失
// ---------------------------------------------------------------------------

TEST(KernelCommandLineTest, DropsWebView2OnlyAllowlist) {
  const std::vector<std::string> switches =
      BuildKernelSwitches(QuietSettings(), SamplePaths(), kVersion);
  // 旧版靠 --allowlisted-extension-id 才让扩展用上 chrome.debugger。
  // 完整 Chromium 里 chrome.debugger 是原生能力，这个白名单不再需要——
  // 太郎的 background.js 也因此不用再被改写。
  EXPECT_EQ(0u, CountWithPrefix(switches, "--allowlisted-extension-id="));
}

// ---------------------------------------------------------------------------
// 代理四模式
// ---------------------------------------------------------------------------

TEST(KernelCommandLineTest, SystemProxyEmitsNothing) {
  AppSettings settings = QuietSettings();
  settings.proxy_mode = ProxyMode::kSystem;
  const std::vector<std::string> switches =
      BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_TRUE(FindWithPrefix(switches, "--proxy").empty());
  EXPECT_TRUE(FindWithPrefix(switches, "--no-proxy").empty());
}

TEST(KernelCommandLineTest, DirectProxyDisablesProxy) {
  AppSettings settings = QuietSettings();
  settings.proxy_mode = ProxyMode::kDirect;
  settings.manual_proxy = "http://127.0.0.1:7890";
  settings.pac_url = "http://127.0.0.1:8123/proxy.pac";
  const std::vector<std::string> switches =
      BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_TRUE(HasSwitch(switches, "--no-proxy-server"));
  EXPECT_TRUE(FindWithPrefix(switches, "--proxy-server=").empty());
  EXPECT_TRUE(FindWithPrefix(switches, "--proxy-pac-url=").empty());
}

TEST(KernelCommandLineTest, ManualProxyAcceptsAllSupportedSchemes) {
  for (const char* value : {"http://127.0.0.1:7890", "https://proxy.local:443",
                            "socks4://10.0.0.1:1080", "socks5://10.0.0.1:1080",
                            "socks5://user:pass@10.0.0.1:1080"}) {
    AppSettings settings = QuietSettings();
    settings.proxy_mode = ProxyMode::kManual;
    settings.manual_proxy = value;
    const std::vector<std::string> switches =
        BuildKernelSwitches(settings, SamplePaths(), kVersion);
    EXPECT_TRUE(HasSwitch(switches, std::string("--proxy-server=") + value))
        << value;
  }
}

TEST(KernelCommandLineTest, InvalidManualProxyFallsBackToSystem) {
  for (const char* value : {"", "127.0.0.1:7890", "ftp://x:1",
                            "http://", "http://a b:1", "://x"}) {
    AppSettings settings = QuietSettings();
    settings.proxy_mode = ProxyMode::kManual;
    settings.manual_proxy = value;
    const std::vector<std::string> switches =
        BuildKernelSwitches(settings, SamplePaths(), kVersion);
    // 不合法就不传任何代理开关（等于系统代理），而不是传一个内核会拒的值。
    EXPECT_EQ(0u, CountWithPrefix(switches, "--proxy-server=")) << value;
    EXPECT_EQ(0u, CountWithPrefix(switches, "--no-proxy-server")) << value;
  }
}

TEST(KernelCommandLineTest, PacUrlOnlyAcceptsHttpSchemes) {
  AppSettings settings = QuietSettings();
  settings.proxy_mode = ProxyMode::kPac;
  settings.pac_url = "http://127.0.0.1:8123/proxy.pac";
  EXPECT_TRUE(HasSwitch(
      BuildKernelSwitches(settings, SamplePaths(), kVersion),
      "--proxy-pac-url=http://127.0.0.1:8123/proxy.pac"));

  // PAC 只认 http/https，socks5 不是合法的 PAC 地址。
  settings.pac_url = "socks5://127.0.0.1:1080";
  EXPECT_EQ(0u, CountWithPrefix(
                    BuildKernelSwitches(settings, SamplePaths(), kVersion),
                    "--proxy-pac-url="));
}

// ---------------------------------------------------------------------------
// 显卡后端
// ---------------------------------------------------------------------------

TEST(KernelCommandLineTest, HardwareAccelerationOffOverridesBackend) {
  AppSettings settings = QuietSettings();
  settings.hardware_acceleration_enabled = false;
  settings.graphics_backend = BrowserGraphicsBackend::kOpenGL;
  auto switches = BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_TRUE(HasSwitch(switches, "--disable-gpu"));
  EXPECT_TRUE(HasSwitch(switches, "--disable-gpu-compositing"));
  EXPECT_EQ(0u, CountWithPrefix(switches, "--use-angle="));

  settings.hardware_acceleration_enabled = true;
  settings.developer_mode = true;
  switches = BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_FALSE(HasSwitch(switches, "--disable-gpu"));
  EXPECT_FALSE(HasSwitch(switches, "--disable-gpu-compositing"));
  EXPECT_TRUE(HasSwitch(switches, "--use-angle=gl"));
}

TEST(KernelCommandLineTest, GraphicsBackendMapping) {
  AppSettings settings = QuietSettings();
  settings.developer_mode = true;
  settings.graphics_backend = BrowserGraphicsBackend::kDirect3D11;
  EXPECT_TRUE(HasSwitch(BuildKernelSwitches(settings, SamplePaths(), kVersion),
                        "--use-angle=d3d11"));

  settings.graphics_backend = BrowserGraphicsBackend::kOpenGL;
  EXPECT_TRUE(HasSwitch(BuildKernelSwitches(settings, SamplePaths(), kVersion),
                        "--use-angle=gl"));

  // kDefault 交给 Chromium 自己选（含硬件加速回退），不加任何开关。
  settings.graphics_backend = BrowserGraphicsBackend::kDefault;
  EXPECT_EQ(0u, CountWithPrefix(
                    BuildKernelSwitches(settings, SamplePaths(), kVersion),
                    "--use-angle="));
}

// 默认路径必须和 WebView2 一样零覆盖：存着的后端、显卡、高性能偏好都不
// 进命令行。A 卡卡顿就是这些覆盖把内核钉在坏路径上。
TEST(KernelCommandLineTest, DefaultIgnoresStoredGraphicsOverrides) {
  AppSettings settings = QuietSettings();
  settings.graphics_backend = BrowserGraphicsBackend::kOpenGL;
  settings.graphics_adapter_id = "saved-hardware-id";
  settings.prefer_high_performance_gpu = true;
  auto switches = BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_EQ(0u, CountWithPrefix(switches, "--use-angle="));
  EXPECT_FALSE(HasSwitch(switches, "--force-high-performance-gpu"));
  EXPECT_FALSE(HasSwitch(switches, "--disable-gpu"));

  // 开发者模式才重新放行这些覆盖。
  settings.developer_mode = true;
  switches = BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_TRUE(HasSwitch(switches, "--use-angle=d3d11"));
}

TEST(KernelCommandLineTest, HighPerformanceGpuOnlyInDeveloperMode) {
  AppSettings settings = QuietSettings();
  settings.prefer_high_performance_gpu = true;
  EXPECT_FALSE(HasSwitch(BuildKernelSwitches(settings, SamplePaths(), kVersion),
                        "--force-high-performance-gpu"));
  settings.developer_mode = true;
  EXPECT_TRUE(HasSwitch(BuildKernelSwitches(settings, SamplePaths(), kVersion),
                       "--force-high-performance-gpu"));
  settings.hardware_acceleration_enabled = false;
  EXPECT_FALSE(HasSwitch(BuildKernelSwitches(settings, SamplePaths(), kVersion),
                        "--force-high-performance-gpu"));
  EXPECT_TRUE(settings.prefer_high_performance_gpu);
}

TEST(KernelCommandLineTest, ExactAdapterUsesD3D11AndOverridesPreference) {
  AppSettings settings = QuietSettings();
  settings.developer_mode = true;
  settings.graphics_adapter_id = "saved-hardware-id";
  settings.prefer_high_performance_gpu = true;
  settings.graphics_backend = BrowserGraphicsBackend::kOpenGL;
  auto switches = BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_TRUE(HasSwitch(switches, "--use-angle=d3d11"));
  EXPECT_FALSE(HasSwitch(switches, "--force-high-performance-gpu"));
  settings.hardware_acceleration_enabled = false;
  switches = BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_EQ(0u, CountWithPrefix(switches, "--use-angle="));
}

// ---------------------------------------------------------------------------
// feature 开关
// ---------------------------------------------------------------------------

TEST(KernelCommandLineTest, BackgroundJsCacheUsesRuntimeDefault) {
  const auto switches =
      BuildKernelSwitches(AppSettings(), SamplePaths(), kVersion);
  for (const auto& value : switches) {
    EXPECT_EQ(std::string::npos, value.find("ConsumeCodeCacheOffThread"));
  }
}

TEST(KernelCommandLineTest, SilentDebuggerSwitchFollowsSetting) {
  AppSettings settings = QuietSettings();
  settings.silent_debugger_extension_api_enabled = true;
  EXPECT_TRUE(HasSwitch(BuildKernelSwitches(settings, SamplePaths(), kVersion),
                        "--silent-debugger-extension-api"));
  settings.silent_debugger_extension_api_enabled = false;
  EXPECT_EQ(0u, CountWithPrefix(
                    BuildKernelSwitches(settings, SamplePaths(), kVersion),
                    "--silent-debugger-extension-api"));
}

// ---------------------------------------------------------------------------
// UA
// ---------------------------------------------------------------------------

TEST(KernelCommandLineTest, DefaultUserAgentIsEmpty) {
  EXPECT_TRUE(UserAgentForMode(BrowserUserAgentMode::kDefault, kVersion).empty());
}

TEST(KernelCommandLineTest, AndroidUserAgentFollowsKernelVersion) {
  const std::string ua =
      UserAgentForMode(BrowserUserAgentMode::kAndroidChrome, kVersion);
  EXPECT_NE(std::string::npos, ua.find("Android 10; K"));
  EXPECT_NE(std::string::npos, ua.find(std::string("Chrome/") + kVersion));
  EXPECT_NE(std::string::npos, ua.find("Mobile Safari/537.36"));
}

TEST(KernelCommandLineTest, IosUserAgentIsFixed) {
  // iOS Safari 的版本与 Chrome 内核无关，旧版写死 17.5，这里也写死。
  const std::string ua =
      UserAgentForMode(BrowserUserAgentMode::kIosSafari, kVersion);
  EXPECT_NE(std::string::npos, ua.find("iPhone; CPU iPhone OS 17_5"));
  EXPECT_NE(std::string::npos, ua.find("Version/17.5"));
  EXPECT_EQ(std::string::npos, ua.find("Chrome/"));
}

TEST(KernelCommandLineTest, UserAgentReachesCommandLine) {
  AppSettings settings = QuietSettings();
  settings.user_agent_mode = BrowserUserAgentMode::kAndroidChrome;
  const std::vector<std::string> switches =
      BuildKernelSwitches(settings, SamplePaths(), kVersion);
  EXPECT_EQ(1u, CountWithPrefix(switches, "--user-agent="));
  EXPECT_NE(std::string::npos,
            FindWithPrefix(switches, "--user-agent=").find(kVersion));
}

// ---------------------------------------------------------------------------
// 内嵌开关
// ---------------------------------------------------------------------------

TEST(KernelCommandLineTest, EmbeddedSwitchesAvoidBrowserOnboarding) {
  const std::vector<std::string> switches = BuildEmbeddedSwitches();
  EXPECT_TRUE(HasSwitch(switches, "--no-first-run"));
  EXPECT_TRUE(HasSwitch(switches, "--no-default-browser-check"));
  EXPECT_TRUE(HasSwitch(switches, "--disable-background-mode"));
}

}  // namespace
}  // namespace grancypher
