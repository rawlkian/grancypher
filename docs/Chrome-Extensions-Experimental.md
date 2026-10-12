# Chrome 插件支持（实验）

设置中的「实验性功能」位于「快捷键」之后、「数据与缓存」之前。Chrome 插件支持默认关闭；打开后选择包含 `manifest.json` 的解包插件目录。

管理页提供启停、重新加载、移除、选项页、固定到工具区及详情与权限。修改即时保存，权限修改会重新加载已启用插件。关闭总开关会停用其它插件并关闭其页面，配置保留；太郎仍使用独立入口。已打开网页中的脚本需要刷新后应用新设置。

「扩展静默调试」默认开启，按用户配置保存；已保存的开关选择继续保留。开启后为共享的 WebView2 浏览器环境加入 `--silent-debugger-extension-api`，隐藏其它插件通过 `chrome.debugger` 附加网页时的调试提示，并允许附加扩展后台页面；独立于「Chrome 插件支持」总开关。点击「应用」或「保存并关闭」后，重启程序生效；关闭该选项同样需要重启。扩展仍须声明 `debugger` 权限，具体 API 支持取决于 WebView2 Runtime。参见 [Chromium 调试器实现](https://chromium.googlesource.com/chromium/src/+/HEAD/chrome/browser/extensions/api/debugger/debugger_api.cc)和 [Chrome debugger API](https://developer.chrome.com/docs/extensions/reference/api/debugger)。

太郎始终静默，不受这个开关影响。后台兼容脚本在目标网页的主世界检测 WebView2 宿主；在 Grancypher 中不调用太郎原生的 `debugger.attach` / `Network.enable`，使用已有宿主 WebSocket 转发路径；普通 Chrome 仍委托给原有原生 API。检测失败时不会回退到原生附加。兼容脚本安装失败时不加载未适配的太郎。已有 v1 / v2 监听升级到 v3，重启后加载新的后台脚本。

「更多 → 图标管理」按导航区、工具区和插件分组，提供图标预览、显示开关、显示数量和全部显示。导航区速达、返回、刷新与主页，以及工具按钮、已加载插件均可完全隐藏，不再出现在更多菜单中；只有仍设为显示、但因空间不足而溢出的工具图标进入更多菜单。导航按钮全部隐藏时收起该区及多余分隔线。保存后立即生效，取消不改变已有配置。工具区与导航区图标可分别上下拖动，顺序及可见性按账户保存；更多始终位于工具区最后，不能拖动或隐藏。「侧栏 → 锁定侧栏布局」同时禁止两条分隔线和工具、导航图标的拖拽，不影响「书签」中的独立拖拽排序开关。

## 插件入口

- `action` / `browser_action` / `page_action`：读取当前页面对应的 popup；没有 popup 时读取 `sidePanel.getPanelBehavior()`，启用 `openPanelOnActionClick` 且当前标签有可用面板时打开侧边栏窗口，否则传递真实标签信息到 `onClicked`。
- popup 使用独立 WebView2，按页面内容调整尺寸，失去焦点或按 Esc 关闭；同时只打开一个插件 popup。
- `options_page` / `options_ui.page` 使用独立窗口，支持 `runtime.openOptionsPage()`。
- `side_panel.default_path` 使用独立窗口，支持点击图标自动打开及 `sidePanel.open({tabId/windowId})`；读取原生 `getOptions()`，遵循动态路径、按标签设置及 `enabled:false`。同一路径复用已有窗口。通用插件的侧边面板目前不会嵌入游戏窗口；重复点击聚焦窗口，不实现 Chrome 内嵌面板的开关、切换标签自动隐藏及打开/关闭事件。
- 侧边栏点击行为由 Chromium 保存，重启或恢复加载时直接读取，不依赖再次触发 `onInstalled`；动态页面选项在扩展卸载后按原生行为恢复 manifest 默认值。标准接口参见 [Chrome sidePanel API](https://developer.chrome.com/docs/extensions/reference/api/sidePanel)。
- `action.openPopup()` 请求进入宿主窗口，而不是依赖 WebView2 内部浏览器界面。

## 权限与加载

网站范围可选择插件声明的网站、仅指定的网站或不允许访问网站。指定网站使用完整 HTTP(S) 网址，转换成精确来源的匹配模式；不能包含通配符、登录信息或非默认端口。网站范围同时约束加载副本的 host permissions、静态 content scripts、可选主机权限及宿主管理的用户脚本。文件网址默认不允许，可选 API 权限由管理页明确授予。

网页访问遵循 Chromium 扩展权限语义，不是阻止插件所有网络请求的防火墙；例如普通允许跨域的服务器仍可能接受网络请求。可选主机权限仍可能需要插件调用原生权限请求，受 WebView2 的支持范围限制。

普通插件在账户目录 `Extensions` 下加载独立快照，源目录不被改写。保存 manifest 公钥以稳定扩展 ID，重载时保持原生 storage 的身份。使用不同快照路径避免 WebView2 文件监视器在修改 manifest 时自动卸载插件。旧快照目前保留用于诊断；重新加载会产生新的快照。插件自行更新源目录后需要点击重新加载，不提供商店安装、CRX 安装或自动更新。

## 书签读取接口

声明 `bookmarks` 权限的插件可通过标准 `chrome.bookmarks.getTree`、`getSubTree`、`getChildren`、`get` 和 `search` 读取当前账户的 Grancypher 书签。可选权限需要先在插件管理中授予；每次请求都会重新检查权限和启用状态。书签包含未固定在侧栏的项目，保留稳定 ID、文件夹层级及同级顺序。数据不会与其它账户混合，也不读取 Chromium 独立的空书签库。

支持 callback 和 Promise；查询错误通过 callback 期间的 `runtime.lastError` 或 Promise 拒绝返回。`search` 的字符串查询按标题和网址搜索，对象中的 `title`、`url` 为精确匹配。修改书签的方法目前返回只读错误；原书签数据未记录创建时间，`getRecent` 返回明确的未支持错误。书签变更事件尚未桥接，插件可重新读取获取最新数据。采用 [Chrome bookmarks API](https://developer.chrome.com/docs/extensions/reference/api/bookmarks)，无需针对插件名称或身份单独适配。

## 插件创建的窗口

标准 `chrome.windows.create` / `get` / `getCurrent` / `getLastFocused` / `getAll` / `update` / `remove` 通过已校验的插件控制页进入宿主；支持 Promise、callback 和 callback 期间的 `runtime.lastError`。后台与插件页面使用同一接口，不按插件名称、ID 或私有配置适配。支持单网页的 normal / popup 窗口、位置与尺寸、焦点请求、正常／最小化／最大化状态、`populate` 及 `getAll` 的 `windowTypes` 筛选。

窗口对象保留对应网页的原生 `windowId` / `tabId`，可以继续用于 `tabs.get`、`tabs.query` 和消息发送；标签中的 URL、标题等信息仍由 Chromium 按调用插件权限提供。`onCreated`、`onBoundsChanged`、`onRemoved`、`onFocusChanged` 来自真实 WinUI 窗口生命周期，事件广播不携带其它插件有权读取的标签详情。插件停用、移除或重载时，连同其创建的 HTTP(S) / about:blank 临时窗口一起关闭。旧令牌和停用期间尚未完成的创建请求会被拒绝。

兼容范围为当前主窗口和通过此接口创建的宿主窗口。一个宿主窗口当前只承载一个网页，不提供 Chrome 的多标签窗口模型；一次创建多个 URL、移动现有 tab 到新窗口、隐身、`setSelfAsOpener`、fullscreen、drawAttention 等尚未实现的选项明确返回错误。未传 URL 时打开 about:blank。其它宿主窗口、浏览器内部页面和 WebView2 的全部 tabs 能力不因此变为 Chrome 等价实现。焦点切换仍受 Windows 前台窗口规则影响。参见 [Chrome windows API](https://developer.chrome.com/docs/extensions/reference/api/windows)。

模块后台包装入口使用明确的相对 import 路径，支持入口在插件根目录或子目录，并保留原后台文件的相对依赖；恢复已注册 worker 时保留包装入口 URL。适配写入加载副本，原插件源码不变。Solomonis 的原因与全链路验证见 [检查报告](Solomonis-Extension-Compatibility.md)。

## 标签页音频与静音

`chrome.tabs.update(tabId, { muted })` 现在同步到对应 Grancypher 网页的真实 WebView2 音频输出，`tabs.get` / `tabs.query` 读取相应 `audible` 与 `mutedInfo`。标签页通过 Chromium 的 target ID 对应到宿主网页，同网址的双网页也不会混淆。窗口接口按上一节桥接；其它 tabs 能力仍由 WebView2 提供，音频字段的 `tabs.onUpdated` 事件尚未桥接。

声明并获准 `tabCapture` 的扩展在用户点击工具区入口后，可以通过标准 `getMediaStreamId` → `getUserMedia` 获取真实网页音频，或通过 `tabCapture.capture({audio:true,video:false}, callback)` 获取流；保留 callback / Promise 和 `runtime.lastError` 语义，支持 `getCapturedTabs` 与 `onStatusChanged`。服务 worker 和 offscreen 文档使用同一扩展的接口，不需要根据插件名称、ID 或私有配置适配。权限校验在宿主执行，未点击入口、权限撤销、停用或重载后拒绝旧授权；停止音轨和停用扩展会释放捕获。

WebView2 未将宿主工具区点击视为原生 Chrome 的 activeTab 授权，因此只有宿主自有的内部扩展具有原生捕获许可，再以一次性流标识向已授权扩展传递音频；第三方扩展不进入启动白名单。内部辅助扩展的 `debugger.getTargets` 只用于标签身份映射，不调用 `debugger.attach`。音频通过本地 WebRTC 传输，会带来编码和延迟差异。当前只支持音频，不支持视频捕获、`consumerTabId` 或附加的音频约束；这些能力不能视为完整 Chrome 等价实现。参考 [Chrome tabCapture API](https://developer.chrome.com/docs/extensions/reference/api/tabCapture)。

内置用户脚本支持声明 `@grant GM_audio` 或 `@grant GM.audio` 后调用 `setMute`、`getState`、`addStateChangeListener` 与 `removeStateChangeListener`，支持 callback 和 Promise，静音作用于整个网页输出，包含 HTML 媒体与 Web Audio。接口遵循 [Tampermonkey GM_audio 文档](https://www.tampermonkey.net/documentation.php#api:GM_audio.setMute)。通过油猴扩展运行的脚本使用扩展自身 GM 实现，并通过上述标准 tabs 静音接口到达宿主；没有 grant 的脚本仍需遵循网页原生音频图连接关系。

## 用户脚本接口

插件声明 `userScripts` 权限后，可另外启用「用户脚本兼容支持（实验）」。WebView2 未提供原生 `chrome.userScripts` 时，宿主提供以下兼容方法：

| 方法 | 实现 |
| --- | --- |
| `register` / `getScripts` / `update` / `unregister` | 按插件保存脚本注册，支持内联代码和插件本地文件；支持原子更新与重启恢复 |
| `configureWorld` / `getWorldConfigurations` / `resetWorldConfiguration` | 保存独立世界配置、消息许可和 eval 配置 |
| `execute` | 按原生 tab、frame、document 目标在当前页面执行，返回各 frame 的结果或错误 |

宿主通过 Chromium 命名隔离世界执行 `USER_SCRIPT`，按插件 ID 和 worldId 分离全局变量，支持 `MAIN`、执行时机、匹配与排除规则、glob、frame 筛选。消息通过校验过的执行上下文及插件控制页面传递到真实后台，支持 `runtime.sendMessage`、`runtime.connect`、`onUserScriptMessage`、`onUserScriptConnect` 和长连接收发；兼容层也提供扩展到用户脚本的消息回传。

注册操作使用随机令牌和扩展来源校验的本机接口，各插件只能访问自己的注册。启用兼容支持会为加载副本补充 scripting、storage 和本机桥接网址权限，管理页中的源 manifest 权限列表不包含这些内部兼容项。关闭权限或总开关后移除后续注入，旧页面的消息许可也会拒绝；刷新网页后清除已执行脚本的页面影响。

兼容边界：

- `configureWorld.csp` 当前解释 `'unsafe-eval'`；没有实现 Chrome 完整的隔离世界 CSP（包含网络策略、原型层面的 eval 限制等）。不能将其当作与 Chrome 等价的安全边界。
- `matchOriginAsFallback` 使用 referrer，复杂嵌套 frame、页面重定向及 sandbox 的行为需要单独验证；后台消息发送者的 frame 信息也未完全复现 Chrome。
- 每个注册脚本的代码在独立函数内启动；同一世界的 `globalThis` 共享，顶层词法声明的跨脚本行为与 Chrome 有差异。
- 工具区每 750 毫秒同步当前页面的 badge、颜色、标题和动态图标，支持全局状态、按 tab 设置以及清空角标。动态 `setIcon` 支持路径、多尺寸路径和 ImageData；图标快照使用插件已有的 storage 权限。扩展快捷键尚未桥接；`tabs` / `windows` 等其它 API 仍依赖 WebView2。通用面板、商店及浏览器内部管理页不保证兼容。

Popup 根据 body 的可见尺寸确定窗口大小，保留插件自定义的滚动区域，不把滚动区域内隐藏的内容计入窗口高度。自动居中的 `auto` 边距不计入尺寸，避免边距随视口扩大、反复取消首次显示。首次加载时窗口保持透明，完成尺寸测量和绘制后再显示。主窗口所属的菜单显示时临时提升其原生窗口层级，避免太郎等置顶窗口遮挡；关闭菜单后恢复原层级，不改变主窗口永久置顶设置。

动态工具区图标同时接受插件内相对路径和完整的 `chrome-extension://` 地址，完整地址不再重复拼接。图标加载失败仅回退到默认图标，脚本数量、标题等其它状态仍继续更新。

工具栏默认图标按扩展根目录解析 `action.default_icon` / `browser_action.default_icon` / `page_action.default_icon`，支持以 `/` 开头的扩展根路径及多尺寸字典，选择接近显示尺寸的图片；没有 action 图标时读取 manifest 的 `icons`。路径不得越出扩展目录。动态图片继续通过通用 `setIcon` 接口同步，不依赖插件名称或 ID，遵循 [Chrome action API](https://developer.chrome.com/docs/extensions/reference/api/action)。

鼠标指针使用通用 CSS 适配：读取当前鼠标目标最终生效的 `cursor` 样式，保留 CSS 层叠、普通／悬停图像切换、热点与图片回退顺序；不读取插件私有 storage，也不按插件 ID 注入强制覆盖样式。支持数据图片、可读取的图片 URL 和 SVG 图片转换，通过 `IInputCursorStaticsInterop.CreateFromHCursor` 同步为 WinUI 原生指针。离开网页、清除样式或导航时恢复原指针，未变化的样式不重复创建。扩展仍必须有原生网站权限，其 CSS 未生效时宿主不会替它强行启用。规范参见 [CSS cursor](https://www.w3.org/TR/css-ui-4/#cursor)。

## 验证

`tests/ChromeExtensionCompatibilityProbe` 使用独立临时配置和本地响应，不访问真实游戏或账户 Cookies。覆盖真实加载、popup、action 点击、网站限制、可选 API 授权、稳定身份、原目录不修改、注册恢复、更新、隔离世界、eval、双向消息、长连接、即时执行、总开关、权限撤销、禁用与移除。

在 WebView2 Runtime **154.0.4258.53** 上，已通过 **Tampermonkey 5.4.1** 的真实脚本安装、获准页面执行和 `GM_setValue` / `GM_getValue` 读写测试。这一用例不代表全部 GM API 或其它插件已通过验证。

另外覆盖动态 ImageData / 后台路径图标、按页面设置与清空角标，以及真实 CrxMouse 7.7.0 的光标选择、图片加载、CSS 层叠和取消选择。`tests/ExtensionPopupProbe` 验证异步菜单、滚动区域的固定高度、首次显示透明度及管理页打开过程。

`tests/ExtensionHostProbe` 编译完整的程序窗口代码，以独立测试账户和本地网页响应验证实际工具区绘制的角标像素、正式 DPI 设置下的窗口视口与 CrxMouse 面板高度、真实油猴弹窗和 HTTP 页面中的用户脚本菜单，以及光标取消后的释放。光标显示测试临时置顶自己的窗口，确认鼠标目标属于测试网页后短暂移动指针，通过 `GetCursorInfo` 比较系统实际显示的光标像素与所选图片，随后恢复指针位置；不点击网页、不访问用户游戏账户。运行时必须传入 `--profile codex-extension-host-20261003-probe`。

附加参数 `--sidebar-probe` 使用真实鼠标点击主窗口工具区图标，连续验证置顶、取消置顶和再次置顶时的菜单层级、用户脚本菜单和尺寸，并检查油猴角标像素、切换页面后的数量清除及恢复、油猴启停后的动态图标。此模式保留独立配置，再次以相同测试 profile 启动新进程时验证已有插件恢复，避免每次重新安装掩盖启动问题。鼠标目标必须属于测试窗口，检测到覆盖或鼠标位置被改变时停止点击。`--user-data-probe` 用于事先复制到独立测试配置中的两份用户脚本数据，不读取真实账户 Cookies；不得直接对用户的 Default profile 运行测试。

参考：[Chrome userScripts API](https://developer.chrome.com/docs/extensions/reference/api/userScripts)、[WebView2 browser extensions](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/browser-extensions)。

`--bookmarks-probe` 验证正式窗口控制页及后台 worker 的当前账户书签读取、实时数据和权限撤销。`--menu-audio-probe` 验证侧栏菜单与置顶窗口真正重叠时的点击层级、GM 音频 callback / Promise / 监听语义及零增益 Web Audio 输出。`--volume-probe` 使用本地正弦波响应验证真实 Volume Master 2.4.0 的 250% 增益、非零音频信号与零音量，并以不同身份的标准扩展验证捕获授权、回调错误、状态事件、停止音轨及停用清理。

双网页音频测试完成断言并关闭窗口后结束隔离测试进程，绕过 Windows App SDK 在此测试环境中 `Application.Exit` 的原生崩溃；它验证捕获清理，不验证该 SDK 退出 API。
