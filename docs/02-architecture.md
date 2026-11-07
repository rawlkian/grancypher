# 目标架构：自编译 Chromium + 原生外壳

> 前置结论见 `00-legacy-analysis.md`。本文只写"新东西怎么搭"。
>
> **已定**：内核 = 自编译 Chromium（薄 patch，按需加厚）；外壳 = 原生独立进程。
> **未定**：外壳技术栈（见 §3 建议）、Chromium 版本策略。

---

## 1. 一句话架构

**外壳管体验，内核管渲染，两者用 CDP + 私有 IPC 通信。**

```
┌─────────────────────────── Grancypher.Shell ───────────────────────────┐
│  窗口/侧栏/书签/设置/快捷键/材质    Profile 管理    缓存服务(SQLite)   │
│                              │            │               │           │
│                    CDP Client (WebSocket) │  命名管道 IPC │           │
└──────────────────────────────┼────────────┼───────────────┼───────────┘
                               ▼            ▼               ▼
┌──────────────────── Grancypher.Chromium（自编译，每配置一实例）────────┐
│  Browser 进程 ── 主视图 WebContents ── 副视图 WebContents              │
│  扩展子系统（太郎 / Chrome 插件）   用户脚本   Network Service(patch)  │
└────────────────────────────────────────────────────────────────────────┘
```

选这个形状的三个理由：

1. **扩展必须是真的**——太郎和 Chrome 插件依赖完整 extensions 子系统，`content/` 层没有。所以内核必须是"真 Chromium"，不能是 content embedder。
2. **崩溃隔离**——内核崩了外壳还在，能自动重启并恢复到原 URL。
3. **内核可独立升级**——Chromium 换代时不用重编外壳，外壳换代时不用重编内核。

---

## 2. 外壳 ↔ 内核的分工线

这条线划错，后面全是返工。原则：**凡是"像素和窗口"归外壳，凡是"网页和网络"归内核。**

| 关注点 | 归属 | 手段 |
| --- | --- | --- |
| 窗口边框、材质、透明度、置顶 | 外壳 | Win32 分层窗口 / DWM |
| 侧栏、书签栏、工具区、设置窗 | 外壳 | 原生 UI |
| 视图的**位置与尺寸** | 外壳 | `SetWindowPos` |
| 页面内容、缩放、滚动、输入 | 内核 | CDP / 原生消息 |
| 导航、前进后退、刷新 | 外壳驱动 → 内核执行 | `Page.navigate` |
| 用户脚本注入 | 外壳持有，内核执行 | `Page.addScriptToEvaluateOnNewDocument` |
| 游戏画面裁切 | 外壳算几何 → 内核裁剪 | 见 §4 |
| 代理 | 外壳配置 → 内核启动参数 | `--proxy-server` / `--proxy-pac-url` |
| Cookie / 登录态 | 内核（`user-data-dir`） | 每配置独立目录 |
| 静态资源缓存 | 外壳服务 ← patch 钩子 | 见 §5 |
| 自动更新 | 外壳 | 保留旧版自研逻辑 |

---

## 3. 外壳技术栈

> ⚠️ **本节已修订**：原建议"沿用 WinUI 3"在加入**跨平台**与**异形外壳**两个约束后不再成立。
> 完整论证见 `03-platform-strategy.md`，这里只留结论。

约束是：跨平台 / 异形 / Chromium 原生扩展 / 自编译内核。四个约束的瓶颈**不是 UI 框架，而是扩展 API 完整度**——只有 `chrome/` 层全绿，所以内核必须是完整 Chromium（CEF 与 Electron 都出局）。

外壳的结论：

| 路线 | 适用 | 说明 |
| --- | --- | --- |
| **C. Windows 先行 + 跨平台预留**（推荐） | 首发 | Avalonia 做外壳，`NativeControlHost` 嵌入 Chromium，异形做到 L2 硬边 |
| A. Chromium 薄 fork + WebUI 外壳 | 跨平台首发 | Vivaldi 模式，UI 跑在 Chromium 内，跨平台免费但工期翻倍 |

**仍然成立的复用判断**：旧版外壳与 WebView2 无关的部分（`AppSettings`、`ProfileService`、`Interop/*`、`UpdateService`、书签/侧栏逻辑）是纯业务代码，换任何 UI 框架都能搬——只是 XAML 需要重写成目标框架的方言。C# 语言层面约 60% 可迁移。

> 如果跨平台必须首发，就别选独立 UI 框架，直接走 A：把 UI 做成 Chromium 内的 WebUI，这样根本不存在"跨平台嵌入"这个问题。

---

## 4. 三个硬技术点

### 4.1 画面裁切

旧版是"注入 CSS + 调容器尺寸"，本质是**假裁切**（页面还在渲染，只是被窗口切掉）。

新方案分两级：

- **L1（先做）**：外壳控制子窗口几何，把游戏画布区域对齐到外壳内容区。效果等价旧版，成本最低。
- **L2（需要 patch）**：在 `RenderWidgetHostViewAura` 层设置可见区域 / 自定义 `viewport`，让内核只合成可见部分。收益是 GPU 与内存，不是画面。

先 L1，性能不够再 L2。

### 4.2 双视图

两个选择：

- **同 Browser 两个窗口**：扩展状态天然共享，CDP 目标清晰。
- **两个独立 Browser 进程**：隔离更好，但扩展状态要同步。

建议同 Browser 两窗口（旧版就是"同一窗口里的双浏览器视图"）。

### 4.3 缩放

旧版 `ZoomFactor` 是整体缩放。Chromium 里有三套不同的缩放，别混：

| 机制 | 效果 | 适用 |
| --- | --- | --- |
| page zoom（`Page.setDeviceMetricsOverride` / zoom level） | 网页布局缩放，重排 | 主用 |
| `Emulation.setPageScaleFactor` | 视觉缩放，不重排 | 临时放大 |
| 设备缩放（DPI） | 影响整个视图 | 高 DPI 适配 |

旧版"主/副视图独立缩放记忆"= 每视图一个 zoom level，存进配置。这套语义要原样保留。

---

## 5. 旧版模块处置清单

读完源码后，按"能不能搬"给旧版的每个模块定性。**能搬的远多于要重写的**——这是本文最省时间的一张表。

| 旧模块 | 行数 | 处置 | 理由 |
| --- | --- | --- | --- |
| `Models/AppSettings` | 266 | **直接搬** | 91 个设置项就是产品需求清单，也是用户升级的兼容契约 |
| `ProfileService` | 746 | **直接搬** | 目录布局、租约锁、迁移流程都成熟，与内核无关 |
| `Interop/*` | 875 | **直接搬** | 全局热键、鼠标/键盘监听、窗口吸附、侧栏层级，纯 Win32 |
| `UpdateService` | 180 | **直接搬** | Chromium 没有自动更新，只能自研 |
| `AppearanceService` | 185 | **直接搬** | Mica/亚克力/强调色，外壳自己实现 |
| `BrowserEnvironmentService` | 122 | **搬 + 改** | `--proxy-server` 等 flag 完全通用，只换宿主 API |
| `BrowserPane` 消息协议 | — | **保留语义，换传输** | `grancypher:*` 协议改走 CDP，页面脚本改动很小 |
| `SettingsWindow` | 1,379 | **迁移** | 结构清晰，逐页搬 |
| `FloatingBookmarkWindow` | 904 | **迁移** | 独立窗口，耦合低 |
| `BookmarkManagerWindow` | 622 | **迁移** | 同上 |
| `PageCustomizationService` | 261 | **重写** | 从"JS 轮询测宽度"改成"几何驱动"，这是收益最大的一处 |
| `MainWindow` | 1,822 | **拆分重写** | 按 §6 的模块划分拆成 Browser/Ui/Input 三层 |
| `ExtensionManifestPolicy` | 323 | **删除** | 给 WebView2 补 Chrome API 的 JS shim，真 Chromium 不需要 |
| `ExtensionService` | 423 | **大幅简化** | `AddBrowserExtensionAsync` → `--load-extension`，适配代码砍掉一半以上 |
| `GbfResourceCacheService` | 901 | **分阶段** | 见 §6，先 P0 用原生缓存 |
| `tests/` 20 个探针 | — | **保留方法论** | 改造成新内核的验收用例 |

粗略估算：**可搬迁 ≈ 60%，需重写 ≈ 25%，可删除 ≈ 15%**。

---

## 6. 静态缓存怎么接

旧版：`WebResourceRequested` 在渲染侧拦，能做但拿不到连接层优化。

新版建议两级：

- **P0**：内核原生 HTTP 缓存（`--disk-cache-dir` 指向外壳管理的目录）+ 外壳只做"版本清理/统计"。改动量最小。
- **P1**：patch `URLLoaderFactory`，把 CDN 请求交给外壳的缓存服务（命名管道），命中直接回本地文件。收益是命中率和内存占用，代价是每次 Chromium 升级都要 rebase patch。

**不要一开始就做 P1。** P0 能覆盖 80% 收益，且零 patch 维护成本。

---

## 7. 模块划分（新仓库）

```
grancypher/            原生外壳（建议 C# / WinUI 3）
  ├─ App/         入口、窗口生命周期、单实例
  ├─ Browser/     Chromium 宿主：进程管理、CDP 客户端、视图几何
  ├─ Profiles/    配置模型、目录、迁移、锁
  ├─ Ui/          侧栏、书签栏、工具区、设置窗
  ├─ Input/       快捷键、鼠标键、老板键
  ├─ Cache/       缓存服务与统计
  └─ Update/      自研更新器
chromium/         内核工程
  ├─ BUILD.md     构建流程（见该文件）
  ├─ args/        gn args 模板
  └─ patches/     补丁序列（按 Chromium 版本分目录）
docs/             设计与分析
```

---

## 8. 里程碑

| 阶段 | 目标 | 验收 |
| --- | --- | --- |
| **M0** | 跑通 Chromium 构建 | `out/Release/chrome.exe` 能启动并打开 GBF |
| **M1** | 外壳嵌入 | WinUI 窗口里嵌内核，能正常登录、能玩 |
| **M2** | 核心体验 | 缩放、裁切、双视图、快捷键对齐旧版 |
| **M3** | 数据迁移 | 直接读取旧版 `settings.json` / `bookmarks.json` 不报错 |
| **M4** | 扩展 | 太郎加载 + 战斗数据桥接；用户脚本 `GM_*` |
| **M5** | 缓存与网络 | 代理四种模式、缓存统计与清理 |
| **M6** | 发布 | 更新器、安装包、诊断入口 |

M0 是最大不确定性——Windows 上 Chromium 构建环境很挑。先做 M0，再谈别的。

---

## 9. 风险

| 风险 | 影响 | 缓解 |
| --- | --- | --- |
| Chromium 构建环境（VS2022 + SDK + ~150GB） | M0 卡死 | 先在干净目录跑通，不掺业务代码 |
| 进程外嵌入的 z-order / 输入法 / DPI | 体验碎 | M1 就做透，别拖到后面 |
| 扩展 API 与 WebView2 差异 | 太郎适配层重写 | 旧版桥接协议（v2）可复用，只换传输层 |
| 上游同步 | patch rebase 成本 | patch 数量控制在个位数 |
| 材质（Mica） | 内核窗口无法用 WinUI 材质 | 由外壳负责，内核窗口设无边框 + 透明 |

---

## 10. 待确认

1. **外壳是否沿用 WinUI 3 / C#**（§3 建议）？这是唯一还没定的重大分叉。
2. **Chromium 版本策略**：锁 stable 某一版，还是每季度跟一次？
3. 源码已核对完成：扩展桥接协议（`grancypher:*` WebMessage）、缓存索引（SQLite + 文件对）、快捷键钩子（Win32 低级钩子）三处实现均已确认，无额外未知项。
