# 移动 UA 登录调查（2026-10-05）

用户反馈：Switch UA PRO 切至 iOS Safari 后，Mobage 弹窗能登录，游戏能显示 FedCM 账户确认，但继续后出现 B-001-90586，偶尔进入游戏后切页返回登录。用户确认切回默认 UA 后正常。

## 已验证的事实

当前安装的 Switch UA PRO 1.0.1 的 `background.js` 中，DNR `modifyHeaders` 规则仅匹配 `main_frame`、`sub_frame`。`inject.js` 同时修改网页的 `navigator.userAgent`。这使页面、脚本和游戏接口请求可能呈现不同身份。

在 WebView2 154.0.4258.53 中，以实际扩展的不可变副本、新浏览器资料和本地 HTTP 服务验证：

| 请求或状态 | 实际扩展的 iOS 模式 | 内置 iOS UA |
|---|---|---|
| 页面 HTTP UA | iOS Safari | iOS Safari |
| navigator.userAgent | iOS Safari（重复加载后） | iOS Safari |
| fetch HTTP UA | 原生 Windows Edge | iOS Safari |
| 重复导航后的测试 Cookie | 仍随请求发送 | 仍随请求发送 |
| 同资料弹窗的测试 Cookie | 未在扩展模式单独验证 | 仍随请求发送 |

源码中主窗、双窗和网站弹窗使用同一个浏览器环境与默认资料。导航不会清除 Cookies。静态资源缓存只缓存版本化资源白名单，不缓存登录 API；禁用缓存也仅清理 DiskCache、CacheStorage。

## 修复范围

新增“设置 → 实验性功能 → 浏览器身份（UA）”：默认、Android Chrome、iOS Safari。通过 WebView2 `Settings.UserAgent` 在首次导航前设置，主窗、第二窗和弹窗一致；按账户持久化，重启生效。默认选项不写 UA 属性，保留原生身份与 Client Hints。

使用内置 UA 时应关闭 UA 切换扩展，避免扩展的请求头与脚本覆盖内置设置。推荐先测试 Android Chrome；iOS 选项用于对比，仍使用 Chromium 内核与 FedCM，不能模拟完整 Safari。

Microsoft 文档说明该属性会影响 UA，也可能清空 Client Hints 与 `navigator.userAgentData` 的值；空字符串不会恢复原生 UA。因此切换模式要求重启，并在新视图上配置，不依赖空字符串重置。

[WebView2 UserAgent 文档](https://learn.microsoft.com/en-us/dotnet/api/microsoft.web.webview2.core.corewebview2settings.useragent)

补充主窗与弹窗的登录诊断：登录相关站点的 HTTP 失败仅记录域名、状态码、资源类型；Cookie 审计仅记录排除原因与操作；FedCM 审计仅记录失败原因；非取消的网络失败记录浏览器错误码。不记录请求路径、查询串、账号、Cookie 值、令牌或响应内容。这些日志用于进一步区分服务端拒绝、网络失败、Cookie 被浏览器排除与 FedCM 失败。

## 尚不能断言

### test.4：网页弹窗接管时机修复

用户随后确认 test.3 主窗使用内置 UA，但登录弹窗仍是默认 UA。新增真实 `window.open` + `NewWindowRequested.NewWindow` + deferral 测试，在同一 Runtime 上复现：仅在弹窗初始化时设置 UA，接管后首个页面请求、navigator 与 fetch 均回到原生 UA。此前程序直接 Navigate 的同资料窗口测试没有覆盖这条路径。

修复改为在 `NewWindow` 接管之后、deferral 完成之前重新应用本次启动时的内置 UA。仍保留初始化前的设置；不通过重新加载补救，不改变 window.opener 或 Cookies。链接生产 `AttachPopup` 的真实 window.open 测试确认：首个请求、navigator、fetch 均为 iOS UA，opener 保留，服务端 302 跳转及下一页 UA 仍一致，测试 Cookie 正常发送。WinUI 原生弹窗回归检查也通过。实际 Mobage/GBF 全流程仍待用户验证。

本地测试已证实 UA 不一致及其修复，但未使用用户真实账号完成 Mobage/GBF 登录，也未验证 FedCM 浏览器内部请求是否采用同一 UA。B-001-90586 截图不能证明 Cookie 被删除；UA 不一致是已发现的问题与可能原因，尚未证明为真实游戏错误的唯一原因。

测试版验证顺序：关闭 UA 切换扩展，选择内置 Android Chrome 并重启，登录后连续切换数个页面，再打开双窗检查；之后可改内置 iOS Safari 并重启对比。若仍报错，提供该账户当天 `Logs/app-YYYYMMDD.log` 中相关失败记录，继续定位。无需清除 Cookies。
