# 外壳技术栈与版本策略

> 回答三个问题：外壳用什么、异形+跨平台怎么落地、锁版本后还能不能更新。
> 前置：`00-legacy-analysis.md`（旧版是什么）、`02-architecture.md`（内核路线已定）

---

## 0. 结论先行

你的四个约束是：**跨平台发布** / **异形外壳** / **Chromium 原生扩展** / **自编译内核**。

**它们不能靠"选一个 UI 框架"同时满足。** 因为真正的瓶颈不是界面好不好画，而是**扩展 API 的完整度**——这一条先把 90% 的选项砍掉了。

一句话结论：

> **外壳不该是"套在 Chromium 外面的 UI 框架"，而应该是"长在 Chromium 里面的 UI"。**
> 也就是 Vivaldi 模式：Views 容器 + WebUI 界面。

理由在下面三节展开。

> **已确认的两个前提**（2026-10-26）：
> 1. 异形 **L1 / L2 / L3 都要** —— 这直接排除了"进程外嵌入"，见 §3.5。
> 2. **Windows 首发，跨平台预留** —— 但外壳若长在 Chromium 里，跨平台其实是顺带的。

---

## 1. 先算清楚"解放插件适配"能省多少

这是你换内核的**首要目标**，所以它必须是选型的第一优先级，而不是界面美观度。

### 1.1 旧版为了跑太郎，做了什么

`TarouCompatibilityService.Prepare()` 干了这些事：

```csharp
// 1. 用正则改写插件源码，把 chrome.debugger 换成宿主注入的私有函数
source = Regex.Replace(source, @"\bchrome\s*\.\s*debugger\s*\.\s*attach\b",
                       "__grancypherTarouDebuggerAttach");
source = Regex.Replace(source, @"\bchrome\s*\.\s*debugger\s*\.\s*sendCommand\b",
                       "__grancypherTarouDebuggerSendCommand");

// 2. 往 background.js 末尾追加一段 WebSocket 桥接代码
File.WriteAllText(temporary, source + Marker + "\n" + TarouSilentDebuggerScript.Source + "\n" + bridge);
```

也就是说：**程序会直接改写用户插件目录里的 `background.js`**，还留一个 `.grancypher-backup`。每次太郎更新，这套正则有失效风险（代码里已经维护到 v4 marker，说明已经失效过 3 次）。

加上 `ExtensionManifestPolicy` 里那几百行字符串拼接的 JS，去重写 `chrome.runtime.onMessage` / `chrome.action` / `chrome.sidePanel` / `chrome.storage`——**这就是你要解放的那部分工作**。

### 1.2 太郎到底用了哪些 API

从代码可确认（`ExtensionService`、`MainWindow.ExtensionActions`、`TarouCompatibilityService`）：

| API | 用途 | 关键度 |
| --- | --- | --- |
| `chrome.debugger` | attach 到游戏页，抓 WebSocket 帧解析战斗数据 | **命门** |
| `chrome.sidePanel` | 侧边栏面板（`src/views/sidePanel/main.html`） | 高 |
| `chrome.runtime` | 消息、onMessage、id | 高 |
| `chrome.action` | 图标、角标、popup | 中 |
| `chrome.storage` | 配置持久化 | 中 |

### 1.3 各方案的扩展 API 覆盖

| API | Chromium（`chrome/` 层） | Electron | CEF | WebView2（现状） |
| --- | --- | --- | --- | --- |
| `chrome.debugger` | ✅ | ❌ | ❌ | ❌（被正则改写） |
| `chrome.sidePanel` | ✅ | ❌ | ❌ | ❌（被 JS shim） |
| `chrome.runtime` | ✅ | ✅ | ❌ | ⚠️ 部分 |
| `chrome.action` | ✅ | ✅ | ❌ | ⚠️ 部分 |
| `chrome.storage` | ✅ | ✅ | ❌ | ✅ |

**只有 `chrome/` 层的完整 fork 是全绿。**

- **CEF**：`content/` 层，根本没有 extensions 子系统。太郎直接跑不起来。
- **Electron**：有 `session.loadExtension`，但只是 API 子集，**没有 `chrome.debugger`、没有 `chrome.sidePanel`**。用它你不但省不了适配工作，还要写更多。
- **WebView2**：就是你现在这堆 shim 的来源。

> ⚠️ **这是最容易踩的坑**：如果你的目标是"解放插件适配"，那么任何非完整 Chromium 的方案都会让工作量**变多**而不是变少，界面再好看也没用。

---

## 2. 跨平台 + 异形的真实代价

### 2.1 "异形"分三档，代价差一个数量级

| 档位 | 形态 | Windows | macOS | Linux |
| --- | --- | --- | --- | --- |
| **L1 无边框** | 自绘标题栏、圆角、阴影、亚克力 | 容易（DWM） | 容易 | 容易 |
| **L2 硬边异形** | 任意轮廓、镂空、斜切（边缘有锯齿） | 容易（`SetWindowRgn`） | 容易（layer mask） | X11 可以，**Wayland 基本不行** |
| **L3 逐像素异形** | 边缘抗锯齿、半透明渐变过渡 | 难（DComp 合成） | 容易（layer 天然支持） | 很难 |

**关键冲突（Windows）**：逐像素透明需要 layered window，而 **layered window 里嵌入子窗口（Chromium 的 HWND）会出问题**——用 `UpdateLayeredWindow` 时子窗口根本不渲染，用 `SetLayeredWindowAttributes` 时只有统一 alpha。

也就是说：**"进程外嵌入 Chromium 窗口" + "L3 逐像素异形" 在 Windows 上基本互斥。**
要么退到 L2（硬边，无抗锯齿），要么把渲染合成进 DirectComposition（需要内核侧配合）。

### 2.2 跨平台嵌入的成熟度

| 外壳框架 | Windows 嵌入外部窗口 | macOS | Linux | 备注 |
| --- | --- | --- | --- | --- |
| WinUI 3 | ✅ | ❌ | ❌ | Windows only |
| Avalonia | ✅ `NativeControlHost` | ⚠️ 有限 | ⚠️ 有限 | 跨平台 UI 最好，嵌入是短板 |
| Qt 6 | ✅ | ⚠️ | ⚠️ | 异形最成熟，嵌入要自己写 |
| Electron | ✅（但扩展不行） | ✅ | ✅ | 扩展是硬伤 |
| **UI 跑在 Chromium 里** | ✅ | ✅ | ✅ | 无嵌入问题——因为不嵌入 |

最后一行是关键：**只要 UI 和页面在同一个 Chromium 里，就不存在"跨平台嵌入"这个问题**，因为本来就是一个进程、一套渲染。

---

## 3. 三条路线

| | **A. Chromium 薄 fork + WebUI 外壳**（Vivaldi 模式） | **B. Chromium fork + 每平台原生壳** | **C. Windows 先行 + 跨平台预留** |
| --- | --- | --- | --- |
| 扩展 API | ✅ 完整 | ✅ 完整 | ✅ 完整 |
| 跨平台 | ✅ 免费（Chromium 本来就三平台） | ✅ 但要写 3 套壳 | ❌ 先只做 Win |
| 异形 | L2 稳、L3 需 patch | L2/L3 都行（各平台原生能力） | 取决于所选框架 |
| 界面自由度 | 中（Views + WebUI，不能上 WinUI 控件） | 高（任意框架） | 高 |
| 一人可维护性 | 中（只需改 frame 层） | **低**（3 套壳 × 1 人） | 高 |
| 主要风险 | 要学 Chromium Views / WebUI 机制 | 三平台行为漂移，改一处要改三遍 | 跨平台要回头补 |

### 推荐

**先走 C，架构按 A 预留。** 具体：

1. **内核**：自编译 Chromium，保留 `chrome/` 层（这是扩展完整性的前提）。
2. **外壳**：Windows 首发用 **Avalonia**（跨平台、异形友好、C# 可复用旧逻辑），通过 `NativeControlHost` 嵌入 Chromium 窗口。
3. **异形**：做到 **L2 硬边异形**（`SetWindowRgn`）。L3 逐像素先不做——它和嵌入方案冲突，等内核 patch 能力成熟再说。
4. **跨平台**：外壳与内核之间只有 **CDP + 命名管道 IPC**，这两样天然跨平台。所以将来补 macOS/Linux 时，**内核不用重编、协议不用重设计**，只补平台窗口层。
5. **如果跨平台必须首发**：那就只能选 A，把 UI 做成 Chromium 内的 WebUI。代价是要先啃 Chromium 的 WebUI 机制，工期至少翻倍。

> 为什么不推荐 B：一个人维护三套原生外壳，最后一定变成三套半成品。宁可一套做透。

---

## 3.5 补充：如果 L1 / L2 / L3 都要

**结论：那就不该用独立 UI 框架，外壳必须长在 Chromium 里。**

原因是一条硬约束：**L3 逐像素异形 + 进程外嵌入，在 Windows 上互斥。**

| 想同时要 | 结果 |
| --- | --- |
| L3 逐像素 + 子窗口嵌入 | ❌ layered 顶层窗口里，渲染子窗口不参与 per-pixel alpha |
| L3 逐像素 + 进程外 | ❌ 只能走 OSR：把整页渲染到共享纹理再由你合成——**等于自己重写一遍 CEF**，不建议 |
| L3 逐像素 + UI 在 Chromium 内 | ✅ 窗口本身就是 Chromium 的，透明由它自己处理，天然支持 |

所以 L3 是分水岭：**要 L3，就必须放弃"外壳是独立程序"这个前提。**

### 3.5.1 最终形态：Views 容器 + WebUI 界面

这不是"纯 WebUI"（那样窗口和标签模型都要自己重造），而是 Vivaldi 的分法：

```
┌─ Chromium Widget（透明、可异形）──────────────────────┐
│                                                      │
│   ┌ views::View（C++ 容器，~2000 行）──────────────┐  │
│   │                                                │  │
│   │  [侧栏 WebUI]   [游戏区 WebContents]  [浮层]   │  │
│   │   HTML/CSS/TS     GBF 页面           WebUI     │  │
│   │                                                │  │
│   └────────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────────┘
```

| 层 | 技术 | 职责 | 工作量 |
| --- | --- | --- | --- |
| 窗口层 | Chromium `Widget` + 平台 API | 透明、异形、置顶、材质 | 小 |
| 容器层 | C++ `views::View` | 布局、分隔条、多 WebContents 管理 | 中（~2000 行） |
| 界面层 | **WebUI（HTML/CSS/TS）** | 侧栏、书签、设置、浮层、动画 | 大但迭代快 |
| 内容层 | WebContents | GBF 游戏页、太郎侧栏、插件 popup | 复用内核能力 |
| 扩展层 | Chromium 原生 | 太郎零改动加载 | **零** |

**为什么界面层用 WebUI 而不是 C++ Views 控件：**

1. 异形外壳的本质是"画得很花"，CSS/SVG 的表达力远超 Views。
2. 你手上那个 `Grancypher_frame.svg` 可以直接当边框用，不用转成位图。
3. 改一版 UI 不用重编 Chromium（WebUI 资源可以热加载调试）。
4. 跨平台零成本——HTML 不需要为 macOS 重写。

**为什么容器层必须是 C++ Views 而不是纯 WebUI：**

纯 WebUI 意味着"整个窗口就是一个网页"，那你得自己解决：多标签/多 WebContents、右键菜单、拖拽、快捷键路由、插件 popup 的宿主窗口。这些 Chromium 在 Views 层已经做好了，绕开它等于重写浏览器。

### 3.5.2 这条路线的真实门槛

| 门槛 | 程度 | 说明 |
| --- | --- | --- |
| C++ / Chromium 代码库 | **高** | `views::View`、`Widget`、`WebContents` 生命周期 |
| 构建与同步 | 高 | 见 `chromium/BUILD.md` |
| WebUI 集成 | 中 | 在 `chrome/browser/ui/webui/` 加 handler + 资源打包 |
| 异形窗口 | 中 | Windows `SetWindowRgn`/DWM；macOS layer mask |
| 调试 | 中 | Chromium 自带 DevTools，WebUI 部分反而好调 |

### 3.5.3 折中方案（如果暂时啃不动 C++）

**先做 L1/L2，把 L3 留到 V2**：

- Windows + Avalonia + 嵌入 + `SetWindowRgn`
- 能覆盖 95% 的视觉需求（无边框、圆角、透明、自绘标题栏、硬边轮廓）
- L3 的"边缘抗锯齿"用**局部技巧**补：在外壳窗口上叠一个 `WS_EX_LAYERED` 的装饰层窗口做抗锯齿边，游戏区仍是矩形子窗口。**外层轮廓做不到逐像素，但装饰元素可以。**
- 代价：将来要上 L3 时，得把 UI 从 Avalonia 迁到 WebUI——**这是一次不小的返工**

> 所以真正的决策点不是"哪个框架好"，而是：**你愿不愿意为了 L3 现在就吃 C++ 的门槛。**
> 愿意 → 直接走 3.5.1，一步到位；不愿意 → 走折中，接受将来返工。

---

## 4. 版本策略：锁 stable 之后还能自主更新吗

**能，而且这正是自编译的意义——更新节奏由你决定，不由 Microsoft 决定。**

旧版最痛的一点就是 `CreateWithOptionsAsync(browserExecutableFolder: null, ...)` 用的是系统 Evergreen 运行时，Edge 一更新，你的行为就可能变。自编译后这个问题消失。

### 4.1 更新机制（不复杂）

```bash
cd src
git fetch --tags
git checkout refs/tags/<新版本 tag>
gclient sync -D --with_branch_heads --with_tags
autoninja -C out/Release chrome
```

补丁在大版本跳跃时才需要 rebase（同一大版本内的小版本通常无冲突）。

### 4.2 建议节奏

| 层级 | 频率 | 动作 |
| --- | --- | --- |
| **大版本**（140 → 144） | 每 2–3 个 Chrome 大版本，约 3–6 个月 | 重编 + rebase patch + 跑全套验收 |
| **小版本**（140.0.7339.80 → .207） | 有安全公告时 | 重编（patch 不动）+ 快速回归 |
| **0-day** | 随时 | 跟官方小版本，48 小时内出包 |

### 4.3 三个必须知道的坑

1. **安全债会累积**。Chromium 每 4 周一个大版本，中间常有 0-day。锁死在某一版超过 3 个月，等于把用户的浏览器暴露在已知漏洞里——而这是要登录游戏账号的浏览器。

2. **扩展生态有最低版本要求**。Chrome Web Store 上的插件会声明 `minimum_chrome_version`，MV3 的新 API 也在演进。内核太旧，新插件会直接拒绝加载。

3. **MV2 已经死了**。太郎是 **MV3**（用 `side_panel`），这点是好事；但如果你锁的版本太老反而可能不认某些 MV3 字段。**建议锁 2025 年之后的 stable**。

### 4.4 结论

**锁大版本线，跟安全小版本。** 记在 `chromium/VERSION`：

```
chromium=140.0.7339.207      # 当前锁定
policy=track-minor-security  # 小版本跟安全修复
next-major-review=2027-01    # 下次评估跳大版本
```

---

## 5. 决策记录

| 问题 | 结论 |
| --- | --- |
| 异形档位 | ✅ **L1 / L2 / L3 全要** → 排除进程外嵌入，走 §3.5.1 |
| 跨平台节奏 | ✅ Windows 首发，跨平台预留 |
| 扩展完整度 | ✅ 必须完整（太郎依赖 `chrome.debugger` + `chrome.sidePanel`）→ 排除 CEF / Electron |
| 外壳形态 | ⬜ **待定**：Views + WebUI 一步到位（吃 C++），还是 Avalonia 折中（将来返工） |
| 版本策略 | ✅ 锁大版本线，跟安全小版本（§4.4） |

### 下一个必须做的决定

不是"用哪个框架"，而是：**现在吃不吃 C++ 的门槛。**

| 选择 | 得到 | 失去 |
| --- | --- | --- |
| Views + WebUI 一步到位 | L1+L2+L3 全满足、跨平台顺带、扩展零适配 | 需要先掌握 `views::View` / `Widget` / WebUI 集成 |
| Avalonia 折中 | 3 个月内能出可用版本 | L3 外层轮廓做不到，将来要迁 UI |

> 我的判断：**既然 L3 和跨平台都在需求里，返工成本比学习成本高。** 建议直接走 Views + WebUI，但**分阶段落地**——先用最薄的 Views 容器跑通"窗口 + 一个 WebContents"，再逐步把 WebUI 界面堆上去。
