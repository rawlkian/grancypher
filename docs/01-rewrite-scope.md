# 重写范围：功能 100% 还原

> 目标：**功能对齐旧版 v0.5.6，外观后改。**
>
> "100% 还原"必须先定义清楚，否则无法验收。本文的口径是三条：
> 1. **功能清单逐条可测**（§2）
> 2. **数据文件可互读**（§3）——旧版用户换到新版，配置、书签、登录态都不用重设
> 3. **差异有据可查**（§4）——哪些故意不做，为什么
>
> 旧版实现位置均标注了源文件，便于对照。

---

## 1. 优先级定义

> 关于「哪些必须改内核 C++ 代码」，见 `docs/04-kernel-patch-scope.md`。
> 一句话结论：70+ 条功能里只有**扩展加载**一条必须改内核，其余全靠外壳 + CDP + JS 注入。

| 级别 | 含义 | 判断标准 |
| --- | --- | --- |
| **P0** | 不做就不是浏览器 | 打不开游戏、登不上、玩不了 |
| **P1** | 不做用户会立刻察觉 | 每天要用的操作 |
| **P2** | 增强与打磨 | 一周用一次 |

**先做 P0 + P1，P2 可以晚，但都必须进清单——否则"100%"是空话。**

---

## 2. 功能清单

### A. 窗口与画面

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| A1 | 无边框自绘窗口 | `AppWindow.SetBorderAndTitleBar(true,false)` | `remove_standard_frame` | 无系统标题栏，可拖动 | P0 |
| A2 | 窗口位置尺寸记忆 | `SaveWindowState` / `RestoreWindowPosition` | 同逻辑，存 `settings.json` | 重启后位置一致，跨屏 clamp | P0 |
| A3 | 窗口置顶 | `OverlappedPresenter.IsAlwaysOnTop` | `SetAlwaysOnTop` | 置顶后不被遮挡 | P1 |
| A4 | 老板键隐藏/恢复 | `ToggleWindowVisibility` + 伴随窗口 | 全局热键 + 隐藏所有窗口 | 按一下全隐藏，再按恢复 | P1 |
| A5 | 透明度调节 | `WindowInterop.SetOpacity` | 分层窗口 alpha | 快捷键增减、临时透明切换 | P1 |
| A6 | 全屏切换 | `ToggleFullScreen` | 同 | 双击标题栏/按钮切换 | P2 |
| A7 | 高 DPI 优化 | `HighDpiOptimizationEnabled` | 同 | 150% 缩放下不模糊 | P1 |
| A8 | 页面加载自动裁切 | `PageCustomizationService` 注入 JS | 同（JS 注入，不改内核） | 进游戏后右侧空白消失 | P0 |
| A9 | Size 档位变化强制适配 | 注入脚本监听 `zoom` | 同（`ResizeObserver` + JS） | 切 Size 后窗口自动贴合 | P0 |
| A10 | 手动适配按钮 | `FitVisibleGamePanesAsync` | 同（JS 注入） | 点一下即贴合 | P0 |
| A11 | 登录弹窗临时扩宽 | `OnIdentityDialogVisibilityChanged` | 同（CDP `FedCm` 事件） | 账号弹窗不被裁 | P1 |
| A12 | 双视图分屏 | `SetSplitView` + 拖分隔条 | 两个内核实例 / 两个 CDP target | 可拖、独立缩放 | P1 |
| A13 | 隐藏页面滚动条 | `PageScrollbarService` | `--hide-scrollbars` flag | 无滚动条 | P2 |
| A14 | 游戏窗口静音 | `BrowserAudioService` | CDP `Page.setMuted` | 静音后其他窗口有声 | P2 |

### B. 侧栏

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| B1 | 左右位置切换 | `SidebarOnLeft` | 同 | 切换后布局镜像 | P1 |
| B2 | 宽度 28–68 可调 | `SidebarWidth` + `SidebarScale` | 同 | 图标随宽度缩放 | P1 |
| B3 | 三段六种排列 | `SidebarSectionOrder` | 同 | 六种组合都能排 | P1 |
| B4 | 分隔条拖动 + 比例记忆 | `SidebarSectionWeights` | 同 | 拖后重启保持 | P1 |
| B5 | 布局锁定 | `SidebarLayoutLocked` | 同 | 锁定后不能拖 | P2 |
| B6 | 图标管理（显隐/排序） | `ToolOrder` / `HiddenTools` | 同 | 隐藏即移除，不进"更多" | P1 |
| B7 | 溢出到"更多" | `MoreFlyout` | 同 | 空间不足时进"更多" | P1 |
| B8 | 菜单弹出方向随侧 | `SidebarFlyoutPlacement` | 同 | 左侧栏菜单向右弹 | P2 |

### C. 书签

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| C1 | 树形结构（文件夹） | `Bookmark.ParentId` | 同 | 可建文件夹、嵌套 | P0 |
| C2 | 四种栏形态 | `BookmarkBarMode` | 同 | Integrated/Floating/Top/Bottom | P1 |
| C3 | 悬浮栏（拖动/吸附/换边） | `FloatingBookmarkWindow` | 同 | 可拖、贴边、屏幕边缘自动换边 | P1 |
| C4 | 图标/完整模式、多行、缩放 | `BookmarkFloatDisplay` 等 | 同 | 切换后布局变化正确 | P1 |
| C5 | 自定义图标（图或字+色） | `Bookmark.IconSource/IconText/IconColor` | 同 | 两种都显示正确 | P1 |
| C6 | 拖拽排序 | `BookmarkDragReorderEnabled` | 同 | 拖动后顺序持久化 | P1 |
| C7 | 右键菜单（编辑/替换地址/删除） | `CreateBookmarkContextMenu` | 同 | 三项都能用 | P1 |
| C8 | 书签管理器窗口 | `BookmarkManagerWindow` | 同 | 增删改查 | P1 |
| C9 | 速达（存当前网址） | `QuickAccessUrl` | 同 | 右键保存、左键跳转 | P2 |
| C10 | 侧栏显示开关 | `ShowInSidebar` | 同 | 关掉后不在侧栏出现 | P2 |

### D. 快捷键

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| D1 | 键盘快捷键 | `WindowKeyboardShortcutListener` | 全局热键 | 后退/前进/刷新/主页等 | P1 |
| D2 | 鼠标右键/中键/M4/M5 + 修饰键 | `MouseShortcutListener` | 低级钩子 | 五种都能绑 | P1 |
| D3 | 同一功能多组绑定 | `ShortcutBindings` 列表 | 同 | 一个功能绑两个手势都生效 | P1 |
| D4 | 书签快捷键 | `BookmarkShortcuts` | 同 | 按键直达指定书签 | P2 |
| D5 | 游戏页内快捷键 | 注入 `ShortcutService.BuildBrowserScript` | 内核 accelerator | 焦点在游戏里也响应 | P1 |
| D6 | 冲突与优先级 | `OnShortcutPressed` | 同 | 右键绑了功能时优先功能 | P2 |

### E. 配置与账户

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| E1 | 多配置增删改名 | `ProfileService` | 同 | 重名（忽略大小写）被拒 | P0 |
| E2 | 每配置独立数据 | `Profiles/<name>/` | 每配置一个 `user-data-dir` | 两个账户互不影响登录 | P0 |
| E3 | `--profile` 启动参数 | `ResolveStartupProfile` | 同 | 按名称或固定 ID 启动 | P1 |
| E4 | 配置租约锁 | `AcquireLease` | 同 | 使用中不能被删 | P1 |
| E5 | 目录迁移 | `TryCompletePendingRelocation` / `ScheduleCacheCopy` | 同 | 迁移后数据完整；缓存目录（`<缓存目录>/ManagedResources` + `--disk-cache-dir`）可独立改位置 | P2 |
| E6 | 备份/还原（配置与书签分开） | 设置窗口 | 同 | 备份能还原 | P1 |
| E7 | 旧版数据迁移 | `MigrateLegacyProfile` | 读旧目录 | 旧用户升级不丢配置 | **P0** |
| E8 | 清除数据粒度 | `ClearBrowsingDataAsync` | 内核 API | 四种清除各司其职 | P2 |

### F. 扩展

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| F1 | 加载解包扩展 | `AddBrowserExtensionAsync` | `--load-extension` | 选目录即加载 | **P0** |
| F2 | 权限/站点访问 | `ExtensionManifestPolicy` | 内核原生 | 权限页可读可改 | P1 |
| F3 | popup / options / side panel | `OpenExtensionPageAsync` | 原生 | 三类页面都能开 | P1 |
| F4 | 图标/角标/动态图标 | `ExtensionActionStateScript` | **原生，删掉 shim** | 角标数字正确 | P1 |
| F5 | 扩展独立窗口 | `BrowserPopupService` | 原生窗口 | 弹窗尺寸记忆 | P2 |
| F6 | 太郎：目录校验 + 战斗桥接 + 吸附 | `TarouCompatibilityService` | **直接删，原生 `chrome.debugger` 即可** | 太郎零改动可用 | **P0** |
| F7 | 扩展静默调试 | `--silent-debugger-extension-api` | 同 flag | 无调试提示条 | P2 |
| F8 | 扩展读书签 | `ExtensionBookmarksScript` | 原生 `chrome.bookmarks` + 启动镜像 | 插件能读到宿主书签（含中文标题、层级与顺序） | P2 |
| F9 | 音频捕获/静音 | `ExtensionCaptureBroker` | 原生 `tabCapture` | 音量插件可用 | P2 |

### G. 用户脚本

已移除程序内置的用户脚本导入、执行、依赖下载及菜单功能。用户脚本由 Tampermonkey 等扩展管理，扩展的用户脚本权限仍保留。

### H. 网络

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| H1 | 代理三模式（系统/手动/PAC） | `--proxy-server` / `--proxy-pac-url` | **同 flag，零改动** | 三种都生效，改后重启 | **P0** |
| H2 | UA 覆盖 | `BrowserUserAgentService` | `--user-agent` | 登录弹窗身份一致 | P1 |
| H3 | 图形后端 | `--use-angle=d3d11\|gl` | 同 flag | 三种可选 | P2 |
| H4 | 后台 JS 缓存优化 | 使用内核默认行为，不添加禁用 flag | 已移除开关 | 默认启用 | P2 |

### I. 缓存

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| I1 | 静态资源缓存 | `GbfResourceCacheService` | `host/managed_cache.*` + `core/cache_policy/range/content.*` | 旧目录兼容；探针验证写入→命中 | P1 ✅ |
| I2 | 内存热缓存 | `ResourceMemoryCache` | `core/cache_memory.*`（SLRU） | 可开关、32/64/128 MiB | P2 ✅ |
| I3 | 资源预拉取 | `.Prefetch.cs` | `managed_cache` 预取计划 | 前台 750ms / 导航 15s 后补齐 | P2 ✅ |
| I4 | 页面预热 | `GbfResourceCachePagePolicy` | `core/cache_policy.*` 页面分类 | 四类页面；7 天 ≥2 次 | P2 ✅ |
| I5 | 后台下载暂停 | `BackgroundCacheDownloadsPaused` | `ManagedCacheConfig.background_paused` | 暂停后不抢带宽 | P2 ✅ |
| I6 | 统计面板 | `GetDashboardAsync` | 数据页 `GetManagedCacheDashboard` | 命中率、容量、分类、版本 | P2 ✅ |
| I7 | 缓存体检 | `CheckHealthAsync` | `core/cache_content.*` + 宿主扫描 | 能查出坏资源 | P2 ✅ |
| I8 | 版本清理 | `VersionCleanup` | `core/cache_versions.*` | 预览、逐条复核后按版本删 | P2 ✅ |
| I9 | 强制刷新（留 Cookies） | `ReloadIgnoringCacheAsync` | `Page.reload(ignoreCache)` | 刷新后仍登录 | P1 |

### J. 外观

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| J1 | 亮/暗/跟随系统 | `ColorMode` | 同 | 三种模式正确 | P1 |
| J2 | 强调色（7 预设+自定义） | `AccentPalette` | 同 | 选色后界面变化 | P1 |
| J3 | 材质（纯色/Mica/MicaAlt/亚克力）+ 强度 | `AppearanceService.ApplyBackdrop` | 平台 API + 自绘 | 四种可辨 | P1 |
| J4 | 未激活保持材质 | `KeepBackdropWhenInactive` | 不实现（2026-11-01 决定）：公开 DWM 属性做不到，需 WinRT `SystemBackdropConfiguration` | 失焦后不灰 | P2 |
| J5 | 四语言 | `LocalizationCatalog`（773 行） | 同 | 四种语言完整 | P1 |

### K. 更新

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| K1 | 启动检查更新 | `UpdateService` | 同（自研） | 有新版本时提示 | P1 |
| K2 | 下载/校验/二次确认 | 同上 | 同 | SHA256 校验通过才装 | P1 |
| K3 | 跳过指定版本 | `SkippedStartupUpdateVersion` | 同 | 跳过后续不再提示 | P2 |
| K4 | 手动检查 | 关于窗口 | 同（480×570，检查/下载/进度） | 可手动触发 | P2 |

### L. 诊断

| # | 功能 | 旧版实现 | 新版方案 | 验收 | 级别 |
| --- | --- | --- | --- | --- | --- |
| L1 | Debug 模式（跨重启） | `DebugLogService` | 同 | 关掉程序再开仍在记录 | P1 |
| L2 | 日志文件 | `Logs/debug.log` | 同 | 有内容、可打开 | P1 |
| L3 | 环境检查 | `Check-Grancypher.cmd` | 同 | 生成环境报告 | P2 |

---

## 3. 数据兼容契约

**这是"100% 还原"里最硬的一条：旧版用户换过来，不该重设任何东西。**

| 文件 | 路径 | 要求 |
| --- | --- | --- |
| `settings.json` | `Profiles/<name>/settings.json` | **91 个键全部可读可写**，未知键原样保留 |
| `bookmarks.json` | `Profiles/<name>/bookmarks.json` | 树形结构、字段名一致 |
| 窗口位置 | `Profiles/<name>.location.json` | 兼容读取 |
| Cookies | `Profiles/<name>/WebView2/` | 迁移到 Chromium profile 目录 |
| 缓存 | `Cache/<name>/` | 可复用（内核缓存格式不同，需重新预热） |

**关键细节**：

1. 旧版用 `[JsonExtensionData]` 保留未知键——新版必须同样处理，否则降级/升级会丢设置。
2. 枚举在 JSON 里是**字符串**（`"Pac"` / `"Light"` / `"SimplifiedChinese"`），不是数字。
3. `WindowX` / `WindowY` 可为 `null`。
4. `SidebarSectionWeights` 是**对象**，键是枚举名字符串。
5. `ProgramDataDirectory` 是 `[Obsolete]`，只需读取迁移，不再写。

---

## 4. 故意不还原的部分

| 项 | 原因 |
| --- | --- |
| `TarouCompatibilityService`（正则改插件源码） | 真 Chromium 下 `chrome.debugger` 原生可用，**这一整块可以删掉**——这正是换内核的目的 |
| `ExtensionManifestPolicy` 的 JS shim | 同上，原生 API 已具备 |
| WebView2 专属的 `WebResourceRequested` 缓存实现 | 换成内核原生缓存，接口不变 |
| 旧版已知 bug | 不主动复刻，例如 `Task.Delay(650)` 的时间窗 hack |

---

## 5. 分期

| 期 | 内容 | 产出 |
| --- | --- | --- |
| **P-1 数据层** | `settings` / `bookmarks` / `profiles` 的 C++ 实现 + 单测 | 能读旧版文件，逐字节兼容 |
| **P0 骨架** | A1/A2/A8/A10、E1/E2/E7、F1/F6、H1 | 能登录、能玩、太郎能跑 |
| **P1 核心** | B1–B4、C1–C8、D1–D5、E3/E6、F2–F4、G1/G2、J1–J3/J5、K1/K2、L1/L2 | 日常可用 |
| **P2 增强** | 其余 | 对齐 v0.5.6 全量 |

---

## 6. 验收方式

1. **功能**：按 §2 表格逐条打勾，每条必须有"怎么点、看到什么"。
2. **数据**：把旧版 `Profiles/Default` 整个拷过去，启动后逐项比对设置窗口的每个字段。
3. **回归**：旧版 20 个探针工程改造成新版验收用例（`tests/`）。
