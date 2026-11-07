# 06 · 内核路线：转向 CEF（chrome 风格 + native 宿主）

> 状态：2026-10-27 用户拍板走 CEF，已跑通。**本文只记录已核实的事实**，
> 未经实测的推测会明确标注。
>
> **2026-10-27 二次修正**：一度以为 chrome runtime 会额外造一个完整 Chrome
> 窗口、自绘外壳只能退到 alloy。**复查后推翻**——多余窗口的真因是 profile
> 的会话恢复（`exit_type: Crashed` + `Sessions/`）。现行配置是
> **`CEF_RUNTIME_STYLE_CHROME` + `SetAsChild`**，详见「事实 1」。

## 一、决策

| | 原方案 | 现方案 |
| --- | --- | --- |
| 内核 | 官方预编译 Chromium（外部进程） | CEF 156（进程内 `libcef.dll`） |
| runtime style | — | **chrome**（native 宿主 + `SetAsChild`） |
| 宿主方式 | — | native（**不用** Views，否则没法自绘） |
| 驱动方式 | CDP over WebSocket | 直接 C++ 调用（`CefClient` 回调） |
| 外壳 | 纯 Win32 + Direct2D | **不变** |
| 决策依据 | 异形自由度最高 | **跨平台优先** |

用户原话选项：**「跨平台优先，换 CEF」**。

## 二、源码级事实（决定了架构）

### 事实 1：chrome 风格能嵌进自绘外壳——先前的「嵌不进」是误判

> **2026-10-27 二次修正。** 这一节原来写的是「chrome runtime 必须有 Views
> 窗口，所以会多一个完整 Chrome 窗口，自绘外壳无法成立」。**那个归因是错的**，
> 是用户质疑后复查才发现的。真正原因是 profile 的**会话恢复**。
> 下面保留完整的排查过程，因为踩过的坑值得记。

#### 先厘清两个正交的轴

CEF 的窗口配置有**两个互相独立的维度**，很容易混为一谈：

| 轴 | 取值 | 由谁决定 |
| --- | --- | --- |
| **宿主方式**（hosting） | native（`CefWindowInfo` + 原生 HWND） / Views（`CefWindow` + `CefBrowserView`） | 你用不用 Views API |
| **运行时风格**（runtime style） | Alloy（content 层） / Chrome（chrome UI 层） | `CefWindowInfo.runtime_style` 或 `CefWindowDelegate` / `CefBrowserViewDelegate` |

`include/internal/cef_types_runtime.h` 原文明确支持 native + chrome 这个组合：

> Windowless rendering will always use Alloy style. **Windowed rendering with a
> default window or client-provided parent window can configure the style via
> `CefWindowInfo.runtime_style`.** Windowed rendering with the Views framework
> can configure the style via `CefWindowDelegate::GetWindowRuntimeStyle` and
> `CefBrowserViewDelegate::GetBrowserRuntimeStyle`.

`include/internal/cef_types_win.h` 里 `cef_window_info_t::runtime_style` 字段
的注释也是同一句意思。所以 **native 宿主 + chrome 风格是官方支持的配置**，
不是退化路径。

#### 那个「多出来的完整 Chrome 窗口」到底是什么

最初观察到的是：一次 `CreateBrowser` 之后，屏幕上多一个带标签栏的
`Chrome_WidgetWin_1`，标题「<页面标题> - Chromium」，CDP 里多一个 page target，
`OnAfterCreated` 只回调一次。当时还抓到一句日志：

```
WARNING:cef\libcef\browser\chrome\chrome_browser_delegate.cc:531]
Creating a chrome browser without a client
```

于是归因为「chrome 层自己造了个没有 client 的 browser」。**这个推理错在
把相关性当因果**：那确实是一个没有 client 的 chrome browser，但它不是
chrome runtime 为宿主额外造的，而是 **SessionService 恢复出来的**。

决定性证据是 A/B 对照（同一份 exe、同样的 `CHROME` + `SetAsChild`）：

| 条件 | page target | 多余顶层窗口 | 多余窗口标题 |
| --- | --- | --- | --- |
| profile 里有 `Sessions/Session_*` | **2** | **1** | `グランブルーファンタジー - Chromium`（**上次的游戏页**） |
| 清空 `Sessions/` + `Sessions_Encrypted/` | **1** | **0** | — |

配套证据：

* `Preferences.profile.exit_type` 是 **`Crashed`**（开发期反复 `taskkill /F`）；
* `Preferences.sessions.event_log` 里有一串 `{"crashed": true}` 紧跟
  `{"restore_browser": true}` + `{"tab_count": N, "window_count": N}`，
  而且 **N 每次运行都变大** —— 和「多余窗口数逐次递增」的现象完全吻合；
* 加日志验证 `CefLifeSpanHandler::OnBeforePopup` **一次都没被调用**，
  所以跟「默认弹窗」也没关系。

**结论**：`CHROME` + `SetAsChild` 本来就是干净的（1 个 page target、
0 个多余窗口、内容区 inset = 0、画面正常渲染）。看到的多余窗口是
「上次异常退出 → 本次恢复上次标签」，恢复出来的 browser 由 CEF 内部创建、
**不带我们的 `CefClient`**，所以回调全都不触发，外壳根本不知道它存在。

#### 永久修复

外壳是单页应用容器，**不需要标签恢复**。`cef_host.cc` 里
`PurgeSessionRestoreState()` 在 `CefInitialize` 之前把
`<profile>/Default/Sessions*` 下的会话文件删掉（只删文件、不删目录），
再加 `--disable-session-crashed-bubble` 压掉「上次异常退出」的提示条。

必须在 `CefInitialize` **之前**做——profile 一旦打开，`Sessions/` 就已经被
`SessionService` 读进内存，再删没用。

回归验证（连续三次强杀重启）：

```
[cef] 已清掉 2 个会话恢复文件（防止上次强杀后被恢复成独立窗口）
采样点 88 个，峰值 0 个多余窗口
CDP targets: 共 5 个 / page 1 个
```

#### 那为什么不干脆走 Views（`CefWindow` + `CefBrowserView`）？

因为 Views 会**换掉整个外壳**，而且换完就没法自绘了：

* Views 宿主必须用 `CefWindow`（`views::Widget` 顶层窗口）当外壳窗口，
  我们的 Win32 窗口就不存在了；
* CEF 公开的 Views API 里**没有任何绘制回调**：`CefView` 47 个方法、
  `CefViewDelegate` 11 个方法，没有一个是 `OnPaint` 之类；也没有让客户端
  自定义 `CefView` 子类的工厂；
* 能用的控件只有 `CefPanel`（纯布局容器）/ `CefLabelButton` /
  `CefTextField` / `CefScrollView` / `CefMenuButton`。图片只能塞 `CefImage`
  到按钮/标签上，**没有九宫格拉伸**。

也就是说走 Views 等于放弃 Direct2D 贴图边框 + 标题栏，而「边框和标题栏的
图片我准备好了，贴图渲染」是明确需求。**Views 这条路直接排除。**

#### `use_views_default_popup` 是干什么的（顺带澄清）

`CefSettings.use_views_default_popup`（`CEF_API_ADDED(14600)`）原文：

> If true use a Views (bare-bones) window instead of a Chrome UI window when
> creating **default popups** for Chrome style **native-hosted** (non-Views)
> browsers. This applies when `CefLifeSpanHandler::OnBeforePopup` has not been
> implemented to provide parent window information for the new popup.

只影响**默认弹窗**，而且只在 `OnBeforePopup` 没给父窗口时生效。我们在
`OnBeforePopup` 里已经接管了弹窗：默认把弹窗 browser 挂到外壳自绘的顶层
窗口内容区（`PopupMode::kWindow`，`window_info.SetAsChild(宿主窗口, ...)`），
所以这个开关对我们没有实际作用——**不要开**。`kChild`（收进游戏区）只留作
诊断对照。

`OnBeforePopup` 的默认弹窗矩阵（`cef_life_span_handler.h` 原文）：

| 父 browser 配置 | 默认弹窗 |
| --- | --- |
| Views-hosted parent | Views-hosted popup |
| Native-hosted **Alloy** style parent | native popup window |
| Native-hosted **Chrome** style parent | **Chrome UI popup window**；`use_views_default_popup=true` 时改为 Views-hosted popup |

#### 三种嵌入模式的实测对照（修正后）

| 配置 | page target | 多余顶层窗口 | 结论 |
| --- | --- | --- | --- |
| `CHROME` + `SetAsChild`（**现行默认**） | **1** | **0** | 采用 |
| `CHROME` + 顶层窗口 + 外壳 `SetParent` 收养 | 6 | 3 | 没必要，收养会让 chrome 层重建窗口 |
| `ALLOY` + `SetAsChild` | 1 | 0 | 也能用，`chrome.*` 表面实测与 chrome 风格一致；仅留作诊断 |

`GRANCYPHER_CEF_EMBED={child|reparent|alloy}` 可以切换，默认 `child`。

### 事实 2：alloy 的扩展能力和 chrome 完全一样（实测，别再凭印象）

这一条纠正了先前的一个错误判断。曾经以为「alloy runtime 的 chrome.* 覆盖不全，
`chrome.debugger` / `chrome.sidePanel` 用不了」——**在 CEF 156 上不成立**。

原因在 CEF 自己的版本变更里：

> Starting with the **M125** release the Alloy runtime has been split into
> separate style and bootstrap components. Both Chrome style and Alloy style
> browsers/windows can now be created while using the **Chrome bootstrap**.
> The Alloy bootstrap has been **removed** starting with the **M128** release.
>
> —— CEF issue #3685

也就是说 **M128 之后只剩一套 Chrome bootstrap**，「alloy」仅仅是**窗口风格**，
不再是「另一套精简运行时」。扩展系统、`chrome.*` API 表面完全共用。

实测方法（脚本在 `harness/tools/probe_extension.py`）：用 CDP 的
`Extensions.loadUnpacked` 装一个**声明了全套权限**的探针扩展，连到它的
service worker 里 `Runtime.evaluate` 枚举 `Object.keys(chrome)`。

结果（alloy 与 chrome 两种风格**逐字一致**）：

```
有(30): action alarms bookmarks contextMenus cookies debugger
        declarativeNetRequest downloads extension history i18n identity
        idle management notifications offscreen permissions power privacy
        proxy runtime scripting sessions sidePanel storage tabCapture tabs
        webNavigation webRequest windows
缺(3):  commands search userScripts
```

* `commands` 缺是因为探针没声明 `commands` 这个 manifest 键；
* `search` 不是真实存在的扩展命名空间（是探针里凑数的）；
* `userScripts` 在 Chrome 138+ 需要用户手动打开「允许用户脚本」开关，
  属于偏好门控，不是 runtime 门控。

**结论**：`chrome.debugger`、`chrome.sidePanel`、`chrome.tabCapture`、
`chrome.scripting` 在两种风格下**全都存在**。旧版那批 monkey-patch
大概率可以直接删掉，而不是换个地方继续绕。

> **2026-10-27 复测（chrome 风格）**：切到 `CHROME` + `SetAsChild` 之后用
> `probe_surface.py --embed child` 重跑一遍，结果与上表**逐项一致**——
> 32 个命名空间、缺 `userScripts`/`commands`、功能失败项仍是
> `tabs.get(1)` / `scripting.executeScript` / `userScripts.getScripts`。
> 也就是说**换风格不改变 `chrome.*` 的表面**；风格影响的是 chrome 层
> 内部功能（策略、扩展安装路径、DevTools 之类），不是 API 有无。

### 事实 3：CEF 156 已经**没有** CEF 层的扩展 API

`CefRequestContext::LoadExtension`、`cef_extension.h`、`cef_extension_handler.h`
在 CEF 156 里**全部不存在**（`include/` 里 `cef_download_*` → `cef_drag_*` →
`cef_file_util.h` 中间是空的，上游仓库同提交也一样）。`CefExtension` 在
`libcef_dll/` 里也搜不到。

所以装扩展只剩 Chromium 自己的路径：

| 路径 | CEF 156 下是否可用 |
| --- | --- |
| `--load-extension` 命令行 | ❌ Chromium 137 起失效，142+ 连 `--disable-features=DisableLoadExtensionCommandLineSwitch` 都救不回来 |
| **CDP `Extensions.loadUnpacked`** | ✅ **实测可用**，需要 `--remote-debugging-port` + `--enable-unsafe-extension-debugging` |
| 注册表企业策略 | 未测（需要 chrome 层 policy 支持，CEF 未必接） |
| 直接写 `Preferences` | 未测（可能受签名/HMAC 校验限制） |

`Extensions` 域在 CEF 156 里暴露了 8 个命令，两种风格都一样：

```
triggerAction, loadUnpacked, getExtensions, uninstall,
getStorageItems, removeStorageItems, clearStorageItems, setStorageItems
```

这正好覆盖旧版 `ExtensionCaptureBroker` / `TarouSilentDebuggerScript` 里
那些「用 JS 硬读写 `chrome.storage.session`」的活儿——新版直接由外壳调 CDP 做。

### 事实 4：扩展的 popup / 侧边栏，CEF **两种风格都给不了**，必须宿主自己做

API 存在 ≠ UI 存在。实测（同一个探针扩展，两种风格各跑一遍）：

| 调用 | alloy 风格 | chrome 风格 |
| --- | --- | --- |
| `chrome.sidePanel.setOptions` / `getOptions` | ✅ ok，返回 `{"enabled":true,"path":"panel.html"}` | ✅ ok |
| `chrome.sidePanel.open` | ❌ `No current window` | ❌ ``may only be called in response to a user gesture`` |
| `chrome.action.openPopup` | ❌ `Could not find an active browser window` | ❌ **`Browser window has no toolbar`** |
| CDP `Extensions.triggerAction` | ❌ `Action can only be triggered on a tab target` | ❌ 同样 |
| CDP `Target.createTarget("chrome-extension://<id>/popup.html")` | ✅ **标题 `PROBE_POPUP_OPENED`，页面正常跑** | ✅ 同样 |

两个关键事实：

* **CEF 的 target 里没有 `tab`**（只有 `service_worker` / `page`，chrome 风格还多
  几个 `browser_ui`）。所以 `Extensions.triggerAction` 这条路在 CEF 上永远走不通。
* **chrome 风格也没有工具栏**（`Browser window has no toolbar`）。所以「换 chrome
  风格就能点图标弹 popup」不成立——native 宿主的 chrome 风格只提供 chrome 层
  的 API，不提供 chrome 层的 UI；扩展图标依旧没有落脚点。

**结论**：扩展 popup 和侧边栏必须由外壳自己实现。这不是 alloy 的缺陷，
而是 CEF 整体没有 Chrome 的窗口/标签/工具栏模型。

好在**退路是通的**：外壳自己开一个子浏览器加载
`chrome-extension://<id>/popup.html`，实测页面正常加载、扩展 API 在里面可用。
侧边栏同理——`setOptions/getOptions` 能读到扩展声明的 `path`，外壳按这个路径
自己开一条侧栏即可。

这和旧版的做法完全一致：旧版在 WebView2 下也是自己开 `BrowserPopupWindow`
承载弹窗、自己画侧边栏（`BrowserPopupService` / `SidePanelHostProbe`）。
所以这一块是**照旧版重写**，不是新增负担。

### 事实 5：chrome runtime 做不了逐像素异形

`CefWindowInfo::SetAsWindowless` 里是硬编码的：

```cpp
void SetAsWindowless(CefWindowHandle parent) {
  windowless_rendering_enabled = TRUE;
  parent_window = parent;
  runtime_style = CEF_RUNTIME_STYLE_ALLOY;   // ← 强制切回 alloy
}
```

不是传闻，是 API 实现里写死的。OSR（离屏渲染）只有 alloy runtime 有。

**结论**：L3 逐像素异形（镂空轮廓、任意 alpha 形状）在 chrome runtime 下做不到。
异形只能到 L1/L2（无边框 + 自定义布局 + `SetWindowRgn` 二值区域）。用户已接受。

### 事实 6：CEF 的 Views 层没有绘制回调

`include/views/cef_view_delegate.h` 的全部虚方法：

```
GetPreferredSize  GetMinimumSize  GetMaximumSize  GetHeightForWidth
OnParentViewChanged  OnChildViewChanged  OnWindowChanged  OnLayoutChanged
OnFocus  OnBlur  OnThemeChanged
```

**没有 `OnPaint`，没有任何 canvas / 绘制接口。** Views 只能组合内置控件
（`CefPanel`、`CefLabelButton`、`CefTextfield`、`CefScrollView`…）加
`SetBackgroundColor` / `SetThemeColor`。

**结论**：`CefWindowDelegate::IsFrameless()` 这条「官方关掉 Chrome UI」的路，
关掉之后你也画不出自定义外观。所以外观定制**必须**走 Win32 外壳 + 嵌入 browser
窗口 + 裁掉 Chrome 自带 UI。

## 三、最终架构

```
外壳顶层窗口（WS_POPUP + Direct2D 自绘）        ← 不变
└── 容器窗口（裁剪框）                            ← 不变
    └── CefBrowserHost::GetWindowHandle() 返回的 HWND
        └── Chrome_RenderWidgetHostHWND（网页内容区）
```

`CefWindowInfo.runtime_style = CEF_RUNTIME_STYLE_CHROME`
`CefWindowInfo.SetAsChild(容器窗口, rect)`
然后用和 `kernel_content_inset.cc` 完全相同的办法量 inset、把 browser 窗口
往左上顶出去、让容器裁掉 Chrome 自带的标题栏。

**`grancypher/host/` 里已有的三块逻辑可以原样复用**：
- `kernel_content_inset.{h,cc}` —— 量 inset，不用改一行
- `window_embed.{h,cc}` —— 裁剪容器与布局，不用改一行
- `shell_renderer.{h,cc}` + `shell_theme.h` —— Direct2D 自绘，不用改一行

需要重写的只有「内核启动」那一层：`kernel_process.{h,cc}`（CreateProcess + 等窗口）
换成 CEF 的 `CefInitialize` + `CefBrowserHost::CreateBrowser`。

## 四、与旧方案的差异

| 维度 | 完整 Chromium + CDP | CEF chrome runtime |
| --- | --- | --- |
| 内核窗口来源 | `EnumWindows` 按 PID 找 | `browser->GetHost()->GetWindowHandle()` |
| 通信 | CDP over WebSocket，要序列化 | 直接 C++ 虚函数回调 |
| 请求拦截 | 只能 CDP | `CefResourceRequestHandler`（P1 深度缓存不用改内核） |
| 扩展加载 | CDP `Extensions.loadUnpacked` | `CefRequestContext::LoadExtension`（待实测） |
| 进程管理 | 自己管（`CreateProcess` / `TerminateProcess`） | CEF 自己管 |
| 分发体积 | Chrome 全量 ~350 MB | `libcef.dll` **294 MB** + 资源 ~30 MB |
| 版本节奏 | 直接换 Chrome 版本 | 跟随 CEF 发布（滞后 stable 数周） |

## 五、跨平台的真实含义（要打折）

CEF 让**内核**跨平台：`GetWindowHandle()` 在 macOS 返回 `NSView`、Linux 返回
`GtkWidget`，`CefClient` 那套回调三平台一致。

但**外壳**仍然是每个平台一套：Win32 → Cocoa → GTK。CEF 不解决外壳。

想让外壳也免费跨平台，只有一条路：**外壳 UI 用 Web 技术画**（HTML/CSS/JS 跑在
另一个 `CefBrowserView` 里）。代价是放弃 Direct2D；而且窗口本身镂空（异形）仍然
要平台特定 API。

这一条暂不决策，等内核跑通再说。

## 六、待验证（按优先级）

1. **`libcef_dll_wrapper` 能不能用 zig 编出来** —— CEF 官方只支持 MSVC / clang-cl，
   本机没有 VS。这是最大的风险点。
2. **chrome runtime + `SetAsChild` 是否真的生效** —— 官方文档说是支持，但要实测
   `GetWindowHandle()` 拿到的窗口是不是真的是我们的子窗口。
3. **chrome runtime 下 Chrome 自带 UI 有多少** —— 用 inset 量出来，看要裁多少。
4. **扩展加载** —— `CefRequestContext::LoadExtension` 在 chrome runtime 下的行为。
5. **`libcef.lib`（MSVC 格式导入库）能不能被 zig 的 LLD 链接**。

## 七、CEF 包的实际构成（156.0.14）

```
libcef.dll              294 MB   核心
chrome_elf.dll          2.8 MB   崩溃上报
libcef.lib               65 KB   导入库（MSVC COFF）
dxcompiler.dll           26 MB   WebGPU 的 DX 编译
d3dcompiler_47.dll      4.7 MB   HTML5 canvas / WebGL
vk_swiftshader.dll      5.4 MB   软件渲染回退
vulkan-1.dll            1.0 MB
v8_context_snapshot.bin 753 KB
icudtl.dat / *.pak / locales/   资源（220 个 locale）
libcef_dll/             213 个 .cc  必须编进项目（wrapper 层）
```

编译 `libcef_dll_wrapper` 需要的选项（已试出来的）：

```
-std=c++20               # include/base/cef_scoped_refptr.h 用了 std::same_as
-DWRAPPING_CEF_SHARED    # ctocpp/*.h cpptoc/*.h 的守卫
-I<CEF 根目录>            # 源码里写的是 #include "include/cef_base.h"
```

`cpptoc/test/` 和 `ctocpp/test/` 共 31 个文件不属于 wrapper 目标，不用编。

---

## 实测结论（2026-10-27，CEF 156.0.14 / Chromium 156.0.8078.48，Windows x64）

### 一、`libcef_dll_wrapper` 能用 zig 编出来

182 个 `.cc`（排除 `cpptoc/test/`、`ctocpp/test/`、`wrapper/cef_certificate_util_win.cc`）
全部编译通过，用 zig 自带的 clang + MinGW 头文件 + libc++，**不需要 Visual Studio**。
链接也通：`libcef.lib` 这个 MSVC 格式的导入库 LLD 能正常读。

三个必加选项：

```
-std=c++20
-DWRAPPING_CEF_SHARED
-DUNICODE -D_UNICODE     # 缺了它 *_win.cc 里 GetModuleFileName 展开成 ANSI 版
```

唯一编不过的是 `wrapper/cef_certificate_util_win.cc`：它用了 MSVC 专有的
`sprintf_s` 和 Win8+ SDK 才有的 `WINTRUST_SIGNATURE_SETTINGS`，MinGW 都没有。
它导出的 `ValidateCodeSigningAssert` 是加载 `libcef.dll` 前的代码签名校验，
失败就 FATAL。用桩顶掉即可（开发期本来就没签名）。

### 二、子窗口 inset = 0（chrome / alloy 两种风格都成立）

```cpp
CefWindowInfo info;
info.runtime_style = CEF_RUNTIME_STYLE_CHROME;   // 现行默认
info.SetAsChild(parent_hwnd, CefRect(...));
```

实测得到的子窗口：

```
Chrome_WidgetWin_1            style=0x56070000  size=1500x975  client=1500x975
  Chrome_RenderWidgetHostHWND style=0x56300000  size=1500x975  client=1500x975
  inset  left=0 top=0 right=0 bottom=0
```

**这是和外部 `chrome.exe --app` 最大的差别。** 外部进程的 app 窗口会在客户区
内部自绘一条 36px 的标题栏（见 `05-shell-embedding.md`），CEF 建出来的
子窗口**根本没有那条标题栏**——内容区严丝合缝等于窗口矩形。

于是 `05-shell-embedding.md` 里那套「顶出去 + 容器裁剪 + 运行时测 inset」
在 CEF 方案下**全部不需要**，`kernel_content_inset.cc` 和 `window_embed.cc`
已退出构建。

`SetAsChild` 自己设的样式是 `WS_CHILD|WS_CLIPCHILDREN|WS_CLIPSIBLINGS|WS_TABSTOP|WS_VISIBLE`，
Chrome 会再加 `WS_THICKFRAME|WS_MINIMIZEBOX`，但因为 `client == window size`，
这些样式没有产生任何非客户区。

> **注意**：这条 `inset = 0` 对**两种风格都成立**。chrome 风格早先被误认为
> 「会因为必须有 Views 窗口而额外造一个完整 Chrome 窗口」，复查后推翻，
> 真因是会话恢复（事实 1）。现行选型是 **chrome 风格 + `SetAsChild`**。

### 三、窗口尺寸单位是 DIP，不是像素

`CefWindowInfo.bounds` 和 `CreateBrowser` 的 rect 都是 **DIP**，CEF 内部会乘
DPI 缩放（125% 下传 1200×780 得到 1500×975）。

所以外壳在 `OnAfterCreated` 里用 `SetWindowPos` 按**物理像素**再对齐一次，
避免两边各自取整差一两个像素。

### 四、无 GPU 环境必须关硬件加速

这台开发机是虚拟机，没有可用 GPU。不关的话 GPU 进程反复崩：

```
GPU process exited unexpectedly: exit_code=-2147483645
Failed to create shared context for virtualization
```

崩了之后画面合成不出来，窗口在屏幕上就是空的（`PrintWindow` 抓到全白/全黑）。
用 `--disable-gpu --disable-gpu-compositing` 强制软件渲染后正常。

外壳用环境变量 `GRANCYPHER_DISABLE_GPU=1` 切换，正式发行版默认走硬件加速。

### 五、消息循环：`PeekMessage` 不够

`multi_threaded_message_loop = false` 时，CEF 的内部任务队列（包括
`OnAfterCreated` 回调）只由 `CefRunMessageLoop` 或 `CefDoMessageLoopWork` 驱动。

在进入 `CefRunMessageLoop` 之前等内核窗口出现的那段时间，如果只
`PeekMessage + DispatchMessage`，表现是「等 20 秒内核窗口没出现，然后突然出现」。
必须同时调 `CefDoMessageLoopWork`。

### 六、`SetAsWindowless` 硬编码切回 ALLOY

`include/internal/cef_win.h`：

```cpp
void SetAsWindowless(CefWindowHandle parent) {
  windowless_rendering_enabled = TRUE;
  parent_window = parent;
  runtime_style = CEF_RUNTIME_STYLE_ALLOY;   // ← 强制
}
```

所以「chrome runtime + OSR」在 CEF 上不存在，不是传闻。逐像素异形只能靠
外壳贴图（见 `07-skin-textures.md`），这也正好与当前需求一致。

### 七、当前构建

```
bash grancypher/host/build_host.sh          # 产物 harness/out/grancypher_host.exe
CEF_ROOT=<cef 目录> CEF_WRAPPER=<.a 路径>     # 可覆盖默认路径
```

`libcef_dll_wrapper.a` 首次生成约 30 分钟，之后走缓存。
运行时依赖（`libcef.dll` 294 MB、`icudtl.dat`、`*.pak`、`locales/`）
由脚本用硬链接布置到 `harness/out/`，可以直接双击运行。
