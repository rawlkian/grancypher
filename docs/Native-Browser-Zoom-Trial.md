# 原生页面缩放试验

## v0.5.1 正式接入

基于用户确认试用包可用，v0.5.1 默认启用相同原生缩放路径，直接启动 EXE
即可，不再读取 GRANCYPHER_NATIVE_ZOOM。PageCustomizationService 已移除
地图响应改写的注册，保留布局/裁切脚本。黑屏兼容设置保持原有用户选择。
默认启动探针在没有旧试验环境变量时运行；旧版缓存取证文档和工具不纳入
本次功能提交。以下保留试验阶段的设计与验证记录。

正式接入的本地回归通过：默认双窗口、跨进程恢复、32次实际鼠标输入、
3次浏览器热缓存及2次宿主缓存重载、隔离渲染器崩溃/手动重载恢复、
原有兼容开关开/关与设置保存。Release x64 探针构建无警告、无错误。

2026-10-19，基于正式 v0.5.0，过程级开关 `GRANCYPHER_NATIVE_ZOOM=1`。
普通启动保留既有实现；试验不自动清理缓存，不修改第三方插件权限。

## 接入方式

当前 WinUI WebView2 的公开 API 不提供 CoreWebView2Controller/ZoomFactor，
已核对本项目使用的 WinUI 2.3.9 元数据和微软控件源码。
没有使用私有内存偏移或未公开控制器接口。

实测 WebView2 155.0.4283.62 支持扩展 API tabs.setZoomSettings/setZoom/getZoom。
通过既有宿主扩展辅助页，使用 automatic + per-tab，实际缩放由浏览器完成。
manual 模式虽然能返回 1.3，却不缩放页面，已在能力探针中确认并排除。

原生模式：

- 不设置根元素 CSS zoom，保留游戏自身 Size 的 CSS zoom。
- 不注册 AMD Proxy，也不注册 GameInputBoundaryService 的 CDP Fetch 响应改写。
- 保留布局/裁切样式、用户脚本、插件及磁盘/RAM 缓存功能。
- 页内仍有 Ctrl+滚轮监听脚本，将缩放意图交给宿主；并非完全无脚本。
- 在 ContentLoading 和导航完成后恢复保存值，抵消 per-tab 模式的导航重置。
- 主副窗口独立保存与应用；同域名也不采用 per-origin 联动缩放。
- 原生缩放改变 devicePixelRatio 和 CSS 视口。游戏可能因此选择不同分辨率
  资源或画布，不宣称与 CSS zoom 的全部表现相同。

ExtensionCaptureBroker 增加宿主自身的缩放调用，没有第三方插件专属分支。
共享辅助页初始化加入异步门，避免主副窗首次同时初始化生成重复辅助页。

## 验证结果

环境：WinUI 真实宿主、WebView2 155.0.4283.62、显示缩放 150%。

1. 独立 WinUI 控件：100% → 130%，devicePixelRatio 1.5 → 1.95，
   innerWidth 586 → 451；CSS zoom 始终 1，容器 CSS 宽仍为 320。
2. 生产 MainWindow：同域主窗口 130%、副窗口 110%，独立缩放；保留资源
   缓存注册，确认没有 AMD 标记和地图响应拦截注册。
3. 刷新、同域及跨域导航、Ctrl+滚轮、重复安装监听、设置落盘、document.open
   重建和裁切测量均通过。第二个独立进程验证主副窗口保存倍率恢复。
4. 生产 WinUI 鼠标探针使用本地缓存的原始 util/touch 和原始 DeNA 引擎。
   32 次真实 Windows 鼠标点击，覆盖画布50/75/90/98%、游戏 Size 1/1.5、
   高 DPI 优化开/关、紧贴裁切/加宽32像素，鼠标位置、触摸桥接和引擎命中
   全部通过。没有直接调用引擎 handler 代替输入；已恢复原鼠标位置。

只访问隔离测试配置和本地合成响应，没有操作在线游戏账户。
测试没有复现黑屏，不证明旧故障缓存可以自动修复。
其他显示 DPI、在线地图、插件 UI/弹窗和长时间使用仍需办公电脑验证。

## 复核

构建 tests/ExtensionHostProbe，Release / win-x64 / Platform=x64。
执行时使用 `--profile codex-extension-host-<name>-probe` 隔离配置：

- `--native-zoom-probe`：独立 WinUI 控件能力验证，使用临时 WebView2 数据。
- `--native-host-zoom-probe`：不设置 GRANCYPHER_NATIVE_ZOOM，验证默认启动的生产主副窗口。
- 再次执行同配置并加 `--restore-native-zoom`，验证跨进程恢复。
- `--crop-input-probe --createjs-path <local engine> --touch-module-path <local locallib>`：
  原生模式下验证真实鼠标输入，需要本地原始游戏文件，不下载、不分发这些文件。

参考：

- [WinUI WebView2 IDL](https://github.com/microsoft/microsoft-ui-xaml/blob/main/controls/dev/WebView2/WebView2.idl)
- [控制器公开接口跟踪](https://github.com/microsoft/microsoft-ui-xaml/issues/5772)
- [Chrome 标签页缩放语义](https://developer.chrome.com/docs/extensions/reference/api/tabs#type-ZoomSettings)
