# 08 · 扩展 API 缺口实测：CEF alloy vs Chrome Stable vs 旧版手补

> 2026-10-27 实测。两侧都是 **Chromium 156.0.8078.48**（本机 Chrome Stable
> 与 CEF 包版本号完全相同），同一个探针扩展、同一份测试用例。
> 脚本：`harness/tools/probe_surface.py`，原始结果 `harness/out/surface_compare.md`。

## 一、结论先说

1. **命名空间表面：CEF alloy 和 Chrome Stable 差异 0 个**（32 项全一致）。
2. **功能层：28 项调用里只有 2 项结构性失效**，都集中在 `tabs` / `windows`
   ——因为 CEF 没有 Chrome 的标签/窗口模型。其余 26 项行为一致。
3. 旧版在 WebView2 上手补了 **9 个命名空间**；在 CEF 下只剩 **3 类**要补。
   **能省掉约 1100~1400 行**。

## 二、表面层：0 差异

```
action alarms bookmarks contextMenus cookies debugger declarativeNetRequest
downloads extension history i18n identity idle management notifications
offscreen permissions power privacy proxy runtime scripting sessions
sidePanel storage tabCapture tabs webNavigation webRequest windows
```

32 项里 Chrome 和 CEF **逐个相同**。两边都「无」的两个是探针自身条件问题：

* `commands` —— 探针 manifest 没声明 `commands` 键；
* `userScripts` —— Chrome 138+ 需要用户手动打开「允许用户脚本」，
  Chrome Stable 上同样是 undefined。

## 三、功能层：只有 tabs / windows 结构性失效

| 调用 | Chrome Stable | CEF alloy | 判定 |
| --- | --- | --- | --- |
| `tabs.query({})` | array(1) | **array(0)** | 无 tab 对象 |
| `tabs.query(active)` | array(1) | **array(0)** | 无 tab 对象 |
| `windows.getAll({})` | array(1) | **array(0)** | 无窗口对象 |
| `windows.getCurrent()` | OK | **ERR No current window** | 无窗口对象 |
| `tabs.get(1)` | ERR No tab with id: 1 | ERR 同 | 一致（都没这个 tab） |
| `scripting.executeScript` | ERR No tab with id: 1 | ERR 同 | 一致 |
| `action.setBadgeText` | OK | **OK** | 白送 |
| `action.getBadgeText` | OK 1 | **OK 1** | 白送 |
| `bookmarks.search` / `getTree` | OK | **OK**（需宿主镜像，见下） | API 白送，数据要镜像 |
`| `debugger.getTargets` | OK array(4) | **OK array(2)** | API 白送；但 page 目标的 `attached` 恒真，要垫片（见下） |
| `sidePanel.getOptions` | OK | **OK** | 白送 |
| `tabCapture.getCapturedTabs` | OK array(0) | **OK array(0)** | 白送 |
| `storage.local` / `session` 往返 | OK | **OK** | 白送 |
| `declarativeNetRequest.getDynamicRules` | OK | **OK** | 白送 |
| `management.getAll` / `permissions.getAll` | OK | **OK** | 白送 |
| `downloads.search` / `alarms.getAll` | OK | **OK** | 白送 |
| `idle.queryState` / `runtime.getPlatformInfo` | OK | **OK** | 白送 |
| `cookies.getAll` / `history.search` | OK（条数不同） | OK（条数不同） | 只是数据状态不同 |
| `i18n.getUILanguage` | zh-CN | **en-US** | 内核 locale 设置问题，可改 |

**只有 `tabs` / `windows` 是真缺口，其余全是数据状态或配置差异。**

### 2026-10-31 补充：外壳实际跑在 CHROME runtime

上面整节测的是 alloy。外壳用的是 `CEF_RUNTIME_STYLE_CHROME`，重新实测
（`harness/tools/probe_extension_window_model.py`，连续两次通过）：

- `tabs.query({})` / `tabs.query({active:true,lastFocusedWindow:true})`
  返回 **1 个真实 tab**，`id` / `windowId` / `active` / `status` 齐全；
- `windows.getAll({})` 返回 1 个 `type=popup`、`focused=true` 的窗口，
  `windows.getCurrent()` 正常，窗口 id 与 tab 的 `windowId` 一致；
- `tabs.getCurrent()` 在 service worker 里返回 `undefined`（与 Chrome 一致）；
- `i18n.getUILanguage` 为 `zh-CN`。

所以旧版为 `tabs` / `windows` 写的语义垫片**不需要补**；alloy 下的空数组
结论只适用于 alloy。

2026-11-02 补一条边界：上面测的时候**没有扩展界面开着**。API 本身齐全不等于
拓扑等价——外壳自绘的 popup / 侧栏在内核里也是一个窗口 + 一个标签页，它一显示
就抢走活动位，`tabs.query({active:true,lastFocusedWindow:true})` 会从游戏页翻到
`chrome-extension://…/popup.html`（`windows.getAll` 还会同时报两个
`focused:true`）。要补的不是 API，是一层「用户在看哪个页面」的窄过滤，见
docs/12 第六节和 `page_script.cc` 的 `kExtensionUiShimTemplate`。

## 四、旧版手补的 9 个命名空间，在 CEF 下还剩几个要补

旧版在 WebView2 上手补的（`Extension*Script.cs` / `*Broker.cs` / `ManifestPolicy`）：

| 命名空间 | 旧版补了什么 | CEF 实测 | 还要补吗 |
| --- | --- | --- | --- |
| `tabs` | query/get/update/sendMessage/zoom | alloy 空数组；CHROME runtime 下返回真实 tab | **不用** |
| `windows` | get/getCurrent/update | alloy 空/报错；CHROME runtime 下返回真实窗口 | **不用** |
| `action` | setIcon/setBadgeText/onClicked | setBadgeText 正常 | **只补 UI + onClicked 派发** |
| `sidePanel` | setOptions/getOptions/open | getOptions 正常、open 报错 | **只补 UI 宿主** |
| `bookmarks` | search/get | 原生 API 正常，但数据源是内核自己的 Bookmarks 文件 | **不用补 API；宿主启动时写原生镜像** |
| `debugger` | attach/detach/sendCommand | attach/sendCommand 原生可用；**`getTargets()` 的 `attached` 在网页目标上恒为 true**（2026-11-02 两份实测），太郎那类先去重的扩展会被带偏 | **补标志位垫片**（见 `page_script.cc` 的 `installDebugger`） |
| `tabCapture` | getMediaStreamId/onStatusChanged | getCapturedTabs 正常 | 依赖 tabs，暂缓 |
| `userScripts` | 自建 isolated world 运行时（808 行） | 需偏好开关 | **改用 `chrome.scripting` 或开偏好** |
| `runtime` 消息过滤 | 打补丁滤掉宿主传输消息 | 原生 | **不用** |

`bookmarks` 的差别不在 API 而在数据源：内核读的是
`<profile>/Default/Bookmarks`，宿主的书签在 `bookmarks.json`。CEF 156 没有
`Bookmarks` CDP 域（`Bookmarks.getTree wasn't found`），运行中改文件也不会
被重载，所以新版的方案是**启动时把宿主树写成原生 Bookmarks 镜像**
（`core/bookmark_native_mirror.*`），扩展照常调用原生 `chrome.bookmarks`。
镜像是一次性的：本次运行内新建/删除的书签要等下次启动才反映到扩展侧。

## 五、还要补多少（工作量估算，以旧版代码为标尺）

| 要补的块 | 旧版对应代码 | 新做估算 |
| --- | --- | --- |
| ~~`tabs` / `windows` 语义垫片~~ | `ExtensionWindowsScript` 47 + `ExtensionTabAudioScript` 76 + zoom 部分 | **0**（CHROME runtime 原生可用，2026-10-31 复核） |
| 扩展栏 UI（图标 / badge / 点击派发） | `ExtensionActionStateScript` 81 + `MainWindow.ExtensionActions` 248 | 330~400 行 |
| popup 宿主（含定位、关闭、复用） | `BrowserPopupService` + `.ExtensionWindows` 845 | 600~800 行 |
| 侧边栏宿主 | `BrowserPopupService` 的 dock 部分 + SidePanel 相关 | 250~350 行 |
| `contextMenus` 宿主（旧版没做） | — | 100~150 行 |
| `commands` 快捷键（旧版没做） | — | 50~80 行 |
| **合计** | | **约 1500~2000 行** |

对比旧版为扩展手补的总量（约 2900 行）：**CEF 下少约 900~1400 行**，
省掉的正是 `debugger` / `userScripts` / `runtime` 这几块（`bookmarks` 只省掉
API 垫片，仍需一份启动镜像）。

## 六、关键认知

**缺口不在 API，在窗口模型。**

`chrome.action.setBadgeText` 能调通，但没有工具栏去显示这个 badge——
外壳现在通过 CDP 连扩展的 service worker 把 badge 读出来自己画
（`extension_badge.h`），但 `setIcon` 换过的图标仍然读不到；
`chrome.bookmarks.getTree` 能拿到树，但没有书签栏去渲染；
`chrome.debugger.attach` 能用，但没有 DevTools 面板去呈现；`getTargets()` 里网页
目标的 `attached` 也**不反映真实会话**（受控量：本地页从没被 attach 过就报 true，
扩展自己 detach 完还报 true），所以「API 可用」不等于「扩展能直接用」——太郎的
去重判断正是靠这个标志，垫片见 `page_script.cc` 的 `installDebugger`。

所以「还要补多少」的答案永远是：**补 UI，不是补 API**。
而这些 UI 在 WebView2 上一样要补——**这一块迁移不省，也省不掉**。

`chrome.action.onClicked` 是个例外：CEF 没有图标可点，宿主也没法通过 CDP
触发（`Extensions.triggerAction` 要求 `tab` target，CEF 没有）。所以这个
事件必须由宿主在自己的扩展栏里派发。
