// Copyright 2026 Grancypher. All rights reserved.
//
// 清除浏览器数据（E8）。
//
// ===========================================================================
// 为什么走 CDP，而不直接调 CEF 的接口
// ===========================================================================
//
// CEF 156 的公开头文件里只有两件现成工具：
//   CefRequestContext::ClearHttpCache()        清 HTTP 缓存
//   CefCookieManager::DeleteCookies()          清 Cookies
// 没有等价于 WebView2 `ClearBrowsingDataAsync()` 的「一把清干净」接口，
// 也没有清站点本地存储（localStorage / IndexedDB / Service Worker）的 API。
//
// 实测（2026-10-30，CEF 156，page 级 session）以下命令都能用：
//   Network.clearBrowserCache                  全 profile 磁盘 + 内存缓存
//   Network.clearBrowserCookies                全 profile Cookies
//   Storage.clearDataForOrigin(origin, "all")  某个来源的站点数据
// 所以缓存与 Cookies 跟旧版效果一致；站点数据只能按来源清——旧版的
// ClearBrowsingDataAsync() 是清全部来源，这里按「当前页面 + 游戏站点」清，
// 界面上如实写清楚，不冒充「全部来源」。
//
// 全部走 DevToolsChannel（进程内，不占端口），结果回调在 UI 线程。

#ifndef GRANCYPHER_HOST_BROWSER_DATA_H_
#define GRANCYPHER_HOST_BROWSER_DATA_H_

#include <functional>
#include <string>

namespace grancypher {

enum class BrowserDataScope {
  kCache,    // 仅磁盘 / 内存缓存
  kCookies,  // 仅 Cookies
  kAll,      // 缓存 + Cookies + 当前页面与游戏站点的站点数据
};

// 发起清除。|done| 在 UI 线程被调一次；|detail| 是给人看的中文说明
// （失败时带原因）。内核没起来时立即回调失败。
void ClearBrowserData(BrowserDataScope scope,
                      std::function<void(bool ok, const std::string& detail)> done);

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_BROWSER_DATA_H_
