// Copyright 2026 Grancypher. All rights reserved.
//
// 托管静态资源缓存的准入策略（I1/I2）。
//
// 这里是旧版 GbfResourceCachePolicy + GbfResourceCachePagePolicy 的移植：
// **只看 URL，不联网、不解析页面**。缓存只收「官方 CDN + 静态扩展名 +
// 明确版本号」的地址，其余一律交回内核。
//
// 为什么版本号是硬条件：GBF 的资源名不变、内容随版本变。没有版本段或
// 版本查询参数的地址可能被原地替换，按 URL 缓存会把旧内容永远钉住。
//
// 页面分类只认第一个路由 token（#mypage、#quest/...），不保留任务 ID、
// 编队内容、战斗细节或任何账号信息。

#ifndef GRANCYPHER_CORE_CACHE_POLICY_H_
#define GRANCYPHER_CORE_CACHE_POLICY_H_

#include <cstdint>
#include <string>

namespace grancypher {

// 一个 https 绝对地址拆出来的各段。只做缓存策略需要的部分，不是通用
// URL 解析器；格式不合法时 ParseCacheUrl 返回 false。
struct CacheUrlParts {
  std::string scheme;    // 小写，例如 "https"
  std::string userinfo;  // "@" 之前的部分，可能为空
  std::string host;      // 小写主机名
  int port = 0;          // 0 表示未写端口；写了就是 1..65535
  std::string path;      // 以 '/' 开头；没有路径时为空
  std::string query;     // 不含 '?'
  std::string fragment;  // 不含 '#'
  bool default_port = true;  // 未写端口或 443
};

// 解析绝对 URL。空白 / 控制字符 / 非法端口一律失败。
bool ParseCacheUrl(const std::string& url, CacheUrlParts* parts);

// URL 路径最后一段的扩展名（含点，小写）；没有扩展名时为空。
std::string CachePathExtension(const std::string& path);

// 官方静态资源地址。规则与旧版逐条一致：
//   https + prd-game-a[0-2]-granbluefantasy.akamaized.net（或 -steam）
//   + assets/ 或 assets_en/
//   + 静态扩展名白名单
//   + 路径里有 >=6 位数字版本段，或查询串是安全版本参数
bool IsCacheableResourceUrl(const std::string& url);

struct CacheResourceDescriptor {
  std::string category;  // image / script / style / font / audio / video / data / other
  std::string version;   // "123456" 或 "query:..." 或 "unknown"
};

// 分类与版本。|content_type| 只在扩展名判断不出图片时兜底。
CacheResourceDescriptor DescribeCacheResource(
    const std::string& url,
    const std::string& content_type = std::string());

// 页面类别。名字用于持久化与统计显示，必须稳定。
enum class CachePageCategory {
  kNone,       // 不是游戏页面 / 尚未导航
  kBlocked,    // 游戏页面，但不是可学习的四类（战斗、抽卡、商店……）
  kHome,
  kQuest,
  kParty,
  kInventory,
};

bool IsLearnablePage(CachePageCategory category);
std::string CachePageCategoryName(CachePageCategory category);
CachePageCategory CachePageCategoryFromName(const std::string& name);

// 只认 https、默认端口、游戏站点。旧版同样检查默认端口。
bool IsGameDocumentUrl(const std::string& url);

// 主页 / 任务 / 编队 / 资源列表；其余游戏页返回 kBlocked。
CachePageCategory ClassifyGamePage(const std::string& url);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_CACHE_POLICY_H_
