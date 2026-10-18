# 太郎与 WebView2 兼容性检查

2026-10-18 更新：适配 Tarou 4.0.0，桥接升级到 v4，保留 3.x 的独立函数调用格式。4.0.0 的 `background.js` 改为 `b.handleWsPayloadJson(...)`；原来只匹配独立函数名的规则会在加载前拒绝此版本。新规则保留完整成员调用表达式及方法接收者，无法识别或存在多个候选时仍拒绝修改。v1/v2/v3 已安装桥接会替换为单个 v4，保留原路径、扩展 ID 和存储。

4.0.0 的 `attachDebugger` 在目标已有 `attached` 标志时跳过 attach，但仍直接 `sendCommand(Network.enable)`。原 v3 静默脚本只有执行过自己的 attach 才记录宿主目标，因而遗漏这条路径。v4 在 attach 和 sendCommand 各自检测目标主世界的 WebView2 标志，不依赖后台内存中的 attach 记录；检测失败不会调用原生调试接口。普通 Chrome 仍调用原生接口。

本机真实 Tarou 4.0.0 副本 / Runtime 155.0.4283.62 隔离测试通过：本地 WebSocket 的六条转发、贡献、HP/百分比、Boss 状态、特殊槽、新成员、重复成员与结束快照，及静默调试、跳过 attach 的直接 enable、Chrome 委托、检测失败和菜单过滤。旧版独立函数调用及成员方法均通过桥接执行、来源隔离和 v1/v2/v3 升级回归；本次没有可用的完整 3.7.1 安装包，未重新运行旧版真实扩展集成测试。主项目 Debug win-x64 编译通过，零警告、零错误。测试未修改用户提供的插件目录，也不使用真实账号 Cookies。

2026-10-04 更新：v3 后台适配在游戏标签主世界检测 WebView2，Grancypher 中的太郎调试附加与 `Network.enable` 使用宿主已有订阅，不发起原生扩展调试附加。因此太郎始终静默，与实验性「扩展静默调试」开关无关；普通 Chrome 的原生调试调用保留。检测失败不回退到原生附加；兼容准备失败不加载未适配的太郎。隔离 Tarou 3.7.1 / Runtime 154.0.4258.53 已验证此分流及现有贡献、HP、特殊槽、成员与结束快照；旧 v1/v2 监听升级后需重启后台。

检查日期：2026-10-01。插件：Tarou 3.7.1。实测 WebView2 Runtime：154.0.4258.48，SDK：1.0.4129.50。
检查针对本机插件源映射与隔离测试副本，不代表所有插件版本和 WebView2 版本都兼容。

## 已修复与实测

| 项目 | 差异或证据 | 处理 / 验证 |
| --- | --- | --- |
| 实时战斗消息 | 宿主启用 CDP 后页面目标已经是 `attached: true`，太郎据此跳过自己的 Network 订阅 | 宿主桥接覆盖式快照；零游戏输入时贡献、HP、百分比、Boss 状态、特殊槽和结束均更新到真实插件存储 |
| 重复消息 | 原生监听与宿主监听可能并存 | 聊天不重放；成员加入按太郎自身的玩家 ID 判断去重，单独处理以免重复成员阻断同包 HP 和贡献更新；重复注册宿主监听仅产生一次转发 |
| 太郎右键窗口入口 | 插件菜单 `开启侧边栏` 调用 `chrome.sidePanel.open`；`开启窗口栏` 调用 Chrome 窗口 API | 在宿主菜单树中隐藏这两项，空的太郎子菜单一并隐藏；实际右键菜单测试通过。不改插件在 Chrome 的菜单 |
| 太郎窗口大小 | 宿主原来每次使用固定初始尺寸 | 按账户设置与插件页面分别存储普通尺寸，关闭后保存，重开恢复；按 DPI 换算并限制初始尺寸；吸附时保留太郎窗口自己的高度；设置序列化测试通过，人工拖拽重开仍需验收 |

白屏反馈的入口已被切断，但本次隔离测试没有复现真实账号中“打开原生侧边栏后关闭旧窗口”的完整白屏链路，因此不能将唯一根因确定为侧边栏 API。
插件还会在被观察标签关闭时清理自己的插件标签页，这是源码中另一条需关注的窗口生命周期路径。

## 其它接口检查

| 接口 / 功能 | 本次结果 | 限制 |
| --- | --- | --- |
| `storage.local` / 后台消息 | 真实后台处理器收信并写入贡献、Boss 数据 | 太郎窗口关闭时宿主桥接暂无发送入口 |
| `tabs.query` / `runtime.getContexts` | 可列举游戏、插件页面与后台上下文 | 宿主插件窗口也是独立标签/窗口；太郎侧栏页未带游戏 tabId 时，其 `active/currentWindow` 回退可能选中插件页本身，而非游戏页。这是源码与隔离观察到的差异，尚未统一改写 |
| `debugger.getTargets` / attach / Network.enable | 查询、主动 attach 与 enable 成功 | API 存在不等于太郎会走到订阅代码；`attached` 判断仍是本次实时问题触发点 |
| `scripting.executeScript` | 成功向隔离游戏页面注入并返回结果 | 通知音的 Audio 自动播放策略、真实游戏 DOM 操作未验证 |
| `windows.getCurrent` | 返回宿主插件窗口尺寸与 ID | `windows.create/update` 的完整多窗口行为未实测；不能根据 namespace 存在认定正常 |
| `contextMenus` | 实测可展示插件子菜单，宿主能移除不兼容项 | 不应直接把整个右键菜单禁用来掩盖单个不兼容项 |
| `sidePanel.setOptions` | 调用返回成功 | 不能据此认定 `sidePanel.open` 有可用原生界面 |
| `notifications` | 权限查询返回 granted | 实际系统通知、点击跳转及音效仍需人工验证 |
| `webRequest` / 注入 XHR | namespace 存在；源码显示自身操作的响应由注入 XHR 链路处理 | 本次不使用真实账号，未覆盖所有请求类型与业务统计 |
| `action` 工具栏 / badge | namespace 存在 | WebView2 不提供 Chrome 的原生扩展工具栏 UI；宿主太郎按钮不是完整 `action.onClicked` 替代 |

聊天和战斗日志等非幂等事件不盲目补发，避免原生监听恢复时重复写入。成员加入事件保留玩家资料，并由太郎按玩家 ID 去重。后续如要全面桥接，需要先有可靠的来源去重与明确的游戏标签关联。

2026-10-03 补测：修复先前只提取 `memberJoin.mvpList`、遗漏新参战者资料的问题。真实 Tarou 3.7.1 隔离副本验证了后进本玩家无需刷新即可写入成员列表、重复成员不新增行，以及同包 HP 和贡献继续更新。旧版 Grancypher v1 消息桥接会自动升级到 v2，已运行的浏览器需关闭后重新启动以加载新后台脚本。

## 验证与资料

`tests/TarouCompatibilityProbe` 使用临时插件副本、全新用户目录和本地 WebSocket，不读写真实账户 Cookies。
`tests/ProfileLocalizationProbe` 检查新增尺寸字段往返、旧设置兼容及独立配置默认值。
主项目 Debug win-x64 编译通过。测试探针存在 SDK 自动引入未使用 WPF 引用导致的 WindowsBase 版本警告，不影响此次测试结果。

微软说明 WebView2 缺少完整浏览器的扩展图标、徽标、弹出入口等 UI，安装后的扩展文件也不应随意改动：
[ICoreWebView2Profile7 扩展加载说明](https://learn.microsoft.com/en-us/microsoft-edge/webview2/reference/win32/icorewebview2profile7?view=webview2-1.0.4129.50)。
菜单过滤使用微软提供的菜单树定制能力：[WebView2 context menus](https://learn.microsoft.com/en-us/microsoft-edge/webview2/how-to/context-menus)。
