# 12 · 扩展能力边界：CEF 156 到底能用到哪一层

> 2026-11-01 外壳更新：扩展侧边栏统一内嵌在主窗体最右侧，单窗口与双窗口共用；
> 不再创建外挂侧栏窗口。竖栏入口及扩展 `chrome.sidePanel.open()` 均接到此面板。
> 后者在扩展运行上下文中保留原生权限/用户操作检查，成功后读取对应 tab 的
> `getOptions`，将运行时路径转交外壳；每秒同步一次，重复 open 不关闭面板。
> 双窗口各有独立地址栏，显隐开关统一控制两条。回归探针：
> `probe_side_panel_api.py`、`probe_extension_surfaces.py`（含 `--split --left-rail`）、
> `probe_split_address_bars.py`（含 `--navigation`）。下方原始能力表记录未接外壳时的内核行为。

> 实测时间：2026-10-29。CEF 156.0.14 / Chromium 156.0.8078.48 / Windows x64。
> 探针：`harness/tools/probe_extensions.py`、`probe_ext_ui.py`、
> `probe_ext_windows.py`、`probe_ext_ui2.py`。
> 测试扩展：`D:\tmp\ext-test\popup-probe`、`D:\tmp\ext-test\sidepanel-probe`。

## 一、结论先写

| 能力 | 结果 | 说明 |
| --- | --- | --- |
| 装解包扩展 | ✅ | CDP `Extensions.loadUnpacked`（见 docs/09） |
| MV3 service worker | ✅ | target 里能看到 `service_worker`，事件正常 |
| content script 注入 | ✅ | 装完扩展后**下一次导航**才注入 |
| 扩展自己的 html 页面 | ✅ | `chrome-extension://<id>/xxx.html` 能渲染，`chrome.*` 权限齐全 |
| `chrome.tabs` / `storage` / `scripting` / `i18n` / `windows` | ✅ | 可用；CHROME runtime 下 `tabs.query` / `windows.getAll` 返回真实 tab / 窗口（`probe_extension_window_model.py`，2026-10-31 复核） |
| `chrome.action.setBadgeText` / `setIcon` | ✅ 返回成功 | 但**没有地方显示**（无浏览器 UI） |
| `chrome.action.openPopup()` | ❌ | `Could not find an active browser window.` |
| `chrome.sidePanel.open()` | ❌ | Promise resolve，但**不创建任何可见界面** |
| `chrome.contextMenus` / `alarms` / `cookies` / `webRequest` / `notifications` / `debugger` / `downloads` | ❌ | 未申请权限时不存在；即使申请，CEF 也没有对应实现 |
| 浏览器 UI（popup 气泡 / 侧边栏 / 角标） | ❌ | **只能外壳自己做** |

一句话：**扩展的「逻辑层」几乎全通，「界面层」一点都没有。**

## 二、为什么会这样

CEF 的 `CHROME` runtime 指的是**渲染风格**（和 alloy 的区别只是窗口边框与
`chrome.*` 覆盖面），**不是**把 Chromium 的浏览器 UI 一起搬过来。我们的外壳是
`Qt 窗口 + SetAsChild 原生子窗口`，browser 进程里根本没有 BrowserView / Toolbar /
SidePanel 这些 Views 组件——所以「在浏览器窗口里画一个气泡」这件事没有承载者。

实测证据（`probe_ext_ui2.py`，基线里没有任何扩展页面）：

```
===== action.openPopup() =====
  返回: {"ok": true, "error": null, "windowsBefore": 2, "windowsAfter": 2}
  新增 target: 无（只有 mobage 的 iframe）
  新增窗口:   [(34868858, 'Chrome_WidgetWin_1', '')]     ← 空窗口，无标题无内容

===== sidePanel.open() =====
  返回: {"ok": true, "error": null}
  新增 target: 无
  新增窗口:   [(5902362, 'Chrome_WidgetWin_1', '')]      ← 同样是空壳
```

注意 `ok: true` —— 这两个 API **不会报错**，只是什么都不画。所以不能靠返回值
判断「有没有弹出来」，只能数顶层窗口。

## 三、几个容易踩的细节

### 3.1 content script 只在导航时注入

第一次探针里 `dataset.popupProbe` 是 `null`：因为扩展是**在页面加载完之后**才
装上的，那次导航早就过去了。主动 reload 一次就正常：

```
---- reload 后的 content script ----
  {"url": ".../#top", "dataset": "1", "marker": true, "cs": null}
```

`cs: null` 不是失败：content script 跑在**隔离世界**（isolated world）里，
主世界读不到它的 `window.xxx`。要验证它执行过，得看它改的 DOM（`data-us`、
`#popup-probe-marker`），不能看全局变量。

### 3.2 权限没申请，API 就不存在

`popup-probe` 只申请了 `tabs/storage/scripting`，所以它页面里
`typeof chrome.sidePanel === 'undefined'`；而 `sidepanel-probe` 申请了
`sidePanel`，同一个 API 就存在。**探测 API 是否存在必须用声明了对应权限的
扩展**，否则会得出「CEF 不支持」的错误结论。

### 3.3 `Extensions.getExtensions` 与 SW 生命周期

MV3 的 service worker 空闲 ~30 秒就被回收，`Target.getTargets` 里就找不到它了。
想从 SW 里 evaluate 必须**在它刚起来的时候**，或者用 `Target.createTarget`
打开扩展页面把它唤醒——但唤醒本身会污染基线，所以探针分了两阶段做。

### 3.4 日志是追加的，`wait_for` 会匹配到上一轮

探针第二次跑出 `扩展 id: {}` 就是因为 `wait_for("扩展加载结束")` 命中了上一轮
留在日志里的那行，扩展其实还没装上。**所有基于日志的等待都要先记下文件长度，
只搜增量。**

## 四、外壳怎么补上「界面层」

既然 Chromium 不画，就由外壳画。做法见 `grancypher/host/extension_view.{h,cc}`：

1. 外壳再开**第二个 CEF 浏览器**，URL 指向
   `chrome-extension://<id>/popup.html`（或 panel.html）；
2. 这个浏览器用 `SetAsChild` 挂在一个 Qt 控件的原生子窗口上，和游戏区同一个
   机制——所以它天然盖在游戏画面上，不需要任何合成技巧；
3. 位置、大小、开关全由 Qt 控制：popup 贴在地址栏图标下方，侧栏贴游戏区右缘；
4. 顶部一条 26px 的 Qt 标题栏（名字 + ×），CEF 只占下面那块——标题栏要是也
   交给 CEF，关闭按钮就点不到了。

为什么不复用 `HostClient`：它的 `OnAfterCreated` 会无条件接管 `g_browser` /
`g_browser_window`、挂 CDP 通道和页面消息桥、重新对齐游戏区几何、触发
「主框架加载完成」。每一条对辅助浏览器都是错的。所以单独一个最小 `AuxClient`，
只做两件事：建好后按物理像素摆位置、销毁时通知外壳。

扩展 id 从哪来：Chrome 按**绝对路径**算 id，外壳不重复实现那套 SHA256，
直接从 `ExtensionHost::Snapshot()` 的 `extension_id` 取（`loadUnpacked` 的
返回值里就有）。

## 五、实测（外壳自绘 UI）

```
[app] 调试：打开扩展 popup Popup Probe
[app] ExtensionView::Open chrome-extension://ekinpba.../popup.html
[cef] 辅助浏览器请求已发出 slot=1
[cef] 辅助浏览器已创建 slot=1 id=2
```

截图确认：

* popup：贴在地址栏下方，360×520，标题栏「Popup Probe」+ ×，内容是扩展的
  API 探测表（action/tabs/storage ✓，contextMenus/alarms ✗），可滚动；
* 侧栏：贴游戏区右缘、整高，标题栏「侧边栏」+ ×，内容是 panel.html 的
  `hasSidePanel ✓` / `runtimeId` / 「向 SW 报一次」按钮，`panel-ready` 回执
  `{"ok":true}` —— 说明面板与 SW 的消息通道也是通的。
* 角标：地址栏的 Badge Probe 图标右上角出现红底白字「7」；随后在 SW 里
  把它改成「12」、再清空，地址栏分别在 5 秒内跟着变。

## 六、还没做的

1. **装扩展时自动打开「允许用户脚本」这道门**（可选）：现在靠用户在「扩展程序」
   详情页点一下开关，实测**会落盘**（`Secure Preferences` 的
   `extensions.settings[<id>].user_scripts_enabled`），一次点完长期有效。要不要在
   装载时替用户点开是个策略决定——这道门是 Chrome 138 起刻意加的，而且这份内核
   **没有命令行开关**、CDP 也没有 `Extensions.setUserScriptsEnabled`（实测：这份
   内核的 Extensions 域只有 loadUnpacked / uninstall / get|set|remove|
   clearStorageItems），唯一的通路是 chrome://extensions 上的 `developerPrivate`。

已补（2026-10-30 实测）：

* **「请启用『允许用户脚本』扩展设置」到底挡了什么**（2026-11-02 实测，
  `probe_userscripts_allow_toggle.py` + `probe_userscripts_persisted_profile.py`）：
  - 判据在 TM 后台里 —— `available: () => { try { return !!chrome.userScripts }
    catch { return false } }`，而且只在 `runtime_content_mode` 是 `userscripts` /
    `userscripts-dynamic` 时才说话（用户那份实测是 `userscripts-dynamic`）。所以
    这一行没骗人：内核确实没把 `chrome.userScripts` 挂给这个扩展。
  - 门关着时：后台里 `typeof chrome.userScripts === 'undefined'`。脚本列表、
    `✓ 已启用`、角标数全都照常显示，所以**这些都不能当「脚本跑了」的证据**——
    这也是为什么不能只看菜单有没有说话。
  - 在「扩展程序」详情页点 `#allow-user-scripts`（外壳内嵌的就是原生
    chrome://extensions；`GRANCYPHER_OPEN_EXTENSION_MANAGER=details` 是它的调试
    入口）：`developerPrivate` 报 `userScriptsAccess.isActive` 立刻翻真，**同一个
    还在跑的后台 15 秒之内就绑上了 `chrome.userScripts`，不用重开后台**；弹窗重载
    一次，横幅消失、两条脚本正常列出。坑：这个模式下 `getScripts()` 是 0（按需
    注入、不预注册），拿它当判据会得出反的结论——用户那份 profile 实测是 2 条。
  - **用户机器上这一行不是问题本身**：他 profile 里那条 `user_scripts_enabled`
    早就是 true；原样复制一份重启后 `chrome.userScripts` 是 `object`、
    `getScripts()` 报 2 条、横幅不在。可那一行「篡改猴没有访问此页面的权限」在
    开关开着、API 绑好、脚本注册上的情况下**照样出现**（见下面垫片那条的最后），
    所以他说的「老问题」是那一行，不是横幅。

已补（2026-10-30 实测）：

* **角标**：内核把扩展的 service worker 暴露成 CDP target
  （`/json/list` 里 `type=service_worker`）。`ExtensionBadgeWatcher` 连上它的
  page WS，执行 `chrome.action.getBadgeText` / `getBadgeBackgroundColor`，
  外壳把结果画在图标右上角。测试扩展设 `'7'` 时出现红底白字「7」，改成
  `'12'` 后 5 秒内更新，清空后消失。SW 睡着时 target 消失，这一轮不更新，
  保留上一次的角标。
* **角标按标签页读**（2026-11-01 实测修正）：上面那句 `getBadgeText({})` 是
  错的读法——它读的是全局值，而真实扩展只按标签页设（Tampermonkey 5.5.1 全篇
  只有一处 `setBadgeText({text, tabId})`），所以游戏页角标是 `2` 时外壳读到空
  串。改法：先挑出用户真正在看的**网页**标签页再按它读。不能直接用活动标签页：
  扩展自己的 popup / 面板在内核里也是标签页，一打开就抢走
  `lastFocusedWindow` 的活动位（实测开 CrxMouse 弹窗，`2` 立刻变空）。同时，
  同一个扩展的多个可读 target（SW + offscreen 后台页，后台页里连 `chrome.tabs`
  都没有）现在按扩展合并，只报 `ok` 的那一路能定角标，不再「谁排在最后谁
  说了算」。轮询间隔 1 秒，页面加载完 / 切活动窗格会踢一脚立刻补轮，并连打
  三轮（间隔 250ms）接住扩展随后算出的新值。
* **动态图标**（2026-11-02 实测）：`chrome.action.setIcon` 换的图标现在读得到，
  地址栏跟着变。做法是往扩展自己的后台里装一段记录器，把每笔 `setIcon` 的结果写进
  `chrome.storage.session` 的 `__grancypherIcon:<tabId|global>`，角标轮询同一轮里
  把它读回来，路径按 manifest 的 `web_accessible_resources` 还原成真实图片。
  关键还是**时机**：启动那一笔往往在轮询第一次碰到这个后台之前就写完了，事后补的
  记录器接不住（ZeroOmega 就是这个现象：竖栏一直挂 manifest 的静态图，直到用户
  切一次档才对）。所以装载那一路让内核先把新出生的 target 按在第一句之前
  （`Target.setAutoAttach{autoAttach, waitForDebuggerOnStart, flatten}` 三条都得给，
  少一条内核不收），认领这个扩展的后台，`Debugger.setBreakpointByUrl{lineNumber:0}`
  → `Runtime.runIfWaitingForDebugger` → 等 `Debugger.paused`，在它自己的栈帧里用
  `Debugger.evaluateOnCallFrame` 投记录器（冻住的 isolate 里 `Runtime.evaluate`
  不答话），最后无论成败都放行 + 拆断点。实测
  `probe_extension_startup_icon.py`：合成后台报告第一次写图标时记录器已经在，
  竖栏图标被换掉，事后兜底那一路没用上（`late patch used: False`），auto-attach
  也拆干净了（`auto-attach left armed: False`）。
  **一个必须分开的预算**：「等它出生」和「等它停在第一句」是两个互不相干的时刻，
  不能共用一个 deadline——启动期外壳同时在开窗口、建标签页，认领循环得逐个放行，
  出生能吃掉整个窗口。共用那次实测四轮里挂两轮，报 `等待 Debugger.paused 超时`
  然后退回事后那一路；拆成两段预算之后这一轮实测全部成立（上面那份报告就是
  拆开后的第一手数据，`grancypher_host.log` 里是
  `扩展后台出生 … 按住=是` 紧跟 `扩展图标记录器已抢先就位`）。
* **多扩展侧栏**：每个声明 `side_panel` 的扩展一个 tab，当前 tab 带 2px
  下划线；3 个测试扩展时 tab 栏 3 个按钮，点第二个后 URL 与内容都切到
  sidepanel-b。
* **点外部关闭**：游戏区走内核焦点回调、Qt 控件走应用级事件过滤器，见
  `PopupDismissWatcher`。
* **扩展页 `window.close()`**：`AuxClient` 在 `OnLoadEnd` 注入钩子，扩展页
  调 `window.close()` 时打哨兵日志，`OnConsoleMessage` 收到后
  `CloseBrowser(true)`，宿主收到 `on_closed` 收起 popup/侧栏。
* **扩展的「当前页面」垫片**（2026-11-02 实测）：上面角标那条只把**角标
  读取**修好了，Tampermonkey 的 popup 还是坏的。
  `harness/tools/probe_extension_active_tab_model.py` 量出来的成因：外壳把
  popup / 侧栏那个 browser 建出来之后（`take_focus=false` 的侧栏也一样抢），
  扩展上下文里 `tabs.query({active:true,lastFocusedWindow:true})` 就从游戏页
  翻到 `chrome-extension://…/popup.html`，SW 和界面页两个上下文一起翻；
  `windows.getAll` 还会同时报两个 `focused:true`——真 Chrome 不会这样。
  TM 判断「用户在看哪个页面」用的正是那一句，于是解析成它自己，弹窗里
  那一行变成灰的「篡改猴没有访问此页面的权限」。
  修法是 `page_script.cc` 的 `kExtensionUiShimTemplate`：装一层窄过滤，**只**
  改两类答案——「当前页面」这一类问法（`active` / `lastFocusedWindow` /
  `currentWindow` / `windowId`）里落在扩展界面上的那一条换成真正的网页 tab，
  界面页自己的 tab / 窗口从 `windows.getAll` / `getCurrent` / `getLastFocused`
  里摘掉，关于界面页的事件（`tabs.onActivated` / `onUpdated` /
  `windows.onFocusChanged` / `onRemoved`）不再递给扩展。`tabs.query({})` 这类
  不问「当前页面」的查询原样返回，不替扩展虚构它没问过的东西。装好之后两个
  上下文四个问法全部落回游戏页，`windows.getAll` 也只报游戏窗口一个。

  两个必须记住的坑（都是这一轮踩出来的）：

  - **注入只能用 `CefV8Context::Eval`**。`frame->ExecuteJavaScript` 在内核那边
    等于往页面塞一段 inline 脚本，而扩展页吃 MV3 默认 CSP
    （`script-src 'self'`），整段被拦，控制台只留一句
    `Executing inline script violates the following Content Security Policy
    directive`——第一版就是这么「装了但一行没跑」。
  - **`OnContextCreated` 这一拍 `chrome.tabs` 还没挂上来**。内核建好 V8 上下文
    之后才给这个扩展页面装扩展绑定，所以垫片取不到 `chrome.tabs`。现在由脚本
    自己 `setTimeout(16ms)` 重试（上限 200 次 ≈ 3.2 秒），实测第 1 拍之后就有，
    远在 popup 自己的第一次查询之前。

  **投两个上下文，不是一个**（2026-11-02 追加，因为第一版只装界面页没修好用户
  报的那一行）：

  - 只装界面页时，popup 自己解析到的确实是游戏页，但那一行「没有访问此页面的
    权限」还在。原因在 TM 自己的代码里：那句文案只出现在 `background.js`，
    菜单是后台算好递给 popup 的（`extension.js` 和 `action.html` 里 0 处命中）。
    后台里判的是「解析到的 tab 的协议在不在 `INTERNAL_PAGE_PROTOCOLS` 里」，
    SW 解析到 popup 就是 `chrome-extension:` → 那一行。所以**SW 不装就修不到
    用户看到的症状**。
  - SW 这一路走角标轮询已有的 CDP 通道：`PollOnce` 本来就连每个扩展 target 求值
    一次表达式，把同一段垫片拼在角标表达式前面一起投，**不多一次往返**。同一份
    脚本两头用的前提是把「我是谁」改成两种认法——SW 里 `tabs.getCurrent()` 返回
    `undefined`，没有 `me` 可比，只能按 `chrome-extension://` 前缀认界面页（这要
    扩展有 `tabs` 权限；没有就读不到 `tab.url`，垫片自动退化成空操作，等于今天
    的行为）。重试计数和「装过没有」的哨兵必须挂在 `globalThis` 上、判据写在
    赋值之前：CDP 每一轮丢进来的是一份新的脚本，装第二遍会把 `tabs.query` 套成
    两层、三层。
  - **投垫片的时机：从「等轮询」改成「界面页一开就投」**（2026-11-02）。原来只有
    轮询那一路（间隔 1 秒），SW 刚被唤醒、第一句就查「当前页面」时仍可能拿到旧
    答案，下一轮起才对。现在多一条事件驱动的路：`AuxClient::OnLoadStart` 盯着
    `chrome-extension://` 那类界面页（popup / 侧栏 / 选项页）的主框架开始加载，
    把「界面页 URL + 活动窗格当前的 URL」递给 `ExtensionHost::ShimUiPageAsync`。
    两个坑：
    - **挂在哪一层**：第一版挂在 `ExtensionView::Open()`，cover 不到 CDP
      `Page.reload`（重载根本不经过 Open），所以判据挪到了 `AuxClient` 这一层——
      打开、重载、页面内部导航都从这里走。后来发现**创建那一刻就该投**：
      `CreateAuxBrowser` 认得出界面页（URL 前缀）也算好了当前页面，从那里先排一次队，
      给后台垫片留出「建浏览器 + 导航 + 页面启动脚本」这几百毫秒的余量；
      `OnLoadStart` 那一路留着，专门覆盖重载和站内导航。
    - **回调里只许排队**：在 UI 线程上等 browser 级 CDP 就是把自己的应答线程钉住
      （死锁）。同一 URL 还在队列里没跑时只更新它带的 URL，不叠第二份活。
    装载线程上的 `EnsureExtensionUiShim` 两条路：后台**活着**就
    `Target.attachToTarget{flatten}` + `Runtime.evaluate` 当场投（哨兵必须回答
    `true`，不然报错）；后台**睡了**就借上面「按在第一句之前」那一整套，在它自己
    的第一次 `tabs.query` 之前就装好。机制的代价量过：enable → resume 86ms
    （`probe_sw_first_query.py`——按住能改到唤醒后的第一次查询，不按住的对照组
    复现那一行）。这条新路子还能把**真实的游戏页 URL** 递进去；轮询那一路只能传
    空串，因为它在工作线程上，读活动窗格得回 UI 线程。
  - 如实记着：**「唤醒第一拍」这一段在产品里还没量到**。装好之后重跑
    `probe_tampermonkey_popup_current_page.py`，90 秒里后台一直醒着——角标轮询每秒
    都在它里面求值一次，把 MV3 的空闲回收顶掉了。所以探针看到的是「后台活着直接
    投」那一路（日志里两次 `扩展后台垫片已就位`：popup 建出来一次、CDP 重载一次），
    断言的部分（popup 和 SW 都解析成游戏页、重载后那一行消失、两条脚本都列出）全过。
    「按在第一句之前」那一路眼下只有两份证据：机制探针 `probe_sw_first_query.py`，
    和同一套认领 + 注入代码在装载那一路的产品实测（`扩展后台出生 … 按住=是` →
    `扩展图标记录器已抢先就位`）。反过来说也成立：只要轮询还攥着后台，用户能碰到的
    「打开弹窗 / 重载弹窗」都走「活着直接投」，那一拍本来就不会读错——这条是保险，
    不是这一轮症状的成因。
  - **证据不能只看那一行**：`probe_tampermonkey_popup_current_page.py` 第一版用
    空脚本库的临时 profile，那一行「没有访问此页面的权限」在**修好之后照样出
    现**——TM 的判据是「协议是内部页 **或者这一页一个脚本都没匹配上**」，空脚本
    库天然落在后一条上。所以探针改成把用户那份脚本库（`Local Extension
    Settings/<扩展 id>` 的 LevelDB，只复制不动原目录）拷进临时 profile，页面也
    用真游戏域名（`--host-resolver-rules` 指到本地，`@match *://game.../*` 才
    认），并断言菜单里**列出了脚本名**。
  - 对照实测（同一个探针，`--before-fix` 只打印不断言）：
    只装界面页的 exe → `sw 垫片=none 当前页面=['chrome-extension://…/action.html#…']`，
    重载 popup 之后那一行**还在**；装上 SW 垫片 → `sw 垫片=true
    当前页面=['http://game.granbluefantasy.jp/']`，重载后那一行消失，菜单列出
    「碧蓝幻想翻译 / 碧蓝幻想救援筛选」。这就是用户报的那个动作（在弹窗里点一下
    关脚本 → 那一行冒出来）的因果闭环。
  - **还剩的第一眼：那一行不是「投晚了」**（2026-11-02 实测，任务 #11）。改成创建
    那一刻就排队之后，探针的**重载**用例全绿，但**第一次打开**弹窗那一眼里那一行
    还在。日志顺序把「投晚了」这个解释直接推翻：`辅助浏览器已创建` →
    `扩展后台垫片已就位`×2 → 页面才出第一句控制台输出，垫片比界面页跑任何一句 JS
    都早，仍然没救回第一份菜单。TM 后台 `scripts.root` 那段的读法是
    `const t = r.tab, n = t ? t.url : null`，`t` 为空时既谈不上内部协议也没有脚本
    列表，走的正是 `e || f || t ? … : push 没有访问此页面的权限` 那一支——所以第一
    次打开时它拿到的「当前页面」是**空**，不是「解析成弹窗自己」，这两件事的修法
    完全不同。复制用户 profile 那一路（`probe_userscripts_persisted_profile.py`）
    同样复现：`chrome.userScripts` 是 object、`getScripts()` 报 2 条、横幅不在，
    那一行照旧在。下一步量法：在后台里把每次 `tabs.query` 的入参和返回都记下来
    （**垫片落地之后**再套一层，才看得见 TM 实际收到什么），分清「返回空」是内核
    那一刻真的没有网页 tab 可给，还是垫片的替换挑不出来。

* **`chrome.debugger` 的 `attached` 标志垫片**（2026-11-02 实测，
  `probe_tarou_native_debugger.py` + `probe_live_tarou_state.py`）。和上面那条同
  一路注入通路（`kExtensionUiShimTemplate`），治的是太郎战斗面板贡献度不再实时：

  - 太郎的帧数据只有一个来源：attach 游戏页 → `Network.enable` →
    `Network.webSocketFrameReceived`。attach 前有一句去重
    `(await getTargets()).some(t => t.tabId === e && t.attached) || await attach(t)`。
  - 受控实例（自己的 profile + 本地回环页 + 本地 WS）量到：网页目标一上来就
    `attached=true`，太郎自己 `detach` 之后**还是 true**，而同一次列表里别的扩展
    worker 报 `false`；实机（用户 Default profile，游戏页在跑）同一条：9 个目标里
    游戏 tab `attached=true`。也就是这个标志在 page 目标上不反映会话状态，恒真。
  - 后果逐字复现过：太郎那句 `Ff` 因此跳过 attach、直接 `sendCommand`，报
    `Debugger is not attached to the tab with id: N.`，之后 9 秒一帧收不到。
    重复 attach 才是真报错（`Another debugger is already attached`），所以「让
    标志变准」不能改成「吞掉 attach 的错」。
  - 修法：在同一段垫包里按「本上下文 attach 成功过」记账（attach/detach 两种写法
    都保住，`onDetach` 也销账），只重写 `type === 'page'` 的 `attached`，worker 那
    些原样返回。装完之后同一份探针：进 SW 第一眼 `attached=false`，太郎的 `Ff`
    逐字复现 `ok`，自有会话表里出现该 tab，9 秒内收到 `42` 帧，`detach` 也成功。
  - 附带纠正 docs/08：`debugger` 那两行原来写的是「getTargets 正常／不用补」，
    API 确实白送，但标志位撒谎，属于「API 可用 ≠ 扩展能直接用」。
  - **没救回来的部分**：贡献度要的是游戏自己那条
    `wss://ws.game.granbluefantasy.jp/...`，本机 ACGPower 的 PAC 把这一个域名走
    SOCKS5、而那一跳实测不通（CONNECT 秒回但 TLS 6 秒超时），所以真进战斗时仍然
    没有帧可收——那是代理层，不在这层。
