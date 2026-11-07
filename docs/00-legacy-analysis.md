# 旧版 Grancypher 分析

> 目的：在重写前把"旧版是什么、做了什么、怎么做的"钉死，作为新架构的输入。
>
> **证据来源**（本文所有结论都可回溯）：
> 1. **源码**：`github.com/rawlkian/grancypher`（私有仓库，已克隆至 `D:\tmp\grancypher-src`，只读）—— `v0.5.6`，`src/GranblueBrowser` 109 个 `.cs` / 7 个 `.xaml` / **20,511 行 C#**
> 2. 已安装程序：`%LOCALAPPDATA%\Programs\Grancypher\`（Grancypher.dll / .exe / *.xbf / runtimeconfig）
> 3. 用户数据：`%LOCALAPPDATA%\Grancypher\{Profiles,Cache}\`（settings.json、bookmarks.json、cache-index.db）
> 4. 官方文档仓库：`github.com/rawlkian/grancypher-release`（docs/、changelog、README）
>
> 下文 §3.5 起为**代码实测结论**，不再是推断。

---

## 1. 旧版是什么

| 项 | 值 |
| --- | --- |
| 定位 | 《碧蓝幻想》(GBF) 专用 Windows 桌面浏览器，"陪伴骑空士的每一次出航" |
| 形态 | 原生桌面应用，非 Electron |
| UI | WinUI 3（Windows App SDK 2.5.1），XAML + x:Bind |
| 运行时 | .NET 10（`tfm: net10.0`） |
| 渲染 | Microsoft Edge WebView2（Evergreen Runtime） |
| 语言 | 简体中文 / 繁体中文 / English / 日本語 |
| 分发 | GitHub Releases（Setup + Portable），自带更新器 |
| 数据 | SQLite（Microsoft.Data.Sqlite）+ JSON 配置 |

一句话：**WinUI 3 原生外壳 + 两个 WebView2 视图 + 一层很重的"游戏浏览器"业务逻辑**。

---

## 2. 功能地图

### 2.1 画面与窗口
- **自动裁切**：页面加载后裁掉游戏右侧内容区、隐藏 Mobage 条；可开关。
- **Size 档位适配**：游戏底部 Size 档位变化时始终触发重新适配（不受自动裁切开关影响）。
- **双视图（Split）**：同一窗口内两个浏览器视图，主/副视图**独立缩放记忆**（50%–250%）。
- **窗口**：透明度（可切换"临时透明"）、置顶、老板键（Boss Key）、高 DPI 优化、窗口位置/尺寸记忆。
- **材质**：纯色 / Mica / Mica Alt / 亚克力 + 强度调节；未激活时是否保持材质。
- **侧栏位置**：左/右，宽度 28–68px。

### 2.2 侧栏与书签
- 侧栏三段：**书签 / 工具 / 导航**，支持 6 种上下排列、两条可拖分隔线、比例记忆、布局锁定。
- 书签栏多种形态：聚合进侧栏（Integrated）/ 顶部 / 底部 / 悬浮（Float）；图标模式、多行、宽度与缩放可调。
- 悬浮书签可拖动、可吸附、可全宽、可调透明度，吸附侧在屏幕边缘不足时自动换边。
- 图标管理：分组、预览、显示开关；隐藏即完全移除，空间不足的才落入"更多"。
- 书签支持文件夹（`IsFolder` + `ParentId`）、自定义图标（图片或文字+颜色）。

### 2.3 输入
- 键盘快捷键：主页、后退、前进、刷新、老板键、透明度增减/切换等，**同一功能可绑多组**。
- 鼠标：右键、中键、Mouse4 / Mouse5 + 修饰键组合。
- 速达（Quick Access）：右键保存当前网址，左键或快捷键跳转。
- 全局钩子级别（窗口未聚焦也响应）——推断为 Win32 低级键鼠钩子。

### 2.4 扩展与脚本
- **太郎（Tarou）**：加载本地解包 Chrome 扩展目录；窗口吸附、尺寸记忆；**战斗数据桥接**（v2，按玩家 ID 去重，实时转发）。
- **用户脚本**：`.user.js` 的增删启停、菜单命令、部分 `GM_*` 接口（含 `GM_audio`）。
- **Chrome 插件（实验）**：解包目录加载、网站权限、popup/选项页、动态图标、角标；自定义光标（CSS 注入）、读取当前配置书签、音频捕获、网页静音。
- 扩展静默调试：隐藏插件自身的调试提示。

### 2.5 网络与缓存（最重的一块）
- **代理**：系统 / 直连 / 手动 / PAC，改后需重启（创建浏览器环境时生效）。
- **GBF 静态资源缓存**：在 WebView2 原生缓存之上，自管官方 CDN 的**版本化**静态资源（图/脚本/音视频），动态接口不入缓存。
  - 无总容量上限、不淘汰历史版本；磁盘 < 2GiB 时暂停写入。
  - 写入/读取前做完整性校验，异常资源清理后回源。
  - 可选：内存热缓存（32/64/128 MiB）、资源预拉取、常用页面预热、后台下载协作式暂停（前台优先）。
  - SQLite 索引：`Cache/ManagedResources/cache-index.db`；支持统计、体检、按版本预览清理。
- **UA 覆盖**：内置浏览器身份，登录弹窗统一身份。
- **图形后端**：自动 / D3D11 / OpenGL（ANGLE）。

### 2.6 账户与数据
- 多配置（Profile）：新增、改名、设默认、批量删除；每个配置**独立 settings / bookmarks / Cookies / 窗口位置**。
- 目录可迁移；配置目录与缓存目录必须分离（不可互相包含）。
- 备份/还原：用户配置与书签**分开**备份；`--profile <名称|固定标识>` 启动指定配置。
- 清除粒度：仅缓存 / 仅 Cookies / 全部浏览器数据 / 强制刷新（保留 Cookies）。
- Debug 模式：跨重启持续写 `Logs/debug.log`。

### 2.7 更新
- 启动检查（可关）、下载 → 校验 → 二次确认安装、跳过指定版本（按账户保存）、GitHub 单通道。

---

## 3. 可观测架构

### 3.1 窗口
XAML 编译产物暴露了 5 个窗口：

| 窗口 | 职责 |
| --- | --- |
| `WelcomeWindow` | 首次运行向导 |
| `MainWindow` | 主窗口：侧栏 + 浏览器视图 + 工具区 |
| `SettingsWindow` | 独立设置窗口，左侧导航分组 |
| `ProfileManagerWindow` | 配置管理 |
| `AboutWindow` | 关于 / 更新 |

### 3.2 数据布局

```
%LOCALAPPDATA%\Grancypher\
├─ Profiles\<配置名>\settings.json      # 全量设置
│                        \bookmarks.json # 书签数组
├─ Profiles\<配置名>.location.json       # 窗口位置（配置外置，改名不影响）
├─ Cache\<配置名>\                       # WebView2 UserDataFolder
├─ Cache\ManagedResources\cache-index.db # 静态缓存索引（SQLite）
└─ .profile-locks\                       # 多实例互斥
```

### 3.3 设置模型（实测 80+ 键，节选）

```
网络     ProxyMode(Pac) / ManualProxy / PacUrl / UserAgentMode
画面     PrimaryBrowserZoom 1.3 / SecondaryBrowserZoom / AutoCropGameContentOnPageLoad
         AutoFlipDockedPanels / HidePageScrollbars / HighDpiOptimizationEnabled
窗口     WindowOpacity / LastTransparentOpacity / WindowAlwaysOnTop / Window{Width,Height,X,Y}
         ColorMode / AccentColor / SurfaceMode(Solid|Mica|MicaAlt|Acrylic) / MaterialStrength
侧栏     SidebarOnLeft / SidebarWidth / SidebarSectionOrder[3] / SidebarSectionWeights{}
         SidebarLayoutLocked / NavigationOrder[4]
书签栏   BookmarkBarMode(Integrated|...) / BookmarkFloat{Side,Display,Docked,Offset,Width,Scale}
         BookmarkEmbedded{Display,MaxRows} / BookmarkDragReorderEnabled
快捷键   BossKey/BackKey/ForwardKey/ReloadKey/HomeKey/… / ShortcutBindings[3] / BookmarkShortcuts[]
缓存     LocalCacheEnabled / MemoryCacheEnabled / MemoryCacheLimitMiB / PagePrefetchEnabled
         DependencyPrefetchEnabled / CacheDirectory / BackgroundCacheDownloadsPaused
其他     Language / HomeUrl / QuickAccessUrl / StartInSplitView / UserScripts[] / MuteGameWindows
```

> 结论：旧版的"设置"本身就是一个**产品级配置模型**，重写时它是必须逐项对齐的资产（也是最好的验收清单）。

### 3.4 书签模型

```json
{ "Id": "guid", "ParentId": null, "IsFolder": false, "ShowInSidebar": true,
  "IconSource": "", "IconText": "", "IconColor": "#88AEE0",
  "Title": "主页", "Url": "https://game.granbluefantasy.jp/#mypage" }
```

### 3.5 代码结构（实测）

**规模**：20,511 行 C# + 1,341 行 XAML，109 个 `.cs`，`net10.0-windows10.0.26100.0`。

| 目录 | 文件 | 行数 | 占比 | 内容 |
| --- | --- | --- | --- | --- |
| `Services/` | 67 | 10,901 | 53% | 缓存、扩展、配置、注入脚本、外观、更新、诊断 |
| 根目录 | 23 | 7,572 | 37% | 8 个窗口 + `App.xaml.cs` |
| `Controls/` | 3 | 897 | 4% | `BrowserPane`（WebView2 封装）、图标面板、更新面板 |
| `Interop/` | 7 | 875 | 4% | 全局热键、鼠标监听、键盘监听、窗口吸附、侧栏层级 |
| `Models/` | 9 | 266 | 1% | `AppSettings`（91 个设置项）、书签、扩展项、快捷键 |

**八个结构性事实**：

1. **没有 DI 容器**。`AppServices` 是静态服务定位器，`InitializeAsync()` 里按顺序手工构造所有服务。全局可变状态多，测试与并行实例都受限。

2. **`MainWindow` 是上帝对象**（1,822 行）。同时管外观、书签、分屏、扩展按钮、设置窗、窗口状态、老板键。作者已用 `partial` 拆成 4 个文件（`.Tools` / `.Profiles` / `.Sidebar` / `.ExtensionActions`），说明拆分的必要性已经出现。

3. **`BrowserPane` 是 WebView2 的薄封装 + 消息总线**。页面侧所有能力都通过 `window.chrome.webview.postMessage("grancypher:*")` 回到宿主，协议前缀包括 `game-width:`、`zoom:`、`shortcut:`、`page-cursor:`、`userscript-menu:`、`game-size-changed`。**这是旧版最值得保留的抽象**。

4. **画面裁切是注入 JS 硬算的**。`PageCustomizationService` 注入约 170 行脚本：用 CSS 隐藏 Mobage 侧栏，`MutationObserver` + **500ms `setInterval`** 轮询测量 `#wrapper` 宽度，再回传宿主触发 `AppWindow.Resize`。为处理游戏 Size 档位还监听了 `getComputedStyle(...).zoom` 的 MutationObserver。逻辑里大量 `Task.Delay(650)` / `Delay(200)` 的时间窗对齐——**这是旧版最脆弱的一块**，也是定制 Chromium 收益最大的地方。

5. **缓存是自己写的 HTTP 缓存**。`GbfResourceCacheService`（901 行）用 `WebResourceRequested` 拦截：每个 URL 一个目录（`body` + `metadata.json`），SHA256 校验、Range/206 支持、内存热缓存、SQLite 索引、generation 失效、磁盘 <2GiB 守卫、命中遥测。

6. **扩展 = 原生 API + 巨型 JS 补丁**。用 `CoreWebView2Profile.AddBrowserExtensionAsync(folder)` 加载，再注入 bootstrap 脚本重写 `chrome.runtime.onMessage`、`chrome.action`、`chrome.sidePanel`、`chrome.storage`，把 WebView2 缺的 Chrome API 补出来。`ExtensionManifestPolicy` 里那段字符串拼接的桥接代码是**纯技术债**——换成真 Chromium 后整块可以删掉。

7. **浏览器参数直接映射 Chromium 命令行**。`BrowserEnvironmentService` 拼的是 `--proxy-server` / `--proxy-pac-url` / `--disk-cache-dir` / `--use-angle=d3d11|gl` / `--allowlisted-extension-id`。**这些 flag 在新内核上一个都不用改。**

8. **20 个探针工程**。`tests/` 下每个高风险特性一个可独立运行的小程序（`BrowserZoomProbe`、`TarouCompatibilityProbe`、`ResourceCachePolicyProbe`…）。这是很成熟的工程习惯，重写时应当保留。

### 3.6 已验证的旧版架构判断

| 判断 | 结论 | 代码依据 |
| --- | --- | --- |
| 无 MVVM 框架，事件 + code-behind | ✅ | 8 个窗口全是 `xaml.cs`，无 ViewModel 层 |
| 每配置独立 WebView2 环境 | ✅ | `BrowserEnvironmentService` 每实例持一个 `CoreWebView2Environment` |
| 缓存走 `WebResourceRequested` | ✅ | `GbfResourceCacheService.OnWebResourceRequested` |
| 扩展走 WebView2 原生 API + JS shim | ✅ | `AddBrowserExtensionAsync` + `BuildActionBridge` |
| 快捷键走 Win32 钩子 | ✅ | `Interop/MouseShortcutListener`、`WindowKeyboardShortcutListener`、`GlobalHotkey` |
| 缩放是注入 JS（CSS zoom）+ 可选原生缩放 | ✅ | `BrowserZoomScript` + `ExtensionCaptureBroker.SetNativeZoomAsync` |
| 透明/材质走 Win32 + DWM | ✅ | `Interop/WindowInterop.SetOpacity`、`AppearanceService.ApplyBackdrop` |

---

## 4. 重写的核心命题

旧版的痛点不是"界面不好看"，而是**WebView2 的天花板**。下面每条都附了代码证据：

1. **版本不可控**——Evergreen 运行时随 Edge 更新，行为漂移，无法锁版本。
   *证据*：`CoreWebView2Environment.CreateWithOptionsAsync(browserExecutableFolder: null, ...)` 用的是系统运行时。

2. **扩展能力残缺**——WebView2 的扩展 API 是子集，插件兼容只能靠适配层硬扛。
   *证据*：`ExtensionManifestPolicy.BuildActionBridge` / `BuildRuntimeBootstrap` 用字符串拼出几百行 JS，重写 `chrome.runtime.onMessage`、`chrome.action`、`chrome.sidePanel`、`chrome.storage`。这是纯技术债。

3. **合成与输入不可控**——裁切、缩放、双视图都靠"容器尺寸 + 缩放因子"凑。
   *证据*：`PageCustomizationService` 注入 170 行 JS，靠 `MutationObserver` + **500ms 轮询**测宽度；`MainWindow.FitWindowToGameContent` 里用 `Task.Delay(650)` / `Task.Delay(200)` 对齐时间窗。

4. **网络层拦截是"半路"**——`WebResourceRequested` 在渲染侧，拿不到连接层。
   *证据*：`GbfResourceCacheService` 要自己实现 body 存储、SHA256、Range、206、内存热缓存、SQLite 索引，才能覆盖原生缓存够不到的部分。

5. **性能调优够不着**——canvas 游戏最吃的 GPU/合成/内存策略都在 content 层以下。
   *证据*：只能通过 `--use-angle=d3d11|gl` 这种命令行开关试探，改不了策略本身。

6. **外壳与内核耦合在 code-behind 里**——8 个窗口全是 `xaml.cs`，`MainWindow` 1,822 行。
   *证据*：无 ViewModel 层，`AppServices` 静态服务定位器。重写时正好把这一层重构掉。

定制 Chromium 把第 1–5 条逐个打开；第 6 条是外壳自己的债，得靠重构还。

### 4.1 能力对照表（重写的技术底盘）

| 能力 | 旧版实现（WebView2） | Chromium 对应机制 |
| --- | --- | --- |
| 渲染内核 | Evergreen 运行时 | 自编译 Chromium（版本锁定） |
| 画面裁切 | 注入 CSS + 容器尺寸 | 可下沉到 `RenderWidgetHostView` / 合成器 |
| 缩放 | `Controller.ZoomFactor` | `PageZoomController` / 自定义 zoom policy |
| 双视图 | 两个 WebView2 实例 | 两个 `WebContents`（同 Browser 或分屏） |
| 静态缓存 | `WebResourceRequested` 拦截 | `URLLoaderFactory` / network service 拦截器 |
| 代理 | `CoreWebView2EnvironmentOptions` | `ProxyConfigService`（可按 Profile） |
| 多账户 | 每配置独立 UserDataFolder | 每 Profile 独立 `user-data-dir` |
| 扩展 | WebView2 扩展 API（子集） | 完整 extensions 子系统 |
| 用户脚本 | 注入 + GM_* 兼容层 | `UserScript` 原生支持 |
| 快捷键 | 低级钩子 + AcceleratorKeyPressed | accelerator table / global shortcut |
| 主题材质 | WinUI 3 Mica / Acrylic | **无对应**，需自绘或退回 Win32 |
| 自动更新 | 自研 GitHub 通道 | **无对应**，需保留自研 |

> 注意最后两行：Chromium 只解决"内核"问题，**外壳（材质、更新、配置管理）反而是要重写的部分**。

### 4.2 三条技术路线

| | A. CEF + 原生壳 | B. 完整 Chromium fork | C. 自编译 Chromium + 原生壳（CDP/嵌入） |
| --- | --- | --- | --- |
| 扩展支持 | ✗ 基本没有 | ✓ 完整 | ✓ 完整 |
| 太郎可迁移 | ✗ 需重写 | ✓ 直接加载 | ✓ 直接加载 |
| 内核控制深度 | 中 | 高（可改 content 层） | 中（仅 patch 能改） |
| 首次构建成本 | 低（官方二进制） | 极高（100GB+，数小时，持续同步上游） | 中（可先用官方产物） |
| 单人长期维护 | 可行 | 吃力 | 可行 |
| 主要风险 | 扩展生态断裂 | 被构建与上游同步拖死 | 窗口嵌入（z-order/输入/DPI） |

**建议：演进式**——先按 C 起步（自编译或官方 Chromium + 原生壳 + CDP 驱动），把外壳、配置模型、扩展加载跑通；确认哪些能力真的需要下沉到 content 层，再逐步加 patch，最终收敛到 B 的"薄 fork"。
这样既不会一上来就背上 fork 的维护债，也不会像 A 那样把扩展生态直接砍掉。

---

## 5. 决策记录

| 问题 | 结论 |
| --- | --- |
| 旧版源码位置 | ✅ `github.com/rawlkian/grancypher`（私有）。已只读克隆至 `D:\tmp\grancypher-src` |
| 内核形态 | ✅ **自编译 Chromium + 原生外壳**（薄 patch，按需加厚） |
| 是否保留 Chrome 扩展 | ✅ 必须保留（太郎）。因此排除 CEF 路线 |
| 外壳技术栈 | ⬜ 待定。建议沿用 WinUI 3 / C#，可复用约 70% 外壳代码（见 `02-architecture.md` §3） |
| Chromium 版本策略 | ⬜ 待定。建议锁 stable 某一版 + 每季度跟一次 |

## 6. 已知遗留问题

- 文档仓库 `docs/features/settings.md` 里残留 Git 冲突标记（`<<<<<<< HEAD`），发布前应修复。
