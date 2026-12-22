# 扩展管理、商店与窗口

扩展管理窗口仍内嵌当前 CEF/Chromium 的 `chrome://extensions/`，但只把它当作 `chrome.developerPrivate` / `chrome.management` 的接口宿主：原生页面被隐藏，界面由注入的 Grancypher 风格管理页接管。权限、网站访问范围、用户脚本、文件网址、启停、卸载、加载已解压扩展和重新加载仍走内核接口，因此与原生行为保持一致。

外壳使用统一的 Ela 标题栏、30 DIP 高度、字体和图标布局。标题文字按可见字形边界居中。网页弹窗（包括扩展欢迎页）使用同一窗口外观。图标按钮的 pixmap 构造路径明确初始化为空字形，避免扩展透明图标下面出现随机字符。

自定义管理页采用与外壳一致的视觉语言：左侧 252px 侧栏放品牌、搜索、已安装扩展列表、开发者模式开关、加载已解压扩展与 Chrome 应用商店入口；右侧详情区展示扩展名称、状态、版本与描述，设置卡片（启用、固定到侧栏、重新加载、移除扩展程序）、权限卡片（按 manifest 与授予情况生成）及开发者信息（扩展 ID、来源目录、安装位置）。主题颜色、字体和浅/深色模式由宿主注入 `extension_manager_skin.h` 的脚本变量，页面随主题切换实时更新。空列表、搜索无结果、未加载完成状态和卸载确认弹窗均有对应界面。

`chrome://extensions` 启用 Trusted Types CSP，且策略白名单不包含自定义策略名，因此注入页全程不用 `innerHTML`：所有节点由 `createElement` / `createElementNS` / `textContent` / `replaceChildren` 构造，扩展名、描述、路径等文本一律作为文本节点写入。开发者模式默认开启：`AppSettings` 的 `ExtensionsDeveloperMode` 默认 `true`，旧版设置文件通过一次性 `ExtensionsDeveloperModeInitialized` 标记迁移为开启，之后用户关闭可正常保存为 `false`。页面内的开发者模式开关同时调用 `updateProfileConfiguration({inDeveloperMode})` 并通过宿主控制台桥 `__grancypher_dev_mode__` 写入 `settings.json`；关闭后隐藏“加载已解压的扩展程序”，详情页也不再展示开发者区块。

页面到宿主的桥接仍使用限定在内部管理页的 console 消息：`__grancypher_pin__` 写入 `HiddenTools` 并刷新侧栏，`__grancypher_reload__` 触发已解压扩展重新加载，`__grancypher_dev_mode__` 保存开发者模式。宿主不再为选中扩展跳转 URL，而是把 `focus_seq` / `focus_id` / `focus_folder` 随主题脚本推送，页面按 id 或规范化目录选中对应扩展。商店入口通过 `window.open` 交给外壳宿主窗口；商店入口在关闭开发者模式时仍然可见。

扩展收纳菜单继续提供侧栏图标的固定/取消固定，并已改用与管理页同源的自绘圆角浮层（`extension_menu.h/.cc`）：已安装扩展计数、带图标/版本/启停状态的两行扩展行，以及底部主操作“管理扩展程序”。原生注册表与外壳定期同步，识别商店和已解压扩展的启停、卸载及更新；路径使用 Windows 规范化比较。内核自行恢复的商店扩展不重复 loadUnpacked。

Chrome 自建页面通过 GetDefaultClient 接管，首次有效导航交给相同 RequestContext 的宿主窗口，随后关闭源 Chrome tab。这会重新创建 tab，原 tab ID 不保证保持不变。

验证：

- `probe_native_extension_manager.py`：自定义管理页与品牌图标、原生页面隐藏、开发者模式默认开启及开关往返持久化、用户脚本与文件访问开关、固定状态与侧栏双向同步、原生即时启停、商店入口及宿主窗口和正常退出。
- `probe_extension_manager.py --binary <path>`：列表/详情窗口尺寸、截图和正常退出。
- `probe_extension_window_model.py`：tabs/windows API 与扩展欢迎页宿主接管。
- `app_settings_unittest.cc`：旧版 `ExtensionsDeveloperMode: false` 首次加载迁移为开启，用户关闭后保存并保持关闭。

自定义页面的 DOM 构造、样式与交互集中在 `extension_manager_skin.h`，宿主桥接集中在 `extension_manager.cc`，仅对内部扩展管理页应用。


## 紧凑菜单、固定联动与无闪窗（2026-11-01）

收纳菜单固定宽度 264 DIP，扩展行高 32 DIP，图标与名称左对齐；操作按钮为 24 DIP。三项扩展菜单实测高度约 175 DIP。

HiddenTools 作为侧栏固定状态来源，管理页建立后同步到 developerPrivate 的 pinnedToToolbar。原生详情页固定开关的 change 事件通过仅限内部扩展管理页的回调写回 HiddenTools，刷新侧栏并保存。管理页同时监测外壳固定偏好变化，确保收纳菜单、详情开关与侧栏一致。

Chrome 自建源窗口在窗口创建阶段清除可见标记，使用透明窗口并拦截显示/激活；仅匹配 Chrome 的可缩放顶层框架，不处理 Qt 窗口、CEF 内容子窗口或普通对话框。目标仍由原有宿主弹窗承载，源 tab 仍会重建，tab ID 限制保持不变。验证检查源框架在接管前的实际透明度为零，及正常页面加载、关闭与退出。

可通过 GRANCYPHER_EXPECT_NOFLASH=1 运行 probe_extension_window_model.py 检查创建阶段抑制与实际零透明度；probe_native_extension_manager.py 增加原生固定状态与侧栏偏好的双向验证。


## 侧栏扩展收纳菜单自绘（2026-12-22）

侧栏「扩展管理」入口的弹出菜单不再是普通 QMenu，而是 `ExtensionCollectionMenu`（`grancypher/host/extension_menu.h/.cc`）自绘圆角浮层，宽度 300 DIP，沿用管理页的文案层级和主题角色：根部 `paintEvent` 绘制圆角卡片与主题渐变，`ApplyTheme` 通过 `ui::Role` 角色色响应主题/强调色切换；顶部只保留「已安装扩展」计数行与关闭按钮，不再放品牌头；每行展示直接绘制的 30px 扩展图标（不套卡片底）、扩展名、`v版本 · 已启用/已停用`，右侧提供固定与更多操作；空列表展示引导文案；底部是主按钮「管理扩展程序」。

固定/取消固定继续写回 `HiddenTools` 并即时刷新侧栏与 `settings.json`；启动扩展、更多操作（上下文菜单）与管理页入口保持原有回调。弹出定位改用 `NavRail::PopupAnchor` 与自绘浮层的实际宽高。`GRANCYPHER_OPEN_EXTENSIONS_MENU=1` 仍可在启动后自动打开该面板用于截图验证。
