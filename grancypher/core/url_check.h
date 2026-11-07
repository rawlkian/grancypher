// Copyright 2026 Grancypher. All rights reserved.
//
// URL 校验。代理地址（H1）和书签地址（C1）都要用，抽出来免得两处各写一份、
// 日后悄悄漂移。
//
// 为什么不直接用 GURL：旧版是 .NET，`Uri.TryCreate` 对 `socks5://` 这类
// 非标准 scheme 也能正常解析出 Host；而 GURL 会把非标准 scheme 的整串塞进
// path、host() 是空的。照 GURL 写，用户的 SOCKS 代理会被判成非法、
// 静默失效。所以这里手写 scheme://authority 的拆分，对齐 .NET 语义。

#ifndef GRANCYPHER_CORE_URL_CHECK_H_
#define GRANCYPHER_CORE_URL_CHECK_H_

#include <string>

namespace grancypher {

// 拆 "scheme://[userinfo@]host[:port][/path]..."。
// 成功时写 |scheme|（已转小写）与 |host|（IPv6 字面量去掉方括号）。
// 空白、控制字符、缺 scheme、空 host 一律失败。
bool ParseSchemeAndHost(const std::string& value,
                        std::string* scheme,
                        std::string* host);

// 手动代理：http / https / socks4 / socks5。
bool IsValidProxyServer(const std::string& value);

// PAC 地址：只接受 http / https。
bool IsValidPacUrl(const std::string& value);

// 书签地址：必须是 http / https 绝对地址。
// 对应旧版 `Uri.TryCreate(url, UriKind.Absolute, out var uri) &&
// uri.Scheme is "http" or "https"`。
bool IsHttpUrl(const std::string& value);

// Upgrade only Mobage's exact legacy origin; preserve signed URL bytes.
// Empty means no rewrite (including explicit ports and credentials).
std::string SecureMobageNavigationUrl(const std::string& value);

}  // namespace grancypher

#endif  // GRANCYPHER_CORE_URL_CHECK_H_
