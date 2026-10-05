# Solomonis 插件适配与接口检查

2026-10-05，WebView2 Runtime 154.0.4258.53。
实际插件：[Unkindled/gbf-solomonis-helper](https://github.com/Unkindled/gbf-solomonis-helper/)，源码提交 `daf5441610b9708a7e1612a5fd07662a79400dad`，manifest 版本 0.1.0。

## 无弹窗的原因

浏览器为 MV3 后台添加通用兼容入口。原入口在扩展根目录时，生成的模块 import 为 `grancypher-compat/userscripts.js`，未以 `./` 开头，Chromium 将它作为裸模块名称解析并拒绝注册后台。实测 worker 报错：

```text
Failed to resolve module specifier "grancypher-compat/userscripts.js".
Relative references must start with either "/", "./", or "../".
```

后台无法响应工具栏设置目标标签的消息，打开菜单的流程超时。修复路径后实际后台能返回状态，工具栏菜单正常显示。根目录／子目录、模块／经典后台均加入真实原生加载及恢复测试。

继续测试发现，WebView2 的原生 `windows.create` 发出新页面请求，却没有提供插件所需的窗口对象；插件随后的 `win.id` 处理不能完成，窗口尺寸、焦点和关闭也不能完整映射到宿主。现通过通用 `chrome.windows` 桥接宿主窗口，保留原生标签身份。实现中没有 Solomonis 名称、固定 ID、私有 storage 或业务协议分支。

## 实测接口与链路

| 链路／接口 | 检查结果 |
| --- | --- |
| 根目录模块后台、相对 ESM 依赖、消息监听 | 正常启动；后台 get-state 返回初始状态 |
| action.getPopup → 正式工具栏打开 → popup 页面 | 实际菜单完成布局后可见；点击打开地图时菜单正常关闭 |
| popup → runtime.sendMessage → 后台 → windows.create | 创建实际地图窗口，ESM 页面加载并渲染 canvas |
| windows.get / update(focused) | 重复打开复用已有窗口 |
| windows.getCurrent / getLastFocused / getAll(populate) | 页面识别自身窗口；排除隐藏控制页；返回可与 native tabs 配合的身份 |
| windows.update(bounds) → onBoundsChanged → storage.local | 真实尺寸变更回传后台，保存 910×690；重载后身份及设置保留 |
| windows.remove → onRemoved | 关闭实际窗口；后台清除旧 ID 后可以重新创建 |
| MAIN fetch hook → postMessage → ISOLATED relay → runtime → 后台 → 地图页面 | 模拟队伍 HP 数据到达后台并显示在地图 UI |
| MAIN XMLHttpRequest hook | 模拟响应到达后台；原网页仍能使用响应 |
| storage.session / storage.local | 状态快照、窗口尺寸和 CDN 图标缓存读写正常 |
| 后台 fetch → Blob / FileReader → data URL → storage.local | 本地模拟 PNG 正常编码并进入图标缓存 |
| system.display.getInfo | 原生返回显示器与工作区信息 |
| 导本刷新：getLastFocused → display → create(game URL) → 响应监听 → remove | 创建真实临时游戏网页；模拟导本响应到达后自动关闭 |
| 两个不同身份的标准扩展 | 后台请求、callback、Promise 拒绝、lastError、原生标签身份、窗口类型筛选、最小化／恢复、窗口事件、停用后的非扩展页面清理均通过 |
| 通用扩展兼容与原 popup 回归 | 用户脚本、消息、权限、身份、动态图标等既有探针通过；4 次 popup 打开／关闭与管理页交接通过 |

插件 manifest 声明 notifications，但当前源码未调用通知接口，因此没有新增通知宿主实现。地图业务算法、游戏服务器每种响应格式及真实账户状态不属于上述接口回归的等价性结论。

测试使用独立账户配置、模拟游戏 HTTP 响应与 PNG，不读取用户游戏账户 Cookies。源码原目录不被改写。焦点请求经过实际宿主窗口方法，但 Windows 可以拒绝后台进程抢占前台，不把这一行为视为 Chrome 的绝对焦点保证。

## 运行验证

```powershell
dotnet build src/GranblueBrowser -r win-x64
dotnet run --project tests/ChromeExtensionCompatibilityProbe
dotnet run --project tests/ExtensionPopupProbe -r win-x64
dotnet run --project tests/ExtensionHostProbe -r win-x64 -- --profile codex-extension-host-solomonis-probe --solomonis-probe "D:\extensions\gbf-solomonis-helper"
```

最后一个参数为实际插件源码目录。探针要求专用 `codex-extension-host-*-probe` 测试账户，并保留诊断文件。当前窗口实现的边界见 [Chrome 插件说明](Chrome-Extensions-Experimental.md#插件创建的窗口)，不能据此声称所有 Chrome 扩展接口均受支持。

应用新构建后重启浏览器，重新加载插件；启动恢复也会重新生成已保存扩展的兼容文件。
