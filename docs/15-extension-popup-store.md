# 扩展管理、商店与窗口

扩展管理现在直接嵌入当前 CEF/Chromium 的 `chrome://extensions/`，由内核原生实现权限、网站访问范围、用户脚本、文件网址、无痕模式、启停、卸载、更新、打包和快捷键。具体控件是否显示由扩展 manifest、内核能力及策略决定。

外壳使用统一的 Ela 标题栏、30 DIP 高度、字体和图标布局。标题文字按可见字形边界居中。网页弹窗（包括扩展欢迎页）使用同一窗口外观。图标按钮的 pixmap 构造路径明确初始化为空字形，避免扩展透明图标下面出现随机字符。

原生管理页面的授权逻辑保持原样；Grancypher 仅覆盖配色、字体、卡片和按钮圆角、侧栏焦点提示，替换页面品牌图标，并隐藏详情页的“在无痕模式下启用”开关（产品不提供无痕模式）。页面读取当前外壳主题，主题切换时更新。底部商店推广入口隐藏；顶部同时提供加载已解压扩展、打开 Chrome 应用商店。Edge 应用商店入口已移除：其页面用 `navigator.userAgentData` 识别 Edge 品牌，并要求内核为 Microsoft 商店源开放 `chrome.webstorePrivate`，上游 Chromium 只有 Google 商店源有此授权，装到页面上也只能得到「与你的浏览器不兼容」。商店入口在关闭开发者模式时仍然可见。

扩展收纳菜单继续提供侧栏图标的固定/取消固定。原生注册表与外壳定期同步，识别商店和已解压扩展的启停、卸载及更新；路径使用 Windows 规范化比较。内核自行恢复的商店扩展不重复 loadUnpacked。

Chrome 自建页面通过 GetDefaultClient 接管，首次有效导航交给相同 RequestContext 的宿主窗口，随后关闭源 Chrome tab。这会重新创建 tab，原 tab ID 不保证保持不变。

验证：

- `probe_native_extension_manager.py`：实际操作用户脚本与文件访问开关、原生即时启停与外壳同步、商店入口可见性、品牌图标、推广入口隐藏、宿主商店窗口和正常退出。
- `probe_extension_manager.py --binary <path>`：列表/详情窗口尺寸、截图和正常退出。
- `probe_extension_window_model.py`：tabs/windows API 与扩展欢迎页宿主接管。

原生页面的结构参考 Chromium 官方源码 `chrome/browser/resources/extensions/`，外观覆盖集中在 `extension_manager_skin.h`，仅对内部扩展管理页应用。


## 紧凑菜单、固定联动与无闪窗（2026-11-01）

收纳菜单固定宽度 264 DIP，扩展行高 32 DIP，图标与名称左对齐；操作按钮为 24 DIP。三项扩展菜单实测高度约 175 DIP。

HiddenTools 作为侧栏固定状态来源，管理页建立后同步到 developerPrivate 的 pinnedToToolbar。原生详情页固定开关的 change 事件通过仅限内部扩展管理页的回调写回 HiddenTools，刷新侧栏并保存。管理页同时监测外壳固定偏好变化，确保收纳菜单、详情开关与侧栏一致。

Chrome 自建源窗口在窗口创建阶段清除可见标记，使用透明窗口并拦截显示/激活；仅匹配 Chrome 的可缩放顶层框架，不处理 Qt 窗口、CEF 内容子窗口或普通对话框。目标仍由原有宿主弹窗承载，源 tab 仍会重建，tab ID 限制保持不变。验证检查源框架在接管前的实际透明度为零，及正常页面加载、关闭与退出。

可通过 GRANCYPHER_EXPECT_NOFLASH=1 运行 probe_extension_window_model.py 检查创建阶段抑制与实际零透明度；probe_native_extension_manager.py 增加原生固定状态与侧栏偏好的双向验证。
