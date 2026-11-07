# 扩展执行环境隔离与授权审查（2026-11-01）

## 已复现的故障

Tampermonkey 5.5.1 已获准使用 userScripts，也已注册 page.js / content.js，
但网页中的扩展世界缺少 runtime.onMessage / sendMessage / connect。
content.js 初始化报 `Cannot read properties of undefined (reading 'addListener')`。
随后脚本菜单无法注册，救援筛选面板也无法打开。

用相同源码、相同 CEF 156.0.14 构建移除隔离检查的对照版，关闭 GPU 后仍复现：
两份 renderer 转储均为 `0x80000003`，`libcef.dll + 0x40c825`，
与此前真实游戏页面的转储一致。故 GPU 并非这次扩展初始化故障的必要条件。

CEF 会为主世界、扩展内容脚本和 userScripts 世界分别回调 OnContextCreated。
原实现对所有回调都安装 cefQuery，并经 CefFrame::ExecuteJavaScript 再执行主世界脚本。
这会在隔离世界尚在初始化时重入主世界；扩展世界还会暴露不属于它的外壳桥接。
CEF 官方也明确说明应使用 `frame->GetV8Context()->IsSame(context)` 识别主世界：
[CEF #3867](https://github.com/chromiumembedded/cef/issues/3867)。

## 修复范围

- 只有创建时显式带 shell_page_scripts 标记的主/副浏览器可以安装外壳桥。
- 仅处理每个 frame 的主世界；跳过扩展隔离世界和浏览器内部/扩展文档。
- 辅助扩展页、WebUI 和普通弹窗不再默认安装游戏页面脚本。
- 仅清理实际初始化过的上下文，保持创建和释放配对；释放回调后不保留上下文引用。
- 配置绑定 CefBrowser 实例。旧实例销毁时，不能清掉已使用相同 identifier 的新实例配置。
  回归测试曾复现同源子框架刷新后 cefQuery 消失，加入实例检查后修复。
- 运行时的滚动条、元素拖动、右键设置广播同样跳过内部/扩展文档。
- 页面设置消息只更新已登记的浏览器，不再用消息隐式创建外壳配置。

## 另一个授权持久化问题

启动流程会重新用 Extensions.loadUnpacked 安装已经由 Chromium 恢复的扩展。
Chromium 将此类安装标为 INSTALLED_VIA_CDP，并在下次启动时删除该扩展偏好。
结果可能连带丢失 userScripts、文件访问和站点授权，而非单一 API 的开关故障。
来源：[Chromium ExtensionPrefs::CleanUpCdpInstalledExtensions](https://chromium.googlesource.com/chromium/src/+/master/extensions/browser/extension_prefs.cc)。

ExtensionHost 现在先查询原生注册表，并规范化 Windows 路径后匹配已有扩展。
已加载的原生扩展直接复用；已停用的扩展保持停用；查询失败不会尝试重新安装。
同时覆盖启动装载和重复添加现有扩展，避免把持久安装意外转换成临时安装。
冷启动测试确认原生安装的 userScripts 与文件访问授权均可保留。

**边界：**首次明确经调试协议安装的扩展仍属于 Chromium 定义的临时安装。
修复没有篡改 creation_flags、绕过偏好校验或自动重新授权。需要持久安装时，
应通过原生扩展管理页或商店安装；现有原生安装不会再被启动流程临时化。

## 接口与生命周期验证

| 环境/接口 | 已验证行为 |
| --- | --- |
| 普通页面主世界 | cefQuery 请求能收到宿主成功回调；不暴露扩展 runtime |
| 静态、动态内容脚本 | 消息、Port 长连接、storage.local 正常；不注入 cefQuery / cefQueryCancel |
| USER_SCRIPT（document_start/end） | 消息和 Port 回环正常；外壳桥、storage、tabs 不可见 |
| 扩展 worker | runtime 消息、用户脚本专用消息、两类 Port、存储、scripting、tabs 正常 |
| 扩展选项页 | getManifest、消息、storage、tabs 正常；无外壳桥和外壳焦点钩子 |
| 原生扩展管理页、chrome://version | 无外壳桥；原生权限接口正常 |
| 原生授权 | userScripts 撤销立即阻止调用，恢复后可用；文件访问授权独立生效 |
| 生命周期 | 三个 frame（同源/跨源 iframe），刷新、销毁重建 iframe、跨站导航全部通过 |
| Tampermonkey 5.5.1 | 允许/禁用 GPU 两种启动配置均无原来的扩展初始化故障 |

GPU 开启测试中，当前机器的 Chromium 最终回退到软件渲染（SystemInfo 记录
`gpu_compositing: disabled_software`、`glRenderer: Disabled`）。因此这些结果
**不能证明硬件 GPU 问题已修复**；它与本次可独立复现的 renderer 故障分开记录。

## 回归入口

```powershell
python -X utf8 harness/tools/probe_userscript_world_isolation.py --gpu off --native-load
python -X utf8 harness/tools/probe_userscript_world_isolation.py --gpu on --native-load
python -X utf8 harness/tools/probe_userscript_world_isolation.py --gpu off --tampermonkey <扩展目录>
python -X utf8 harness/tools/probe_userscript_world_isolation.py --gpu on --tampermonkey <扩展目录>
```

所有探针使用独立临时配置和本地 HTTP 页面，不修改真实扩展脚本或游戏数据。
默认 CDP 临时夹具冷启动后会显式重新授权，以隔离 Chromium 的临时安装清理行为；
`--native-load` 则使用原生加载夹具，严格要求授权在进程重启后仍然存在。
结果与中间快照写入各自输出目录的 results.json，不能只凭开关状态判断脚本运行成功。
