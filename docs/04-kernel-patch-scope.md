# 必须改内核的地方（以及不改的地方）

> **2026-10-27 第二次修订。** 初版结论「扩展加载必须改内核」是**错的**，已推翻。
> 错误原因：把「`--load-extension` 命令行开关被移除」等同于「Chromium 不能加载扩展」。
> 这两件事完全不同——前者是给自动化工具用的静默注入开关，后者是浏览器自身的扩展子系统。
> 用户当场指出「Vivaldi 那些浏览器怎么加载的」，纠正了这个判断。
>
> **最终结论：0 条必须改内核。** 预编译 Chromium 就够用，不需要自编译。

## 结论

逐条核对 12 模块 70+ 条功能后：

| 分类 | 条数 |
| --- | --- |
| 完全不用改内核 | **约 70 条（全部）** |
| 必须改内核 | **0 条** |
| 待实测确认 | 2 条（`chrome.sidePanel` 宿主、`chrome.debugger`） |

底层逻辑：**WebView2 的能力是完整 Chromium 的子集**。旧版在 WebView2 上被逼出来的
那些 monkey-patch，在完整 Chromium 上大多可以直接删掉——这才是「解放插件适配工作」
的真正含义。**换内核的价值不在于改内核，而在于不再受 WebView2 的能力限制。**

## 1. 扩展加载：三条原生路径，都不需要改内核

### 先澄清一个混淆

| 概念 | 状态 |
| --- | --- |
| 浏览器自身的扩展安装（开发者模式加载解压目录、商店安装、拖拽 `.crx`、企业策略） | **完全正常** |
| `--load-extension=<dir>` 命令行开关 | Chrome 137 移除，142+ 连绕过开关也失效 |

被移除的是**给自动化工具用的静默注入开关**（恶意软件滥用：不改用户设置就能装扩展）。
浏览器自身的扩展子系统毫发无损——否则 Vivaldi、Brave、Edge、Opera 全都得死。

### 路径一：CDP `Extensions.loadUnpacked`（推荐）

Chromium DevTools Protocol 有完整的 `Extensions` 域，其中：

```
Extensions.loadUnpacked
  Installs an unpacked extension from the filesystem
  similar to --load-extension CLI flags.
  Returns extension ID once the extension has been installed.

  参数: path (string, 绝对路径), enableInIncognito (boolean)
  返回: id (string)
```

官方描述里直接写了「similar to --load-extension CLI flags」——它就是那个开关的替代品。

需要的启动参数：

```
--remote-debugging-pipe          # 或 --remote-debugging-port=<port>
--enable-unsafe-extension-debugging
```

这不是野路子：Mozilla 的官方工具 `web-ext run --target=chromium` 就是这么给 Chromium
装扩展的。2026-10 的实测文章（Chrome 143 时代）仍在用这套参数。

**对我们的成本为零**——外壳本来就要连 CDP 做进程外控制（窗口尺寸、页面裁切、静音、
导航），装扩展只是多调一条命令。

同域还有：`getExtensions`、`uninstall`、`triggerAction`、
`getStorageItems` / `setStorageItems` / `clearStorageItems`（`session`/`local`/`sync`/`managed`）。

后四个尤其有用——旧版 `ExtensionActionStateScript.cs` 和 `ExtensionManifestPolicy.cs`
里费劲用 JS 去读写 `chrome.storage.session`，现在可以从外壳直接读写。

### 路径二：注册表企业策略

Chromium 品牌读 `HKCU\SOFTWARE\Policies\Chromium\`（不是 `Policies\Google\Chrome`）：

```
ExtensionInstallForcelist   REG_SZ   <extension_id>;https://...
ExtensionSettings           REG_SZ   {"<id>":{"installation_mode":"force_installed",...}}
ExtensionInstallAllowlist / ExtensionInstallBlocklist
```

优点：不依赖 CDP，进程启动前就生效，重启后保持。
缺点：只能装 crx/商店扩展，不能装解压目录（解压目录得配合 `--enable-unsafe-extension-debugging`）。

### 路径三：直接写 `Preferences`

`<user-data-dir>/Default/Preferences` 的 `extensions.settings.<id>` 节点。
旧版就是自己维护 `BrowserExtensions` 列表（`settings.json` 里），新版可以把它翻译成
Preferences 节点写进去。缺点：Chromium 可能校验签名/HMAC，解压扩展更稳的是路径一。

### 结论

**扩展加载不需要改内核。** 用路径一（CDP），外壳已经连着 CDP，零额外成本。

## 2. 不用改内核的部分（全部约 70 条）

| 功能域 | 条目 | 实现手段 |
| --- | --- | --- |
| 无边框 / 置顶 / 透明度 / 全屏 / 老板键 | A1、A3、A4、A5、A6 | 外壳 Win32：`WS_POPUP`、`SetWindowPos`、`SetLayeredWindowAttributes`、`RegisterHotKey` |
| 窗口位置记忆与跨屏 clamp | A2 | 外壳 + `core`（纯逻辑，树外可写可测） |
| 页面裁切、Size 适配、手动适配 | A8、A9、A10 | **JS 注入**（旧版 `PageCustomizationService` 就是这么做的） |
| 登录弹窗扩宽 | A11 | CDP 事件 + JS |
| 双视图分屏 | A12 | 两个 CDP target |
| 隐藏滚动条 / 静音 | A13、A14 | `--hide-scrollbars` / CDP `Page.setMuted` |
| 侧栏全部 | B1–B8 | 外壳 UI |
| 书签全部 | C1–C10 | `core/bookmark_store`（**已完成，30 条单测**） |
| 快捷键全部 | D1–D6 | 外壳低级钩子 + JS |
| 配置与账户 | E1–E9 | `core/app_settings` + `core/profile_manager`（**已完成**） |
| 扩展 | F1–F6 | CDP `Extensions.loadUnpacked` + 注册表策略 |
| 用户脚本 | G1–G5 | CDP `Page.addScriptToEvaluateOnNewDocument` |
| 代理 / UA / 图形后端 | H1–H3 | 命令行 flag（**`core/kernel_command_line` 已实现**） |
| 缓存 | I1–I9 | `--disk-cache-dir` + CDP `Network.setCacheDisabled` + `Page.reload(ignoreCache)` |
| 外观 / 材质 / Mica / 多语言 | J1–J5 | Win32 `DwmSetWindowAttribute` + 外壳资源 |
| 更新 | K1–K4 | 外壳自研 |
| 诊断日志 | L1–L3 | 外壳 |

## 3. 待实测确认的两条

### 3.1 `chrome.debugger`

完整 Chromium 原生支持（`extensions/browser/api/debugger/`）。旧版需要
`TarouSilentDebuggerScript.cs` 是因为 WebView2 不暴露。**预计可直接删掉这个补丁**，
待实测。

### 3.2 `chrome.sidePanel`

Chrome UI 层功能。扩展调 `chrome.sidePanel.open()` 时，Chromium 会去开浏览器自己的
侧边栏——我们的外壳不是 `chrome/` 层，可能无声失败。

退路（都不改内核）：外壳监听扩展消息，自己开面板；或继续用 JS 替换
（旧版 `ExtensionManifestPolicy.cs:319` 的做法）。

## 4. 可选优化（改了更好，不改也能跑）

| 条目 | 现状 | 收益 | 建议 |
| --- | --- | --- | --- |
| A8/A9/A10 裁切与适配 | JS 注入 | 免注入、响应更快 | **不改**，JS 版能跑就先跑 |
| I1 静态资源缓存 | 内核原生 HTTP 缓存 | 跨版本共享、按 URL 规则缓存 | P1 再评估 |
| L3 逐像素异形 | 外壳 layered window | 需要 OSR 接口 | 先做 L1/L2 |

## 5. 对路线的影响（重大简化）

| 项 | 修订前 | **修订后** |
| --- | --- | --- |
| 是否必须自编译 Chromium | 是 | **否** |
| 内核补丁量 | 10~30 行 | **0 行** |
| VS 2022 + 32 GB 内存 | 必需 | **不必要**（除非将来要做 OSR 类优化） |
| googlesource / CIPD 访问 | 硬障碍 | **不再是障碍** |
| 用预编译 Chromium | 过渡方案 | **正式方案** |

原计划的三条硬障碍（无 VS、内存不足、源码通道不通）**全部消失**。项目可以直接用
官方预编译 Chromium 推进，开发周期从「先搭几小时编译环境」变成「立刻写外壳」。

## 6. 唯一保留的自编译理由

如果将来确实需要下面这些，才回头考虑自编译：

- **L3 逐像素异形**：需要内核支持离屏渲染（OSR）把画面交给外壳合成。
  但先做 L1/L2 已经能覆盖旧版的异形程度。
- **深度自定义缓存**：需要 patch `URLLoaderFactory`。

在此之前，**不需要源码，不需要 VS，不需要 32 GB 内存。**
