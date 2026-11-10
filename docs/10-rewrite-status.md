# 10 · 重写实施状态与模块地图

> 2026-10-31 最新复核：已恢复 Qt 6.8.3、MinGW 13.1 与官方 CEF 156 SDK。
> 当前源码已用 MinGW 重新编译，**252 条测试全过**。
> 本轮双视图自适应、日志/快捷键改动与未完成的对齐差距见 [`13-parity-audit.md`](13-parity-audit.md)。
> 下文各节测试数量为当时的阶段记录，不能代替当前端到端验收。

> 2026-10-27，2026-10-28 更新外壳章节，2026-10-30 补鼠标快捷键（D2）、快捷键列表（D3/D4）、侧栏图标管理 / 更多溢出（B6/B7）、扩展角标（F5）、「关于」窗口（K4）、环境报告（L3）、配置目录迁移（E5）与配置删除（E1），2026-10-31 补内核命令行开关投递修复、托管资源缓存与独立缓存目录、缓存迁移故障注入、扩展书签镜像（F8）、安装版更新分支与设置窗口「取消 / 应用 / 确定」，以及真实 GitHub 更新检查、E5 ACL / 中途杀进程 / QFileDialog 故障注入、四语言设置页自动验收与书签镜像重启提示。本文回答两个问题：**现在到哪了**、**接下来按什么顺序做**。
> 功能清单与验收口径在 `01-rewrite-scope.md`，本文只记实现侧。

## 一、已落地并验证

| 模块 | 文件 | 状态 | 验证方式 |
| --- | --- | --- | --- |
| 设置模型（91 项 + 未知键保留） | `core/app_settings.*` | ✅ | 91 个单测；真实 `settings.json`（90 键 / 143 KB）往返零丢失、零改动 |
| 书签树 | `core/bookmark_store.*` | ✅ | 单测（同级顺序 = 数组下标、拖动三种落点） |
| 账户配置 / 目录 / 租约 / 旧版迁移 | `core/profile_manager.*` | ✅ | 单测 |
| **配置目录迁移（E5）** | `core/profile_manager.*` + `host/settings_dialog.cc` + `qt_main.cc` | ✅ | 10 条配置迁移单测（含独占文件导致的复制失败与解锁后续做）；`--migrate-data` 辅助进程与「下次启动续跑」两条路径实机走通，截图确认按钮与目录提示，详见第三十七节 |
| **缓存目录搬移（E5）** | `core/profile_manager.*` + `host/settings_dialog.cc` + `qt_main.cc` | ✅ | 6 条搬移单测（含复制失败保留待办、解锁后补齐并切换）；`CacheDirectory` 同时驱动 `--disk-cache-dir` 与 `<缓存目录>/ManagedResources`，`probe_cache_directory.py` 三阶段通过，详见第三十七节 |
| **删除配置（E1）** | `core/profile_manager.*` + 设置页「删除」 | ✅ | 8 条单测：默认 / 启动 / 使用中 / 共享 Cookies / 共享缓存全拒绝，私有缓存与外部目录一起清理，详见第三十七节 |
| 内核命令行组装 | `core/kernel_command_line.*` | ✅ | 单测（引号、feature 合并、UA） |
| URL / 代理校验 | `core/url_check.*` | ✅ | 单测（对齐 .NET `Uri` 语义） |
| CEF 内核封装 | `host/cef_host.*` | ✅ | chrome 风格 + `SetAsChild`，0 多余窗口、1 page target |
| 进程内 CDP（page 级） | `host/devtools_channel.*` | ✅ | `Extensions.*` 报 `Method not available.`（预期），页面级命令可用 |
| browser 级 CDP（WebSocket） | `host/browser_cdp.*` | ✅ | `Extensions.loadUnpacked` 装成功，`getExtensions` 确认 enabled |
| 扩展加载 | `host/extension_host.*` | ✅ | 工作线程 + 动态端口；端到端装成功 |
| 窗口几何持久化 | `host/window_state.*` | ✅ | 注入 120,90 1000x800 → 窗口落位正确 → 关窗写回一致 |
| 皮肤贴图（九宫格） | `host/skin.*` | ⛔ 已弃用 | Win32 自绘时期产物，不参与构建，留作参考 |
| Direct2D 自绘外壳 | `host/shell_renderer.*` | ⛔ 已弃用 | 同上，被 Qt 外壳取代，见第二节 |
| **Qt 外壳（标题栏 / 右侧竖栏 / 菜单）** | `grancypher/host/qt_main.cc` | ✅ | 截图验证：见 `images/shell-elaskybound*.png`，详见第二节 |
| 页面注入脚本（A8/A9/A10/A13） | `host/page_script.*` | ✅ | `probe_page_script.py`：注入的 5 个全局量齐全；自动裁切收敛；Size 档位路径打通 |
| JS→宿主消息通道 | `host/page_bridge.*` | ✅ | 同上，`window.cefQuery` 可用，三条消息全部落到宿主 |
| **设置界面（十一页）** | `host/settings_dialog.{h,cc}` | ✅ | 逐页截图确认；底部「取消 / 应用 / 确定」语义已实机验证，详见第六节 |
| **Fluent 图标** | `ElaFluentIcon.*` + 3 处 vendor 改动 | ✅ | 标题栏/竖栏图标风格统一，截图确认 |
| **快捷键（页面内 + 窗口内）** | `cef_host.cc` `OnPreKeyEvent` + `qt_main.cc` | ✅ | `F5` 实测触发重载（日志 `按键 F5 → 已处理`） |
| **鼠标快捷键（D2：右键/中键/M4/M5 + 修饰键）** | `host/mouse_shortcut.{h,cc}` + `key_capture` | ✅ | 启动日志确认钩子安装与绑定表；真实鼠标注入受沙箱限制，未做端到端，详见第十九节 |
| **快捷键列表（D3/D4：多绑定 / 书签）** | `core/app_settings.*` + `qt_main.cc` + 设置页 | ✅ | `ShortcutBindings` 成为唯一真相源；旧标量自动迁移，91 单测 + 启动/退出日志，详见第二十节 |
| **侧栏图标管理 / 更多溢出（B6/B7）** | `host/nav_rail.{h,cc}` + 设置页 | ✅ | `ToolOrder` / `HiddenTools` 生效；竖栏可直接拖动排序；工具段按权重容量溢出到「更多工具」子菜单，截图 + 日志确认，详见第二十一节、第三十节 |
| **扩展加载接线** | `qt_main.cc` ← `SetMainFrameLoadedCallback` | ✅ | 之前从未被调用，现挂在 `OnLoadEnd` 上，详见第九节 |
| **侧栏三段重排（B1–B4）** | `host/nav_rail.{h,cc}` | ✅ | 左右/宽度/段序/拖分隔条全部生效；拖 150px 分隔条正好移 150px，权重落盘重启保持 |
| **老板键（A4）** | `host/global_hotkey.{h,cc}` | ✅ | `Ctrl+Alt+Q` 注册成功；投 `WM_HOTKEY` 后窗口可见数 1→0→1 |
| **按键捕获（支持组合键）** | `host/key_capture.{h,cc}` | ✅ | 替换 `ElaKeyBinder`（它绑不出组合键）；设置页截图确认 |
| **书签栏图标/文件夹/首字** | `host/bookmark_visuals.{h,cc}` | ✅ | 截图确认三色文字图标、首字图标、文件夹图标；远程图标异步加载 |
| **竖栏书签段（C2 Integrated）** | `host/sidebar_bookmarks.{h,cc}` | ✅ | 星标固定在段首，书签图标从第二格往下铺、点即导航；装不下收进星标菜单；Top/Bottom/Floating 下整段隐藏；亮/暗主题像素校验 |
| **书签右键/文件夹菜单** | `host/bookmark_actions.{h,cc}` + `host/popup_menu.h` | ✅ | 右键菜单四项 + 分隔线与旧版一致；菜单按实际尺寸定位；书签/地址栏/扩展/管理器弹出菜单统一用主菜单皮肤 |
| **内嵌书签栏（C2/C4，Top/Bottom）** | `host/bookmark_bar.{h,cc}` | ✅ | 顶部 Full 一行、底部 Icons 两行截图确认；折行/滚动/拖动排序/缩放；星标接完整书签菜单，加号开轻量收藏窗 |
| **悬浮书签栏（C3）** | `host/floating_bookmarks.{h,cc}` | ✅ | 图标态 44 宽、悬停展开 142 宽、自动换边、拖动把手、缩放条全部实测 |
| **书签拖动排序落盘（C6）** | `qt_main.cc` `on_bookmarks_changed` | ✅ | 改完立即 `SaveBookmarks`，重启保持 |
| **书签管理器窗口（C8）** | `host/bookmark_manager.{h,cc}` | ✅ | 820×600、右栏表单紧凑；最小 700×480 且始终左右排；草稿、拖动三态、文字图标对话框；退出前显式销毁，退出码 0 |
| **内置用户脚本** | 已移除 | — | 2026-11-01 移除设置页、脚本菜单、加载/注入与依赖下载；保留扩展 userScripts 权限。第十六节为历史记录。 |
| **双视图（A12）** | `cef_host.*`（双 browser）+ `qt_main.cc`（`PaneSplitter`） | ✅ | 两个 Chromium 子窗口等宽并排；开/交换/关单侧/提升/启动恢复/最小宽度/优雅退出全部实测；双侧自适应经 `probe_dual_pane_fit.py` 实测，分隔条拖动经 `probe_splitter_drag.py` 实测，详见第三十二节 |
| **启动检查更新（K1）** | `core/update_check.*` + `host/update_service.*` | ✅ | 本地 Release fixture 走通「发现新版本 / 跳过此版本 / 已跳过 / 连接失败」；12 条解析单测，详见第三十三节 |
| **下载 / 校验 / 安装（K2）** | `core/update_package.*` + `host/update_service.*` + `update_apply_script.h` | ✅ | 本地 fixture 走通下载→长度/SHA-256 校验→解压→沙盒替换→带 `--profile` 重启；篡改摘要/长度均被拒，详见第三十四节 |
| **关于窗口（K4）** | `host/about_window.*` + `qt_main.cc` | ✅ | 480×570 截图确认布局；本地 fixture 走通检查→下载进度→取消；启动开关落盘；详见第三十五节 |
| **扩展角标（F5）** | `host/extension_badge.*` + `address_bar.*` | ✅ | 从扩展 SW 的 CDP 读角标，截图为 `7` / `12` / 清除 / 自定义蓝色；详见 F5 节 |
| **扩展读书签（F8）** | `core/bookmark_native_mirror.*` + `qt_main.cc` | ✅ | 启动时把宿主书签写成三个根齐全的原生 `Default/Bookmarks`；6 条镜像单测；`probe_native_bookmarks.py` 验证 getTree/search/get，详见第四十节 |
| **扩展窗口模型（tabs/windows）** | CEF `CEF_RUNTIME_STYLE_CHROME` | ✅ | 扩展能看到 1 个真实 tab 与 1 个真实 popup 窗口；`probe_extension_window_model.py` 断言 query / getAll / getCurrent / 语言，见 `docs/12-extension-capability.md` |
| **环境报告（L3）** | `core/environment_report.*` + `host/environment_report_host.*` + `host/network_config_win.*` + 设置「诊断」页 | ✅ | 含活动网卡 / DNS 服务器枚举；5 条核心单测 + 5 条速率格式单测（共 199 条）；UIA 触发按钮生成 txt + json，退出码 0；CEF 专用代理链路与 UA 模式已用探针实测；详见第三十六、三十八节 |

## 二、外壳：Qt 6 Widgets + ElaSkybound 1.2.0

外壳换过四次库，这是定稿。前三次（纯 Win32 + Direct2D 自绘 → GranCypherUI 贴图皮肤
→ SkyboundUI 单文件矢量皮肤）都在 `third_party/` 里留着，**不参与构建**。

```
ElaWindow（无边框，ElaSkybound 自绘金属边框 + 30 高 AppBar）
  └ centralWidget
      └ QHBoxLayout
          ├ BrowserViewport   CEF 内核挂这里（WA_NativeWindow 原生子窗口）
          └ NavRail           右侧竖排导航栏（自绘，34 宽）
```

**为什么是右侧竖栏**：旧版 `MainWindow.xaml` 就是「窄标题栏 + 右侧竖栏 + 游戏」。
横条在游戏区自动裁切后（窗口只剩 ~460 DIP）会把书签挤到放不下。

### 布局尺寸（都是压过一轮的实测值）

| 项 | 值 | 说明 |
| --- | --- | --- |
| AppBar 高度 | 30 | 实测含窗口边框约 41 物理 px / 1.25 DPR ≈ 33 DIP |
| 窗口按钮 | 34×26 | Ela 原值 38×32，圆角 5 → 4 |
| 标题字号 | 12 | Ela 原值 14 |
| 竖栏宽度 | 34 | 与旧版一致 |
| 竖栏按钮 | 28×28，圆角 4 | |
| 竖栏图标 | 15px | 13px 在 34 宽里偏小，试过后调回来 |
| 竖栏间距 / 边距 | 2 / 3 | |

竖栏按钮位置实测：客户区 `@431,35 / 65 / 95 / 125 / 159`，底部菜单 `@431,842`。

### 与 Ela 默认值的偏离（改在 vendor 里，换库版本会丢）

`third_party/ElaSkybound/vendor/ElaWidgetTools/` 下两处：

1. **`ElaWindow.cpp` 删掉 `WA_TranslucentBackground`** —— 见下方「致命坑」。
2. **`ElaWindow.cpp` 全部圆角改直角**：`SkyboundWindowFrame::paintEvent` 的
   `drawRoundedRect(...,8,8)` → `drawRect`，`ElaWindow::paintEvent` 的
   `clip.addRoundedRect` 整段删除，`syncSkyboundFrame()` 底部留白 8 → 1。
   圆角改由 DWM 负责（`DWMWA_WINDOW_CORNER_PREFERENCE = DWMWCP_ROUND`，见
   `native_backdrop_probe.h`）；`setMask` 与 `SetWindowRgn` 仍然不用——前者
   会裁掉阴影，后者在 CEF 子窗口上会留下黑角（见 11 号文档）。
3. **`ElaAppBar.cpp` 压缩尺寸**：窗口按钮 38×32 → 34×26、关闭按钮
   `ElaIconButton(Xmark,18,40,30)` → `(Xmark,14,34,26)`、图标 18 → 14、
   标题 14 → 12、左边距 16 → 8、`_mainLayout` 右边距 8 → 4、
   `paintEvent` 里的标题栏圆角裁剪删除。
4. **`ElaWindow.cpp` 外框改成发丝线**：`SkyboundWindowFrame` 的画笔从
   `QPen(border, 1)`（1 个**逻辑**像素，125% DPI 下摊成两个物理像素、发虚变粗）
   改成 `width=0` 的 cosmetic pen（恒定 1 个**物理**像素），描边内缩
   `0.5 / devicePixelRatioF()` 让线落在像素中心。深色主题下这根线仍用
   `BasicBorderDeep` 原色，只是不再有抗锯齿的第二层。

### 致命坑：`WA_TranslucentBackground` = 游戏区永久空白

ElaSkybound 1.2 默认开透明背景（配 8px 圆角），Qt 会因此建出
**`WA_TranslucentBackground` 窗口**——窗口表面本身就是一张带 alpha 的逐像素位图，
CEF 挂在 `WA_NativeWindow` 控件上的原生子窗口**没有被合成进去**。

症状极具迷惑性：页面其实渲染得好好的（CDP 的 `Page.captureScreenshot` 能截到完整
画面、日志里 `主框架加载完成 status=200`），但屏幕上那块**永远是空的**；
`PrintWindow` 抓到的也是全黑——不是抓不到，是真的没画。

这个坑在 SkyboundUI 时期踩过一次，换 ElaSkybound 后因为库默认开着又复现一次。
**每次换外壳库第一件事就是查这个属性。**

连带影响：这类窗口也不参与 `BitBlt` 屏幕抓取，抓到的永远是它后面那个窗口，
所以「抓屏幕验证」在分层期间彻底失效，别拿它当证据。

注意区分：A5 用的 `LWA_ALPHA`（见第二十五节）是另一种机制——不换表面格式，
只在合成时给整窗乘常量 alpha。它在 CEF 子窗口上的实际表现本机验证不到
（无显示器会话），依据是旧版对 WebView2 主窗口用过同一组 API。

### 其他实现要点

- **消息泵归 Qt**：CEF 设 `external_message_pump = true`，`QTimer`（4ms
  PreciseTimer）驱动 `CefDoMessageLoopWork()`。不能让 CEF 跑
  `CefRunMessageLoop`，否则 Qt 事件没人派发、界面僵死。
- **`setCurrentStackIndex(1)` 必须显式调**：`addCentralWidget` 只追加不切换，
  第 0 项是 Ela 自己的导航中心页，不选就显示空页面。
- **`ElaThemeColor(mode, Name)` 宏自己补 `ElaThemeType::` 前缀**，调用时只能写
  `BasicBase` / `BasicBorder`，写全名报 `'ElaThemeType::ElaThemeType' has not been declared`。
- **最小宽度按「竖栏 + 游戏区」算**（34+180+12 ≈ 230），不用 Ela 默认的 480——
  GBF 选「小」Size 时画布只 ~320 CSS px，480 会把窗口顶回去、右边永远留黑边。
- **游戏区自适应**（`GameFitController`）算法与 Win32 版一致。**resize 必须
  `QTimer::singleShot(0)` 推迟**：页面在 CEF 初始化期间就回报，那时 `show()` 的
  初始几何还没落地，立即 resize 会被盖回原值。
- **窗口几何要夹到屏幕内**：换显示器后旧坐标可能落在屏幕外，标题栏就抓不到了。
  按 `QGuiApplication::screenAt(center)` 取目标屏的 `availableGeometry` 做 clamp。
- **弹出菜单统一用 `ui::PolishPopupMenu`（`host/popup_menu.h`）**：普通 QMenu + 轻边框皮肤，
  不用 Popover。弹出位置按
  `mapToGlobal(QPoint(-menu.sizeHint().width() + kRailButton, button->height()))` 算，
  向左上贴住按钮。
- **`CefWindowInfo.bounds` 是 DIP**；`ResizeCefBrowser` 收物理像素，换算在调用方做。
- 无 GPU 机器要 `GRANCYPHER_DISABLE_GPU=1`。`GRANCYPHER_CEF_EMBED` 默认 child。
- **网页弹窗**（`window.open`，如 Mobage 登录确认）默认走外壳自绘的独立顶层窗口
  （`host/popup_window.*`，`GRANCYPHER_CEF_POPUP=window`），与旧版
  `BrowserPopupWindow` 对齐：可拖动缩放、跟随主窗口、关闭时先关 CEF browser
  再销窗口。弹窗 browser 仍由 CEF 创建（保留 `window.opener` / postMessage），
  但换用独立的 `PopupClient`，不碰主窗格的 `g_browser` / CDP / 页面桥。
  `child` / `default` / `cancel` 只作诊断对照。

### 构建

```bash
bash grancypher/host/build_cef_wrapper_mingw.sh   # 一次性，约 8 分钟
bash grancypher/host/build_qt.sh                  # → harness/out/grancypher_qt.exe
```

- Qt 6.8.3 `win64_mingw` + MinGW 13.1，**手写脚本，不用 CMake**。
- 421 个编译单元（Ela 202 个 `.cpp` + 203 个 `moc` + rcc + 本仓库宿主文件），
  全量约 4 分钟，增量 2~35 秒。
- **必须 Qt private headers**：Ela 的标签页、滚动条直接用 Qt 私有接口。
  `qplatformdefs.h` 在 `$QT_DIR/mkspecs/win32-g++/` 而**不在** `include/QtCore/`，
  手写命令行必须自己加这个 `-I`。
- **moc 不继承编译器内置宏**：`Q_OS_WIN` 对 moc 是未定义的，而 `ElaDxgi` /
  `ElaDxgiManager` / `ElaWinShadowHelper` 整个类包在 `#ifdef Q_OS_WIN` 里，
  不传 `-DQ_OS_WIN -D_WIN32` 就得到 "No relevant classes found"，
  链接期报 `undefined reference to vtable for ElaDxgi`。
- **图标是字体不是位图**：`Font/ElaAwesome.ttf` 打包在 `ElaWidgetTools.qrc`，
  资源名必须是 `ElaWidgetTools`（`Q_INIT_RESOURCE(ElaWidgetTools)`），
  按钮画的是 `QChar(码位)`，图标枚举在 `ElaWidgetToolsDef.h`。
- 并行调度交给 `mingw32-make -j8`。**不要自己写 job 池**：无 `trap` 的脚本里
  `jobs -rp` 不刷新，实测 13 分钟只编出 29 个 `.o`。
- **Makefile 不能含空格路径**（仓库叫 `Grancypher Rewrite`），规则与 `-I`
  一律用相对仓库根的形式，`make -C` 进根目录。
- **链接必须用响应文件**：421 个目标文件超过 32KB，报
  `Argument list too long`。且 rsp 内容不会被 MSYS 自动转换，
  `/d/...` 要手工转成 `D:/...`。
- 链接报 `Permission denied` = 上次 exe 还占着文件，先 `taskkill`。

### 验证套路

- 截图用 `PrintWindow + PW_RENDERFULLCONTENT(0x2)`。Qt 顶层窗口类名是
  `Qt683QWindowIcon`，**不是** `GrancypherShellWindow`。Ela 的菜单/提示也是同名
  顶层窗口，脚本要**按面积取最大的那个**，否则抓到 221×158 的 `QWindowPopupSaveBits`。
- CEF 内容常抓成黑块 → 走 CDP `Page.captureScreenshot`（`harness/tools/cdp.py`）。
  调试端口每次随机，从 `grancypher_host.log` 的「调试端口」行读。
- 模拟点击：`PostMessage` 投 `WM_MOUSEMOVE` / `WM_LBUTTONDOWN` / `WM_LBUTTONUP`。
  坐标必须用 **`GetClientRect` + `ClientToScreen`**，**不能用 `GetWindowRect`**——
  Ela 窗口有不可见边框 + 阴影，两者差 8px，差这点就点不中。
- `QApplication::widgetAt` 在这个窗口上一直返回 null，别指望它验证命中。
- **投消息之前先确认窗口不是最小化**（`IsIconic` / 尺寸）。最小化窗口不处理鼠标消息，
  会让人误判成「PostMessage 不生效」——为此绕过一大圈。
- **脚本必须 `SetProcessDpiAwarenessContext(-4)`**：DPI 不感知的进程拿到的
  `GetClientRect` 是 96 DPI 折算过的虚拟坐标（975×847 报成 765×670），
  而 `PostMessage` 的 lParam 按物理像素解释，于是点哪儿都偏。
- **沙箱拦的是 `SendInput`（返回 0），不是全部注入**：2026-11-02 重量，
  `SetWindowPos`、`SetCursorPos`、`mouse_event` 都真实生效（顶置位、光标位置、
  `GetAsyncKeyState(VK_LBUTTON)` 都对得上），所以拖拽类交互可以从应用外驱动，
  见 `harness/tools/probe_bookmark_drag.py`。OLE 的拖拽循环读真实光标，
  只投消息不挪光标的话落点永远停在按下那一处。
  应用内自检开关（`GRANCYPHER_SIDEBAR_SELFTEST=1` 直接调拖动那三个入口）仍然在用。
- 设置页逐页截图：`GRANCYPHER_SETTINGS_PAGE=外观` 启动后自动打开设置并跳到该页
  （页名认简体原文也认当前语言的译名）。2026-11-02 起一共十页：常规 / 游戏 /
  外观 / 网络 / 性能 / 快捷键 / 配置 / 书签 / 数据 / 诊断，原来的「侧栏」页并进了
  「外观」，GPU 与缓存、预取从「网络」挪到新的「性能」页。
- 侧栏几何：`GRANCYPHER_LOG_SIDEBAR=1` 把每段与分隔条的客户区坐标打进日志，
  照着日志里的数投消息就能命中。
- **启动必须用受管后台任务**；`(exe &)` 起的进程会被 shell 回收。

## 三、模块地图（旧版 → 新版）

| 旧版（C#） | 新版 | 说明 |
| --- | --- | --- |
| `Models/AppSettings.cs` | `core/app_settings.*` | X-macro 声明，结构体/读/写三处同步 |
| `Services/ProfileService.cs` | `core/profile_manager.*` | identity / display / directory 三者分离 |
| `BookmarkManagerWindow.xaml.cs`（树操作） | `core/bookmark_store.*` | 无 Order 字段，顺序靠数组位置 |
| `Services/BrowserEnvironmentService.cs` | `core/kernel_command_line.*` | 改成真 argv，去掉 WebView2 的引号与白名单 |
| `Services/PageCustomizationService.cs` | `host/page_script.*` | JS 逐行搬运，只把 `chrome.webview.postMessage` 换成 `cefQuery`。见 `11-page-script.md` |
| `Controls/BrowserPane.xaml.cs` 的 `OnWebMessageReceived` | `host/page_bridge.*` | 前缀分发结构保留，`CefMessageRouterBrowserSide` 承载 |
| `MainWindow.xaml.cs` 的 `ResizeToKnownGameWidths` | `host/qt_main.cc` `GameFitController` | 单栏版；分屏（P2）再扩成多栏 |
| `Services/ExtensionCaptureBroker.cs` | **删** | 原生 `chrome.tabCapture` 可用 |
| `Services/TarouCompatibilityService.cs` | **删** | 原生 `chrome.debugger` 可用 |
| `Services/ExtensionManifestPolicy.cs` | **删** | 原生 `chrome.sidePanel` 可用 |
| `Services/GbfResourceCache*.cs`（2408 行） | **P0 不迁** | 先用内核原生 HTTP 缓存，P1 再评估 |
| `MainWindow.xaml.cs` | `host/qt_main.cc`（Win32 版 `host/main.cc` 已弃用） | 窗口生命周期、输入、布局 |
| `Controls/BrowserPane.xaml.cs` | `host/cef_host.*` | 两个视图分屏 → 两个 browser |

## 四、已定的实现约束（都是踩出来的）

1. **不能走 Views 宿主。** CEF 的 Views API 没有绘制回调，走 Views 就等于把外壳
   交给 CEF 自己的窗口管理，Qt 侧拿不到那个窗口，ElaSkybound 的边框、AppBar、
   竖栏全部用不上。必须是 native 窗口 + `SetAsChild` 挂到 Qt 控件上。
   见 `06` 事实 1 与第二节。
2. **启动前必须清 `Sessions/`。** 否则强杀后下次启动会恢复出一堆独立 Chrome
   窗口，而且这些 browser 不带 `CefClient`，回调全不触发。见 `06` 事实 1。
3. **`Extensions.*` 只能在 browser 级 session 上发。** page 级（`ExecuteDevToolsMethod`）
   一律 `Method not available.`。见 `09`。
4. **browser 级 CDP 调用不能阻塞 UI 线程。** `/json/version` 要回 UI 线程收集
   target，UI 线程阻塞在 recv 上就是死锁。见 `09`。
5. **`/json/version` 是美化 JSON。** 冒号后有空格；DevTools HTTP 服务器不接受
   HTTP/1.0。见 `09`。
6. **写回 `settings.json` 不能凭空补 `Bookmarks` 键。** 旧版读到空数组、
   `bookmarks.json` 又缺失时会清空用户书签。已加回归测试。
7. **`ExecuteDevToolsMethod` 可能同步回调。** 方法不存在时结果在 `ExecuteDevToolsMethod`
   返回前就派发了，所以必须「先分配 id、先登记回调、再发送」。
8. **document-start 注入必须走渲染进程的 `OnContextCreated`。** CEF 没有
   `AddScriptToExecuteOnDocumentCreated`；浏览器进程的 `OnLoadStart` 里
   `ExecuteJavaScript` 会落在旧文档的上下文上。代价是
   `CefExecuteProcess` 不能再传 `nullptr`，见 `11-page-script.md`。
9. **`window.cefQuery` 需要渲染进程侧的 `CefMessageRouterRendererSide`。**
   `CefClient` / `CefRenderProcessHandler` 都没有 `GetMessageRouter()`，
   两侧都要自己建、自己转发 `OnProcessMessageReceived`。
10. **最小宽度不能写死成大值。** 原来写死 720 DIP（Win32 时是 `WM_GETMINMAXINFO`，
    现在是 Qt 的 `setMinimumWidth`），GBF 选「小」Size 时画布只有 ~320 CSS px，
    自动裁切算出的目标宽度被顶回来，日志里出现「900 → 524」但窗口不动。
    改成按「竖栏 + 游戏区 + 边距」算（34+180+12 ≈ 230）。

## 五、下一步顺序

### P0 收尾（不完成就不能算「能玩」）

| # | 事项 | 说明 |
| --- | --- | --- |
| 1 | ~~`host/page_script.*` + 消息通道~~ | ✅ 已完成，见 `11-page-script.md` |
| 2 | ~~配置切换（E1/E2/E3）~~ | ✅ 已完成：`--profile` → `ProfileManager` → 租约，设置界面可增删改名 |
| 3 | ~~旧版数据迁移（E7）~~ | ✅ 已完成：`MigrateLegacyProfile` 幂等，每次启动都调 |
| 4 | ~~代理模式（系统/手动/PAC）（H1）~~ | ✅ 后端早已会拼，设置界面「网络」页现在能改 |
| 5 | ~~设置界面~~ | ✅ 已完成，十一页，见第六节 |

### P1 核心（进行中）

| 项 | 状态 |
| --- | --- |
| 快捷键 D1/D5（后退/前进/刷新/主页/书签，页面内 + 窗口内） | ✅ 两条路径都通，且现在能绑组合键 |
| 快捷键 D2（鼠标右键 / 中键 / Mouse4 / Mouse5 + 修饰键） | ✅ 已完成，见第十九节 |
| 快捷键 D3/D4（同一功能多组绑定 / 书签快捷键） | ✅ 已完成：`ShortcutBindings` 成为唯一真相源，旧标量自动迁移，见第二十节 |
| 用户脚本 G1–G5 | ✅ 已完成，见第十六节（G5 为脚本错误仅进日志，行为与旧版对齐） |
| 侧栏 B1–B4（左右 / 宽度 / 段序 / 分隔条） | ✅ 已完成，见第十一节 |
| 侧栏 B5–B8（布局锁定 / 图标管理 / 更多溢出 / 弹出方向） | ✅ 已完成：B5/B8 先前已落地，B6/B7 见第二十一节 |
| 书签栏 C1–C6 | ✅ 四种形态 / 悬浮栏 / 拖动排序 / Integrated 竖栏图标已完成，见第十四节 |
| 书签管理器 C8 | ✅ 已完成，见第十五节 |
| 外观 J1 | ✅ 主题（亮/暗/跟随系统）与强调色；强调色冷启动即生效，标题栏/竖栏/窗口底按旧版比例混色 |
| 外观 J3 | ⛔ 架构受限：窗口必须不透明才能显示 CEF 子窗口，系统 Mica / 亚克力无法透出，见第二十七节 |
| 外观 J5 | ✅ 四语言（简中 / 繁中 / 英 / 日），见第二十九节 |
| 更新 K1 | ✅ 启动检查 + 菜单提示 + 跳过此版本，见第三十三节 |
| 更新 K2（下载 / 校验 / 安装） | ✅ 安装版 / 便携包下载、SHA-256、解压校验、PowerShell 替换与重启，见第三十四节 |
| 诊断 L1/L2 | ✅ 打开日志/数据目录、运行日志开关（Logs/app-日期.log）、菜单 Debug 模式（debug.enabled + Logs/debug.log）、书签体检 |
| 老板键 A4 | ✅ 已完成，见第十二节 |
| 窗口透明度 A5 | ✅ 已完成，见第二十五节（像素级效果见该节的验证边界） |
| 备份还原 E6 | ✅ 配置与书签分开备份/还原，见第二十二节 |
| 目录迁移 E5 | ✅ Move / New / Existing 三种模式、租约等待、标记续跑；缓存目录独立搬移与三选框，见第三十七节 |
| 删除配置 E1 | ✅ 三重安全校验 + 外部目录/Cookies/location 一起清理，见第三十七节 |
| 清除数据 E8 | ✅ 缓存 / Cookies / 全部三种范围，见第二十六节（站点数据按来源清，见该节的边界） |
| 缓存面板 | ✅ 占用 / 文件数 / 分类 / 磁盘剩余、体检、强制刷新，见第二十六节 |

### P2 增强

A12 双视图分屏、F5 扩展独立窗口 / 角标均已完成（角标见第十八节，侧栏 tab
见第十二节）。A14 游戏窗口静音已完成，见第二十八节；J5 四语言已完成，见第二十九节；
L3 环境报告已完成，见第三十六节。

**A5 落地位置**：整窗 alpha 走 `WS_EX_LAYERED + SetLayeredWindowAttributes(LWA_ALPHA)`，
和旧版 `Interop/WindowInterop.cs` 的 `SetOpacity` 是同一组 API；主窗口、悬浮地址栏、
书签管理器、设置窗口、悬浮书签栏同步一个值。细节、实测值与验证边界见第二十五节。

**C2–C8 已完成**（书签栏见第十四节，独立管理窗口见第十五节）。右键「编辑书签」
仍是就地对话框；书签管理器（`host/bookmark_manager.*`）提供旧版那种独立窗口的
列表 / 搜索 / 文件夹 / 批量隐藏 / 删除。A12 双视图、F5 扩展窗口与角标均已落地。

## 六、设置界面：ElaDialog + 分页自绘（2026-10-28 定案）

三种落法比较过，选了第三种：

| 方案 | 结论 |
| --- | --- |
| CEF 子浏览器 + 本地 HTML | ✗ 要多一个 renderer 进程（约 80 MB）只为几页表单；主题切换还得在 Web 侧再实现一套配色 |
| **Qt Widgets 自绘** | ✅ **采用**。91 项里 60+ 是开关/下拉/数字/文本，Ela 有现成控件 |
| Win32 原生控件 | ✗ 视觉与 Qt 外壳割裂，还得自己接 Qt 消息循环 |

`host/settings_dialog.{h,cc}`：`ElaDialog` + 左侧 `QListWidget` 导航 +
`QStackedWidget`，每页套 `ElaScrollArea`。十一个页面：

| 页 | 内容 | 对应项 |
| --- | --- | --- |
| 常规 | 启动 URL、缩放、语言、开机启动、最小化到托盘 | A1/A2 |
| 外观 | 主题（亮/暗/跟随系统）、强调色、材质下拉 | J1/J3 |
| 侧栏 | 左右切换、宽度、三段顺序、图标显隐/排序 | B1–B8 |
| 网络 | 代理模式（系统/手动/PAC）+ 各模式参数、User-Agent | H1–H4 |
| 快捷键 | 动态绑定行：手势 + 动作 + 可选书签，可增删 | D1–D5 |
| 扩展 | 扩展目录增删、`manifest.json` 校验 | F1/F2 |
| 用户脚本 | 脚本目录、「在新窗口打开」开关 | G1/G2 |
| 配置 | 列出/新建/重命名/删除/设为默认启动 | E1–E4 |
| 书签 | 新增/编辑/删除/新建文件夹、数据体检 | C7/C8 |
| 数据 | 缓存统计/体检、清除浏览器数据、用户配置/书签备份还原 | E8/E6 |
| 诊断 | 打开日志目录/数据目录、运行日志开关 | L1/L2 |

### 保存语义

底部固定一条按钮栏：**取消 / 应用 / 确定**。控件仍是一改就写回内存里的
`AppSettings` 并标 `changed_`，但落盘时机交给按钮：

| 按钮 | 行为 |
| --- | --- |
| 应用 | 调用 `ApplyCallback` 写 `settings.json` / `bookmarks.json`，刷新侧栏、快捷键、热键、书签栏、用户脚本、托管缓存；不关窗，成功后把当前值记为新的取消基线 |
| 确定 | 先应用，再 `accept()` 关闭 |
| 取消 / Esc / 关闭 | 把 `AppSettings` 和书签恢复到打开窗口或上次「应用」时的快照，并撤销语言、主题、强调色、透明度、静音、日志这些当场生效的状态，再 `reject()` |

对话框构造时（任何页面构建之前）先拍一份 `AppSettings` + 书签快照——快捷键页
一建出来就会把旧标量折叠成列表，晚拍会把这份构造副作用也当成用户改动。

取消的回滚边界：配置的新建/重命名/删除、清除浏览器数据、安装扩展这类
**一次性操作**已经写盘，取消不会撤销；按钮栏只负责「设置项 + 书签 + 外观状态」。
取消后重新对齐的是**上次应用**的状态，而不是刚打开窗口时的状态，所以
「应用 → 继续改 → 取消」会保留已应用的那一份。

`restart_required()` 单独标记「必须重启内核才生效」的项：**代理 / User-Agent /
图形后端 / 缓存优化 / 缓存目录 / 界面语言**。它们进的是命令行，CEF 没有运行时
换代理的公开接口，只能提示用户重开；提示按「累计应用过」判断，先应用再取消
仍会提示，因为那份改动已经落盘。

回归探针：`python harness/tools/probe_settings_buttons.py` 用隔离的
`LOCALAPPDATA` 启三次进程，通过 `GRANCYPHER_DUMP_SETTINGS` 定位按钮与滑杆后
用 `PostMessage` 点击，覆盖「取消还原实时透明度」「应用不关窗」「应用后再取消
回到已应用值」「确定应用并关闭」四条路径。

### 踩出来的坑

1. **布局顶部必须留 30px。** `ElaDialog` 自带一条 30 高 `ElaAppBar` 盖在客户区顶部，
   是构造函数里先建好的子控件。`root->setContentsMargins(0, 30, 0, 0)`，
   两者不重叠，AppBar 才能正常显示、拖动、缩放。
2. **首屏会停在最后一页。** `QListWidget` 在 `addItem` 过程中把 `currentRow` 带到了末项，
   之后 `setCurrentRow(0)` 因值未变**不发信号**。必须补 `pages_->setCurrentIndex(0)`。
3. **`ElaPushButton` 的 `sizeHint()` 不含左右内边距**，中文按钮被裁
   （「打开日志目录」→「]开日志目」）。所有按钮显式 `setMinimumWidth(120~130)`。
4. **宿主自己的 `Q_OBJECT` 头文件要单独 moc。** `build_qt.sh` 原来只扫 vendor 目录，
   不加进 `HOST_MOC_HEADERS` 就链接期 `undefined reference to vtable for
   grancypher::SettingsDialog`。
5. **删除配置要三重校验**：不能删当前、不能删 Default、`weakly_canonical` 规范化后
   必须落在 `ProfileRoot` 下（防路径逃逸）。
6. **别依赖菜单项点击坐标做验证**，菜单项位置算偏过一次。设置入口改成竖栏齿轮按钮
   （主）+ 系统菜单（备）。

## 七、图标：Fluent 字体（2026-10-28）

用户要求「各类按钮图标请使用 Fluent Icons」，全部换成 Windows 原生图标字体。

- 字体链 `Segoe Fluent Icons`（Win11）→ 回退 `Segoe MDL2 Assets`（Win10）。
  两者**常用码位完全一致**（Fluent 是 MDL2 超集，只在 E9xx 以上新增），
  一张映射表通吃，不用按系统分两套码位。
- **存在性判断必须比族名**：`QFontInfo(QFont(name)).family().compare(name, Qt::CaseInsensitive) == 0`。
  字体不存在时 `QFontInfo` 返回回退字体的族名；`QFont` 本身**永远「有效」**，拿它判断必然误判。
- 模块 `ElaFluentIcon.{h,cpp}`：`FontFamily()` 返回空串表示系统没有；
  `GlyphFor(ElaIconType::IconName)` 返回 `char16_t`，**未收录返回 0**，
  调用方据此回退 ElaAwesome——所以任何情况下都不会出现方框。
- **`ElaToolButton` 的字体传不进去**：图标绘制在 `Development/ElaToolButtonStyle.cpp`，
  样式层自己 `QFont iconFont = QFont("ElaAwesome")`，控件的 `setFont` 完全无效。
  只能靠动态属性 `ElaIconFluent` 通知样式层换字体，图标码位也从属性 `ElaIconType` 里读。
- **`ElaIconButton` 的像素尺寸藏在 QWidget 的 font 里**（构造函数
  `iconFont.setPixelSize(...); this->setFont(iconFont)`），绘制时用 `font().pixelSize()`
  读回来，「竖栏 15px / 关闭按钮 14px」这些既定尺寸全部保持原样。
  新增 `setFluentGlyph(char16_t)` + `_fluentGlyph` 成员。

## 八、快捷键：两条路径必须分开

- **页面内（游戏区）走 CEF。** 游戏区是 CEF 的原生子窗口，键盘事件直接进渲染进程，
  **Qt 的 QShortcut 完全收不到**。必须在 `CefKeyboardHandler::OnPreKeyEvent` 里拦，
  返回 true 就吃掉。
- **只处理 `KEYEVENT_RAWKEYDOWN`**：Windows 上 CEF 会先发 RAWKEYDOWN 再发 KEYDOWN
  （有字符时），两个都处理会让一次按键触发两遍。
- **手势字符串格式必须与 `QKeySequence::toString()` 完全一致**——设置里存的就是
  `ElaKeyBinder` 给的字符串，两边对不上就永远匹配不到。
  已知差异：Qt 用 `Esc` 不是 `Escape`、`Del` 不是 `Delete`。
- 窗口内（标题栏/菜单有焦点）用 `QShortcut`（`Qt::WindowShortcut`）；
  设置改完 `rebuild_shortcuts()` 重建。
- 动作函数读**实时值**，所以改完立刻生效，不用重启。
- 调试开关 `GRANCYPHER_LOG_KEYS=1`，把每次按键的手势打进日志（`→ 已处理 / 未绑定`）。
- **验证只能 `PostMessageW(hwnd, WM_KEYDOWN, VK, ...)` 直接投给 CEF 子窗口**：
  `SetForegroundWindow` 在非前台进程里会被 Windows 拒绝，`SendInput` 的按键会发给别的窗口。
  且**只能测单键**（PostMessage 不带修饰键状态）。

实测：`ReloadKey=F5` → 日志 `按键 F5 → 已处理` → `主框架加载完成 status=-3`，确认重新加载。

## 九、扩展加载接线（2026-10-28）

`ExtensionHost` 之前**从未被调用过**。现在挂在 `OnLoadEnd` 上
（`SetMainFrameLoadedCallback`）：`Extensions.loadUnpacked` 需要内核 CDP 端点已经起来，
而端点要等第一个 browser 建好，挂 `OnLoadEnd` 比定时器猜时间可靠。

加载跑在工作线程，**结果延迟 2s 再取**——不能在 UI 线程等，一阻塞 CDP 就死锁
（`/json/version` 要回 UI 线程收 target）。

## 十、侧栏：三段可调（B1–B4，`host/nav_rail.{h,cc}`）

竖栏不是一列按钮，是**三个可调段**（书签 / 工具 / 导航），段间一条
`6 × scale` 高的可拖分隔条。顺序、各段高度、整条宽度、靠左还是靠右，全部来自
settings.json——等价于旧版 `MainWindow.Sidebar.cs` + `Services/SidebarLayoutPolicy.cs`。

```
NavRail（宽 = SidebarWidth，按钮/图标/间距按 34 为基准等比缩放）
  ├ Section(kTools | kBookmarks | kNavigation)   顺序 = SidebarSectionOrder
  ├ Divider（6×scale，可拖）
  ├ Section(...)
  └ Divider / Section
```

### 为什么手工算几何，不用 QVBoxLayout 的 stretch

Qt 的 stretch 语义是「先满足每个控件的最小尺寸，剩下的空间按比例分」，段高**不等于**
weight 的比例。拖动分隔条时把像素换算成 weight 再交回布局，分隔条就会偏离鼠标，
手感是「拖着拖着跳一下」。

改成 `resizeEvent` 里算：

1. `可用高 = 总高 − 上下边距 − 分隔条总高`
2. 按 weight 分；某段分到的 < 内容高度就钉在内容高度，剩余按 weight 再分给其余段
   （三段最多两轮）
3. 依次 `setGeometry`

拖动用**像素**做基准：按下时记住两段实际高度，移动时
`upper = clamp(start + dy, minUpper, total − minLower)`，再换算回 weight
（相邻两段 weight 之和不变）→ 分隔条始终贴住鼠标。

### 设置项怎么真的生效

| 设置项 | 处理 |
| --- | --- |
| `SidebarWidth` | 按 `width/34` 等比缩放按钮 28、图标 15、圆角 4、间距 2、边距 3 |
| `SidebarOnLeft` | 外层 `QHBoxLayout` 换插入位置，分隔线画到贴游戏区那一侧 |
| `SidebarSectionOrder` | 渲染顺序；缺段自动补在后面 |
| `SidebarSectionWeights` | 段高比例；缺失/非法才回落到 `SidebarSectionRatio` |
| `SidebarSectionRatio` | **只当种子**，所以设置界面改成「改它就清掉书签/工具两段权重」 |
| `BookmarksAboveTools` | 只是 UI 开关，切换时**同时重写 `SidebarSectionOrder`** |
| `SidebarLayoutLocked` | 分隔条不再响应拖动、光标变箭头 |

**图标的像素尺寸藏在控件 font 里**（`ElaIconButton` 绘制时读 `font().pixelSize()`），
缩放必须连 `QFont::setPixelSize` 一起改，只 `setFixedSize` 会得到「大按钮小图标」。

### 实测

`GRANCYPHER_LOG_SIDEBAR=1` 打印每段与分隔条的**客户区坐标**：

```
order=[Tools,Bookmarks,Navigation] weights=0.5/0.3/0.2 宽=50 左置
→ 段 380 / 228 / 152，分隔条 @414 与 @651
自检拖 150px → 分隔条 @264（正好 -150），段 230 / 378 / 152
权重落盘 tools=0.303 bookmarks=0.497 navigation=0.2，重启后布局保持
```

## 十一、老板键：全局热键（A4，`host/global_hotkey.{h,cc}`）

`QShortcut` 只在本进程有焦点时生效，而老板键的意义正是「游戏全屏、焦点在别处也能
一键藏起来」，所以必须走 Win32 `RegisterHotKey`，用 `QAbstractNativeEventFilter`
接 `WM_HOTKEY`（`windows_generic_MSG` 与 `windows_dispatcher_MSG` 两种 eventType 都要认）。

- **必须带 `MOD_NOREPEAT`**：不带的话按住不放会连续投 `WM_HOTKEY`，窗口疯狂隐藏/显示闪烁。
- **注册会失败**：`Ctrl+Alt+字母` 常被微信/QQ/输入法抢占，`RegisterHotKey` 返回 0，
  要如实报错，别让用户以为绑上了。
- **窗口隐藏后照样收得到** `WM_HOTKEY`（消息投给注册时指定的 HWND），
  所以「藏起来 → 再按一次恢复」这个循环是通的。

实测：`BossKey=Ctrl+Alt+Q` → 日志「老板键已注册」→ 投 `WM_HOTKEY` 后
可见窗口数 1 → 0 → 1，日志「窗口已隐藏 / 窗口已恢复」。

## 十二、按键捕获：不能直接用 ElaKeyBinder

`ElaKeyBinder`（`Development/ElaKeyBinderContainer.cpp`）处理 KeyPress 时是**覆盖**
而不是累加：

```cpp
case Qt::Key_Control: _pBinderKeyText = "Ctrl"; break;
case Qt::Key_Shift:   _pBinderKeyText = "Shift"; break;
default: _pBinderKeyText = QKeySequence(keyEvent->key()).toString(); break;
```

按住 Ctrl 再按 H，最后拿到的是 `"H"`，修饰键全丢——它只能绑单键。
旧版快捷键默认值全是组合键，老板键更是必须用组合键（单键的**全局**热键会把那个键
从所有程序手里抢走）。

`host/key_capture.{h,cc}`：点一下进入捕获 → 忽略纯修饰键 → `Esc` 放弃 /
`Backspace`·`Delete` 清空 / 其余键输出 `QKeySequence::PortableText`（`"Ctrl+Alt+H"`）。

注意 **Windows 键在 PortableText 里叫 `Meta`**，而 `cef_host.cc` 的
`GestureFromKeyEvent` 只认 `Ctrl` / `Alt` / `Shift`，所以含 `Meta` 的绑定只在
窗口内有焦点时有效。

## 十三、验收方式

1. 单测：`bash harness/build_and_test.sh`（当前 91 个用例全过）。
2. 端到端：`python harness/tools/probe_embed.py child` —— 启动外壳、数多余窗口、
   数 page target、抓图到 `harness/out/probe_child.png`。脚本默认指向
   `grancypher_qt.exe`，要测 Win32 版就 `GRANCYPHER_EXE=grancypher_host.exe`。
3. 抓外壳图：`python harness/tools/print_window.py - out.png --proc grancypher_qt.exe`
   （按进程名 + 面积取最大，不依赖 Qt 类名）。
4. 功能：按 `01-rewrite-scope.md` §2 逐条打勾，每条要有「怎么点、看到什么」。

当前基线（2026-10-28）：`probe_embed.py child` → 进程 8 个、多余窗口 0、
page target 1、`主框架加载完成 status=200`、`游戏区适配：463 → 356`。

## 十四、书签栏四种形态（C2–C6，`host/bookmark_*` + `floating_bookmarks.*`）

书签数据层（`core/bookmark_store.*`）与 91 项设置早已就绪，这一节补的是**渲染与交互**。

| 文件 | 职责 |
| --- | --- |
| `host/bookmark_visuals.{h,cc}` | 图标绘制与缓存：图标文字 > 图片（本地/远程）> 文件夹 > 首字 |
| `host/bookmark_actions.{h,cc}` | 右键菜单、文件夹层级菜单、溢出菜单、编辑对话框 |
| `host/bookmark_bar.{h,cc}` | 内嵌栏（Top / Bottom）：折行、横向滚动、拖动排序 |
| `host/floating_bookmarks.{h,cc}` | 悬浮窗：贴边、自动换边、hover 展开、拖动把手、右侧缩放 |
| `host/sidebar_bookmarks.{h,cc}` | Integrated：书签图标铺进竖栏书签段，溢出进星标菜单 |

### 为什么自绘而不是摆一排 QToolButton

一次 `Layout()` 算出所有格子的 `QRect`，`paintEvent` 照着画，鼠标事件按同一份 rect 命中。
折行、滚动、拖动排序只依赖这一份几何，不会出现「控件位置和命中区域对不上」。

### 图标：三色混合，不是贴图

文字图标原始算法在旧版 `Services/BookmarkTextIcon.cs`（96×96 光栅），等价到 QPainter：

- 背景 `Blend(accent, dark?0.35:0.24, dark?(33,43,57):(255,255,255))`
- 字 `Blend(accent, dark?0.58:0.54, dark?(255,255,255):(25,41,61))`
- 描边 `Blend(accent, dark?0.80:0.68, dark?(100,126,156):(96,130,167))`
- 圆角 `side*0.23`，描边宽 `side*3.5/96`（96 缩到 16 时还剩半像素）
- 字号 `.65/.40/.38/.39`（1/2/3/4 字）；1–2 字单行，3 字上 1 下 2，4 字上 2 下 2
- 首字图标：底色 / 描边 / 字三档**由图标颜色按明度取**（94% / 81% / 37%，深色
  36% / 66% / 83%）。旧版 `ColorfulIcons.BookmarkInitials` 是写死的
  `#E6EEFA`/`#B5CCE7`/`#315C8B`，连 `IconColor` 都不读，换强调色一动不动；用默认
  强调色 #88AEE0 取回来的三档是 (231,239,249)/(179,203,235)/(39,87,149)，最大差
  10/255，默认皮肤看不出变化。
  圆角 `size*0.28`，字号 `size*0.43`（多字）/`size*0.58`（单字）；CJK/韩文/全角取 1 字，其余 2 字
- 图标颜色为空、或正好是旧版烤进数据的默认值 `#88AEE0`，都表示「没为这条书签单独
  挑过颜色」，绘制时解析成主题的 `PrimaryNormal`，即跟随当前强调色。见「四十二」。

远程图标走 `QNetworkAccessManager` 异步下载，用 **token 观察者**通知重绘
（`AddObserver` 返回 id，控件析构时 `RemoveObserver`），不要用轮询。

### 悬浮窗几何：跟主窗口走，不跟屏幕走

- `BookmarkFloatSide` 三档：Left / Right / Opposite（Opposite = 贴在侧栏反面）。
- `BookmarkFloatDocked && AutoFlipDockedPanels` 时那一侧放不下就换边。旧版
  `ChooseDockSide` 判断右侧用**展开宽度**（保证 hover 展开不顶出屏幕），左侧在图标态
  用折叠宽度 `MinIconWidth`——照抄了这个不对称。
- 非贴边时位置 = 主窗口左上角 + `BookmarkFloatOffset*`，拖动结束写回偏移并落盘。
- 主窗口移动/缩放/显示时用 `WindowFollower`（`installEventFilter` 监听 Move/Resize/Show）
  重新 `Reposition()`，否则窗口一动面板就留在原地。

### Integrated：书签直接铺进竖栏（`host/sidebar_bookmarks.*`）

旧版 `BookmarkBarMode=Integrated` 不是「侧栏放一个星标按钮弹菜单」，而是把
`ShowInSidebar` 的书签图标**常驻**铺在书签段里，点一下就导航。现在照这个做：

- 段高 / 行高算出可见条数，**星标固定占第一格**，书签图标从第二格往下铺；
  装不下的书签收进星标菜单（`ShowBookmarkOverflowMenu` 的 `skip` = 已显示条数），
  所以书签再多也不会把书签段的最小高度顶出去，分隔条仍可拖。
- 星标菜单顶部是「收藏当前页面」（走轻量收藏对话框，见第十五节），中间是未铺下的
  书签，底部是「管理书签…」；菜单和主菜单共用 `host/popup_menu.h` 的皮肤，
  圆角、字号、行高、分隔线与系统菜单一致。
- 菜单定位不再假设固定宽度：`ShowBookmarkOverflowMenu` /
  `ShowBookmarkFolderMenu` 先把内容建好，`ensurePolished()` + `sizeHint()` 拿到
  **实际尺寸**再交给 `MenuPlacement` 算落点。竖栏星标菜单右侧贴栏 5px，书签栏
  星标菜单左对齐、贴栏底；之前写死 240 会让 180 宽的菜单离星标差出一截。
- 图标、右键菜单、文件夹层级全部复用 `bookmark_visuals` / `bookmark_actions`，
  和 Top / Bottom / Floating 栏是同一套绘制和菜单。
- 只有 `BookmarkBarMode=Integrated` 才显示竖栏书签段。Top / Bottom / Floating
  下整段 `setVisible(false)` 并 `NavRail::RefreshSections()` 重新排版，不留星标空行
  （用户实测反馈「书签栏在顶端，侧栏为什么还有书签区」就是这里只关了书签条）。
- 内嵌书签栏的星标不再是死按钮：`BookmarkBar::SetMenuCallback` 由宿主接到同一个
  溢出菜单，顶部栏往下弹、底部栏往上弹；加号按钮打开收藏对话框。
- 配色走 `BasicHover` / `BasicPress` / `BasicText` 并监听 `themeModeChanged`；
  亮/暗两套像素校验由 `harness/tools/probe_sidebar_bookmarks.py` 完成
  （含「星标在首行」「菜单实际宽度 ≤220、右边距栏 6px」「点击第二条书签 → /b」）。
  `harness/tools/probe_bookmark_bar.py` 负责 Top 模式的「侧栏无书签段」、
  「栏星标菜单贴栏」「加号 → 收藏对话框」。
  截图见 `harness/out/bookmark_star_menu.png`；本轮探针产物在临时目录，
  可复跑脚本重新生成。

踩坑：`leaveEvent` 里不能清 `pressed_`。工具提示弹出或合成鼠标消息都会触发一次
瞬时 Leave，清掉后 `mouseReleaseEvent` 看到的 `pressed_` 已是 -1，点击被静默吞掉。
按下期间 Qt 持有鼠标抓取，真正松开时 release 仍会送到控件（坐标在外则 `index=-1`）。

### 行预算（照搬 `RefreshBookmarks`）

```cpp
bool show_handle = settings_->bookmark_float_drag_handle_enabled && max_rows >= 3;
bool show_add = max_rows - (show_handle ? 1 : 0) >= (total_pinned_ > 0 ? 3 : 2);
int fixed = 1 + (show_add ? 1 : 0) + (show_handle ? 1 : 0);
int slot_count = std::max(0, max_rows - fixed);
int visible = total_pinned_ <= slot_count ? total_pinned_ : std::max(0, slot_count - 1);
```

`slot_count - 1` 是给「溢出」行留位；只有 `visible < total_pinned_` 时才加溢出项。

### 与旧版对齐时改掉的三处偏差

1. **图标态静止宽度恒为 `MinIconWidth`(44×scale)**。旧版 `CurrentWidth` 在图标态直接
   `: MinIconWidth`，`BookmarkFloatIconWidth` 只写不读（拖动缩放会写，但宽度不读它）。
   我们一开始读了这个设置，导致「拖完图标宽度就停在新宽度」——已改回恒 44。
2. **设置页没有「完整宽度 / 图标宽度」**。旧版 `SettingsWindow.xaml` 只有形态/显示图标/
   透明度/磁吸/拖拽条/拖拽位置，宽度靠面板右侧拖动改。已删掉这两个控件。
3. **缩放滑杆范围 0.75–2.0、步进 0.05**（旧版 `BookmarkBarScaleSlider`）。

### 踩出来的坑

- **`slots` 是 Qt 宏**：`int slots = 0;` 展开成 `int = 0;`，报
  `expected unqualified-id before '=' token`。改名 `slot_count`。
- **`ElaThemeColor(mode, Name)` 是宏**：第二个参数会被拼成 `ElaThemeType::<名字>`，
  不能塞三元表达式，要按分支各写一次。
- **弹出菜单必须堆分配**：`popup()` 是异步的，栈上的 QMenu 出作用域就销毁、闪一下消失。
  用 `new QMenu(anchor)` + `ui::PolishPopupMenu(menu)` + `aboutToHide` 里 `deleteLater()`，
  顺带把 `on_closed` 回调给悬浮窗，用来「菜单开着时别收起」。
- **`BookmarkStore` 指针在 `Move` / `Remove` 后失效**：要用的 `id` / `title`
  必须先拷成 `std::string`。
- **悬浮窗用 `WA_TranslucentBackground` 是对的**：第二节那个「分层窗口不绘制原生子窗口」
  只针对主窗口（CEF 挂在那里）。悬浮面板全是 Qt 自绘，没有原生子窗口，分层窗口反而
  是圆角和透明度的前提。
- **`PostMessage` 的 `WM_MOUSEMOVE` 不产生 Qt `enterEvent`**：沙箱不能移动真实光标
  （`SetCursorPos` / `mouse_event` 被静默拦截），合成消息会让 Qt 立刻判定光标不在窗口上
  并触发 leave。验证 hover 展开用 `GRANCYPHER_FLOAT_EXPANDED=1` 强制展开抓图。

### 调试开关

- `GRANCYPHER_LOG_FLOAT=1`：打印悬浮窗几何（owner / work / 落点 / 宽度 / 贴哪边 / docked / 偏移）。
- `GRANCYPHER_FLOAT_EXPANDED=1`：启动即展开，用于核对展开态布局。

### 实测（2026-10-29）

- **Top + Full**：顶部一行 `☆ ＋ My Page / 每日任务 / 编成 / 资料夹 / 攻略站 / Wiki / 四个字的图标 / 一个很长很长…`，
  文字图标三色、首字图标、文件夹图标、省略号全部正确。
- **Bottom + Icons + 2 行**：底部一行图标格，位置在游戏区下方、竖栏底端。
- **Floating + Icons**：静止 44×297（逻辑），悬停展开 142×297，`My/任务/编/文件夹/攻略/Wi/ABCD/—`
  全部正确；右侧放不下时自动翻到左侧（`1028,48 左`）。
- **右键菜单**：`Qt683QWindowPopupSaveBits` 270×190，编辑书签 / 以当前网址替换书签地址 /
  从侧边栏隐藏 / ──── / 删除书签，与旧版一致；皮肤和主菜单同一套（`popup_menu.h`）。

2026-10-31 Top 模式回归（`probe_bookmark_bar.py`，900×780 逻辑 @150%）：

- 侧栏日志 `书签段: 隐藏（书签栏有自己的入口）`，没有 `侧栏书签项` / `侧栏书签菜单`；
- 书签栏星标位于 `1,30 24×24`，菜单 180×190 落在 `81,114`（栏底、与星标左对齐）；
- 点加号出现 440×310 的「收藏当前页面」，不再是书签管理器；
- 菜单与窗口用 WGC/屏幕两张图拼合，产物 `top-star-menu.png`、`add-bookmark-dialog.png`。
  当时把截图里的黑条归成「DWM 材质不进 BitBlt 的取样现象」，这个结论是错的：
  2026-11-02 用 Windows Graphics Capture 按 HWND 取合成后的画面，纯色深色下书签栏
  确实是 (0,0,0)——控件声明了 `WA_OpaquePaintEvent` 却不铺底色，那一行从来没被
  写过。根因与修法见 `docs/14-material-feasibility.md` 的 2026-11-02 一节。

## 十五、书签管理器窗口（C8，`host/bookmark_manager.{h,cc}`）

对应旧版 `BookmarkManagerWindow.cs`（622 行）+ `BookmarkManagerWindow.TextIcons.cs`（132 行）。
这是「编辑书签」的真正落点：旧版右键「编辑书签」不是弹个就地对话框，而是**打开管理器并选中该条**。
这个入口保留；「收藏当前页」（工具栏加号 / Ctrl+D）改走轻量的
`host/bookmark_add_dialog.*`，不再为了加一条书签打开整扇管理器。

### 结构

| 部分 | 实现 |
| --- | --- |
| 窗口 | `ElaDialog`，**820×600**（最小 700×480），以主窗口为中心并 clamp 到工作区；可最大化 |
| 左 | `QTreeWidget`（缩进 14 / 行高 28 / 图标 14），底部一条「顶层」投放条 |
| 右 | `ElaScrollArea` 里的编辑列：`QFormLayout` 名称 / 网址 / 图标地址 / 预览+三个图标按钮一行 / 文件夹+侧栏勾选同一行 / 保存 / 删除 |
| 窄窗口 | **始终左右排**；最小宽 700 由右栏决定（三个图标按钮各 112 并排），再窄会裁字，所以不允许继续缩 |

右列用 `QFormLayout` 的 `WrapLongRows` + `AllNonFixedFieldsGrow`：窗口变窄时标签可换行、
输入框继续吃掉剩余宽度；图标操作从原来的三整行压成一行，文件夹和「显示在侧边栏」同排，
整体高度比旧版少一半。提示语「扩展通过原生书签接口读取…」沉到窗口底部，不再插在编辑区中间。

固定左右排而不是窄了切成上下：这套表单的方向切换会让树只剩三成高，反而更难用；
最小尺寸取「左右双栏 + 右栏控件完整」的实际下限 700×480，窗口再小就被钳住。

### 收藏当前页面（`host/bookmark_add_dialog.*`）

440×310 的 `ElaDialog`：名称 / 网址 / 文件夹 / 「显示在侧边栏」/ 取消·收藏。
名称非空、网址必须是 http(s)，错误就红字留在框内，不关窗；成功后 `BookmarkStore::Add`
返回 id，宿主保存 `bookmarks.json` 并刷新书签栏。以前工具栏加号走的是
「打开管理器 + 新建草稿」，看起来像点加号弹出了整个管理器，现在只剩这一张小窗。

### 草稿机制

点「新建书签 / 新建文件夹」不写 `BookmarkStore`，先进 `drafts_`（id 形如 `draft:1`），
保存时才走 `Add()`。这样切走或关窗不会在数据里留下半条书签。树里草稿和真实项一起显示，
但**不参与拖动排序**（`HandleDrop` 开头直接挡掉）。

`drafts_` 是 `std::vector`，`push_back` 会让之前拿到的 `Bookmark*` 全部失效——
**一律按 id 查**（`DraftById`），不要缓存指针。

### 拖动排序

自定义 `BookmarkTree`：`startDrag` 记下被拖项，`dropEvent` 按 `dropIndicatorPosition()`
分成三态——`AboveItem` → `kBefore`、`OnItem` 且目标是文件夹 → `kInside`、其余 → `kAfter`；
落在空白处 = 顶层末尾。列表底部还有一条 `RootDropBar`（旧版也有），专门用来「拖回顶层」。
右键菜单另有「上移 / 下移」，越界置灰。

### 图标

- 「自定义文字图标…」：最多 4 字 + 「跟随强调色」+ 7 个强调色预设 + 自选颜色 +
  84/24/16 三档预览，按字数自动排版（单字居中、双字并排、三字上一下二、四字两行两列）。
  「跟随强调色」存的是空值，色块用当前强调色画，否则那一格是空白。
- 「选择本地图标文件…」：**复制**到 `%LOCALAPPDATA%\Grancypher\BookmarkIcons\<uuid>.<ext>`
  再写 `file://`。旧版也是复制，不引用原路径——否则用户删了原图书签就变首字。
- 「使用默认图标」：清空 `IconText` 与 `IconSource`。

### 踩出来的坑

1. **`ElaText` 默认像素是 28**，不显式指定就比输入框还高。整个对话框第一次跑出来
   「名称 / 网址」全是巨字号，就是漏了这个。统一用 13（标签）/ 11（提示）。
2. **新建草稿不能走 `Select()`**。`Select()` 第一步是 `CaptureDraft()`，会把编辑区里
   **上一个**书签的内容写进刚建好的草稿，默认标题「新书签」直接被覆盖成上一条的名字。
   拆成 `Select()`（先 CaptureDraft 再 FillEditor）与 `FillEditor()`（只灌数据），
   新建入口只调后者。
3. **`QTreeWidgetItem` 没有 `nextSibling()`**，只能 `parent->child(i)` / `tree->topLevelItem(i)`
   按下标遍历。`FindItem` / `RefreshRowIcons` 都是递归 + 下标。
4. **树项指针在 `Reload()` 之后全部失效**（整棵树 `clear()` 重建）。任何跨 Reload 的引用
   都必须先存 id。
5. **投给非激活顶层窗口的合成鼠标消息 Qt 不处理**：`PostMessage` 返回 1、界面毫无反应。
   先把窗口切到前台（跨进程要用 `AttachThreadInput` 绕过焦点锁）就能投中；选中 /
   草稿 / 拖动既可以这样从外面驱动，也可以从应用内驱动（见下面的自检开关）。
6. 图标预览槽没有图标时会「消失」，看不出这里有个控件——空态画一圈虚线框。
7. **管理器不能留给 `~ElaWindow` 去删**。它是主窗口的子对象，但 CEF 退出后 Qt 已经开始
   卸风格插件，`~ElaDialog` 里的 `setVisible(false) → isActiveWindow()` 会读到已卸的
   `QStylePlugin`，进程以 `0xC0000005` 退出（旧版二进制同样能复现）。`app.exec()` 返回后
   立刻 `delete bookmark_manager` 并置空，问题消失。

### 调试开关

- `GRANCYPHER_OPEN_BOOKMARK_MANAGER=1`：启动 1.2s 后直接打开管理器。
- `GRANCYPHER_OPEN_ADD_BOOKMARK=1`：启动 1.5s 后直接打开「收藏当前页面」。
- `GRANCYPHER_BM_SELFTEST=1`：逐条跑选中 / 文件夹 / 新建草稿 / 拖动排序 / 保存往返，
  结果写 `grancypher_host.log` 的 `[bm]` 行。
- `GRANCYPHER_BM_NARROW=1`：把窗口缩到 520×760，核对最小宽被钳在 700 且仍是左右排。
- `GRANCYPHER_BM_TEXTICON=1`：打开「自定义文字图标」对话框（模态，截图用）。
- `GRANCYPHER_LOG_BM_ROWS=1`：每次 `Reload()` 之后把每一行在窗口客户端里的位置
  （Qt 逻辑像素）打进日志，并记下选中变化——拖放探针靠它算落点。
- 缩放后日志打 `调试：管理器缩到最小 size=700x760`；探针
  `harness/tools/probe_bookmark_manager.py` 依此断言 820×600 → 700×760，
  并核对退出码为 0。

### 实测（2026-10-31）

自检输出（`[bm]` 行，行为未变）：

- 选中首条 → `bm01 / My Page / https://…/#mypage`，编辑区可用、预览有图、文件夹下拉 2 项。
- 选中文件夹 `bm04` → **网址输入框与标签一起隐藏**，符合旧版。
- 新建书签草稿 → 名称「新书签」、网址可见；新建文件夹草稿 → 名称「新文件夹」、网址隐藏。
- 拖动排序：`隐藏的` 拖到最前 → 顺序变成 `隐藏的,My Page,每日任务,…`；
  拖回顶层末尾 → 完全还原。
- 保存往返：`Add` 成功（9→10 条，标题/地址正确），`Remove` 后回到 9 条。
  **`Delete()` 没做端到端验证**：它有模态确认框，自检里会卡死，只验证了 store 层的 `Remove`。
紧凑/响应式（`probe_bookmark_manager.py`，150% DPI）：

- 默认 1230×900 物理（820×600 逻辑），左右排；图标按钮 112 逻辑宽，
  「本地文件…」完整显示，预览与三个按钮只占一行。
- 强制缩到 520×760：Qt 尺寸停在 700×760，150% DPI 下实测窗口 1080×1140 物理，
  仍是左右排；右栏「本地文件…」「文字图标…」「默认图标」完整显示，没有被裁字。
- 关闭管理器再退出：退出码 0（修复前 3221225477）。
- 产物：`manager-default.png` / `manager-narrow.png`（临时目录，脚本可重跑）。

### 拖放排序删行回归（2026-11-02）

上面 10-31 那条「拖动排序」是**假绿**：自检直接调 `HandleDrop`，绕过了 Qt 的拖动
回路，而这个 bug 只在回路里发作。

- 现象：在左边列表把一行拖到另一行后面、或拖进文件夹，顺序确实改了、
  `bookmarks.json` 也写对了，但**刚放下的那一行从列表里消失**（重开管理器又回来）。
- 根因：`BookmarkTree::dropEvent` 自己搬完数据后 `acceptProposedAction()`，可模型
  从没走过 `dropMimeData`，`QAbstractItemView::dropEventMoved` 一直是 false；于是
  `startDrag()` 见 `drag->exec()` 返回 MoveAction 就替模型收尾——`clearOrRemove()` →
  `QTreeModel::removeRows(当前选区)`。而 `HandleDrop` 成功后的 `Reload()` 末尾那句
  `setCurrentItem()` 在 SingleSelection 下正好把刚放下的那一行重新选中，删的正是它。
  落到空白处 / 顶层条上的无操作同样删行。
- 修法：两处 `dropEvent` 一律 `event->ignore()`（数据已经搬完，接受只会换来一次删
  行）；被拖项从 `QTreeWidgetItem*` 换成记 id（`Reload()` 之后旧指针是野的）。
- 量法：`harness/tools/probe_bookmark_drag.py`。OLE 的拖拽循环读**真实光标**，
  PostMessage 的移动消息能让 Qt 起拖、但落点永远停在光标处，所以探针用
  `SetCursorPos` + `mouse_event`（这台机器 `SendInput` 被拦，返回 0）。断言三样：
  `[bm] 拖放：源=… 目标=… 移动=…`、`[bm] 拖放收尾后行数=` 仍是 5、最后一块
  `[bm] 行` 几何里的顺序。对照实验：把 `IgnoreDrop` 换回 `acceptProposedAction()`
  重链，同一拖量到 `行数=4`——探针确实看得见这个 bug。
- 顺带：`probe_bookmark_manager.py` 的「缩到 520×760」这一步现在是红的，**与本次
  改动无关**（11-02 01:35 那份 `grancypher_probe.exe` 上同样失败）：日志
  `调试：管理器缩到最小 size=820x600`，说明 `resize(520, 760)` 整个没生效，不是被
  最小宽钳住。另开一条待查。

## 十六、用户脚本（G1–G4，`host/user_scripts.{h,cc}`）

对应旧版 `Services/UserScriptService.cs`（381 行）+ `ExtensionUserScriptRuntime.cs`（620 行）。

### 分工

| 层 | 职责 |
| --- | --- |
| 本模块（C++，浏览器进程） | 读文件、解析 `==UserScript==` 元数据、生成注入脚本 |
| 页面侧（JS） | 判断 URL 匹不匹配、调度 `run-at`、提供 `GM_*` 接口 |

**匹配为什么放页面侧**：注入点是 `OnContextCreated`，那时还不知道这个文档
最终会导航到哪里（`about:blank` 也会建上下文）。宿主侧做匹配就得靠 URL 变化
事件补注入，漏一次导航脚本就整页不跑。页面侧判一次 `location.href` 成本几乎
为零，且天然覆盖所有导航。旧版也是这个结构。

### 每脚本一段，不是一个合并的包

`BuildUserScriptInjections` 返回 **N 段自包含 IIFE**，渲染进程对每段单独
`ExecuteJavaScript`。原因：脚本正文是**作为代码**嵌进去的（不能当字符串再
eval——GBF 页面的 CSP 可能禁掉 `unsafe-eval`）。一旦合并，任何一个脚本的语法
错误都会让整包解析失败、所有脚本一起不跑。旧版是每个脚本单独
`AddScriptToExecuteOnDocumentCreated`，这里保持一致。

配套的细节：脚本正文后面**必须补一个换行**再接 `}).call(window);`，否则最后
一行是 `// 注释` 且无换行时，收尾代码会被一起注释掉，整段变成语法错误。

### 关键事实：document-start 时 `document.documentElement` 是 null

实测（`hello.user.js` 在注入瞬间记录 `document.documentElement === null`）：
`OnContextCreated` 比页面解析还早，DOM 树一个节点都没有。旧版 WebView2 的
`AddScriptToExecuteOnDocumentCreated` 也是同一时机，所以这不是退化，但**写
脚本的人必须知道**：`@run-at document-start` 里不能直接
`document.documentElement.appendChild(...)`，要等 `DOMContentLoaded`。

### GM_* 实现

`GM_getValue/setValue/deleteValue/listValues` 落在 `localStorage`，键前缀
`__grancypher_userscript_<id>_`（与旧版一致，跨页面/跨会话都在）。
`GM_addStyle` / `GM_openInTab` / `GM_info` / `unsafeWindow` 都有。
`GM_registerMenuCommand` 会把菜单项通过 `cefQuery` 上报宿主，宿主存在
`page_bridge.cc` 的 `g_userscript_menu` 里，系统菜单每次弹出时取快照渲染
（见下面的「脚本菜单」）。`GM_getResourceText/URL` 读的是 G4 准备好的
`Resources`（见下文「G4：@require / @resource」）。

### 脚本菜单（G3）

旧版把脚本菜单挂在 `MoreFlyout` 的「用户脚本」子菜单里，条目文案是
`脚本名 · 菜单标题`。重写版放在主窗口系统菜单的「更多工具」下面，行为一致：

- `page_bridge` 新增 `UserScriptMenuCommands()`（拷贝快照）、
  `ClearUserScriptMenuCommands()`、`BuildUserScriptMenuInvokeScript()`。
- 主框架开始加载（`OnLoadingStateChange(isLoading=true)`）时清空——和旧版
  `NavigationStarting` 里清菜单时机一致，避免上一页的条目残留。
- 子菜单在 `aboutToShow` 时重建，没有条目整项隐藏；点击后
  `ExecuteJavaScript` 派发 `grancypher:userscript-menu-invoke`，页面里的
  `GM_registerMenuCommand` 回调被调用。只把 id 拼进 JS（转义引号/反斜杠/
  控制字符），caption 不参与代码生成。
- 排查开关 `GRANCYPHER_USERSCRIPT_MENU=1` 在 12 秒后弹出该子菜单；
  `=invoke` 再触发第一项。实测（本地 8000 端口页面 + 临时测试脚本）：
  日志 `注册菜单项：菜单探针 / 测试命令` → 菜单 `1 项` → 触发后页面回报
  `grancypher:probe:menu-invoked`；弹窗截图 `harness/out/userscript_menu.png`
  显示「菜单探针 · 测试命令」。测试脚本与临时 HomeUrl 已从 Test 配置还原。

### G4：`@require` / `@resource`（2026-10-30）

旧版在「准备」阶段下载依赖、把正文/Base64 缓存进 `settings.json` 的
`Requires` / `Resources`，注入时把 require 源码拼在脚本前、resource 包成
`data:` URL 交给 `GM_getResourceText/URL`。重写版按同一契约实现，分两层：

| 层 | 文件 | 职责 |
| --- | --- | --- |
| core（纯逻辑，113 条单测覆盖） | `core/user_script_assets.{h,cc}` | 解析地址/`#integrity`、判定远端还是本地、路径逃逸检查、缓存命中、24 项/2 MB/12 MB 限额 |
| host（I/O） | `host/user_script_prepare.{h,cc}` | 用 `CefURLRequest` 下载、读本地文件、BCrypt 校验摘要、写回缓存、进度回调 |

**为什么用 `CefURLRequest` 而不是 `QNetworkAccessManager`**：GBF 必须走
SOCKS5，代理参数是喂给 CEF 的；Qt 侧那个管理器不吃这套配置，接上去就是
「设置里代理好使、依赖静默下载失败」。`CefURLRequest` 与页面共用 request
context，代理/DNS/证书链全部一致。回调回到 UI 线程，调用方用
`processEvents` + `PumpCefMessageLoop()` 等结果，带 30 秒超时和可取消。

**安全规则与旧版逐条对齐**（这正是依赖下载不能随便放开的原因）：

- 只接受 `https://`；`http://`、其它 scheme 一律拒绝。
- 拒绝 loopback / `localhost` / `.local` / 任何 IPv4/IPv6 字面量 /
  带 userinfo 的地址；重定向后的最终 URL 再校验一遍（防 https → 内网跳转）。
- 本地依赖只允许脚本所在文件夹内的相对路径，`%xx` 解码后按段归一化，
  拒绝绝对路径、盘符、`:`（NTFS 数据流）和 `..` 逃逸。
- 单项 ≤ 2 MB，require + resource 总数 ≤ 24，合计 ≤ 12 MB（resource 按
  Base64 长度 × 3/4 估算，与旧版一致）。
- `#md5|sha256|sha384|sha512=...`：取最后一个受支持算法，hex 或 Base64
  均可，BCrypt 计算后常量时间比较。
- 缓存命中规则：require 按 `Address`、resource 按 `(Name, Address)`；
  「重新读取」强制刷新；声明被删掉后旧缓存同步丢弃。
- 缺依赖时**跳过整个脚本**并打 ⚠，不降级运行一半——旧版同样如此。

**注入细节**：require 源码直接作为代码嵌入（不 eval，绕开 CSP 的
`unsafe-eval` 限制），去掉 UTF-8 BOM；如果依赖里有 jQuery，额外套一层
`noConflict(true)` 隔离，避免脚本的 jQuery 覆盖游戏自己那份。resource 以
`{text, url: "data:<type>;base64,..."}` 传入。

**接线位置**：启动时在 `InitializeCef` 之后、建 browser 之前准备一遍缓存
（用缓存优先，不联网重下）；设置页「添加脚本」和「重新读取」会即时准备，
失败时保留原条目并显示原因。

### 实测（2026-10-30，本地测试页 + 临时配置 G4Test）

- 首次准备：`[us] 依赖已读取 … require dep.js（31 字节）`、
  `… require jquery.fake.js（80 字节）`、`… resource res.txt（6 字节）`，
  随后 `依赖准备完成 …：2 个 require，1 个 resource，117 字节`。
- 运行结果：脚本正文故意抛错，把三个值拼进错误信息 →
  `脚本报错 G4 Dependency Self Test（execution）：Error: REQ=REQ_OK;RES=RES_OK;JQ=JQ_OK`。
  证明 require 代码确实先执行、`GM_getResourceText` 拿到内容、jQuery
  `noConflict` 包装没破坏脚本对 `jQuery` 的引用。
- 缓存复用：把 require/resource 预填进 `settings.json` 后重启，日志里
  **没有任何「依赖已读取」**，只有 `依赖准备完成 …：115 字节`（走缓存，
  未读磁盘/网络）。
- 失败路径：追加一个 `@require https://nonexistent.invalid/a.js` 的脚本 →
  `依赖读取失败 …：下载失败（内核错误码 -105）`（`ERR_NAME_NOT_RESOLVED`）、
  `依赖准备失败，本次跳过脚本 G4 Remote Failure`，注入阶段只报
  `准备注入 1 个用户脚本`，坏脚本没有进页面。
- **未验证**：真正的 HTTPS 远端下载成功路径。本机当前无外网，而回环
  HTTPS 按旧版规则必须拒绝，所以只能验证 DNS 失败的报错链路；
  代理走 `CefURLRequest` 是设计选择，但**没有在真实 SOCKS5 下实测**。
- G5 的行为已对齐：旧版也只把脚本错误写进日志（`LogUserScriptError` →
  debug.log），没有界面；新版进 `grancypher_host.log` 的 `[us]` 行，
  不再额外做错误面板。

### 界面

设置对话框新增「用户脚本」页：列表带勾选框（勾选即启停）、三个按钮
（添加脚本… / 重新读取 / 删除）、下方一行状态文字。**旧版没有全局开关**
（`AllowUserScripts` 是 Chrome 扩展的 `userScripts` 权限，不是这个），
所以这里也不加。

### 生效时机

改完脚本不用重启进程：关掉设置对话框时会把新的注入列表通过
`CefProcessMessage`（`grancypher:user_scripts`）推给渲染进程，**下次页面
加载生效**。不重建 browser——那会丢掉登录态和当前这一局的进度。

### 踩出来的坑

1. **`requires` 是 C++20 关键字**。`UserScriptMeta` 里原本叫 `requires`，
   直接 `expected unqualified-id before 'requires'`。改名 `require_urls`。
   `app_settings.h` 里的 `UserScriptEntry::require_entries` 早就踩过同一个坑。
2. **`ElaText` 默认 28px**（同第十五节）。设置页的状态行必须显式给 11。
3. **`itemChanged` 在填表时也会发**。`ReloadUserScriptList` 里
   `setCheckState` 会触发信号，把「正在重建列表」误当成用户点了勾，
   必须用 `loading_user_scripts_` 挡住。
4. 合成鼠标消息对**模态对话框**同样无效（截图 md5 不变）。所以勾选框和
   「重新读取」的验证走 `GRANCYPHER_US_SELFTEST`：用 `setCheckState` 驱动，
   和真实点击是同一条信号路径。

### 实测（2026-10-29）

- 注入：`[us] 准备注入 2 个用户脚本`，页面里 `data-us="42|noDocElementAtStart=true"`、
  `#us-marker` 存在、`localStorage` 里 GM 值 = 42。
- 报错通道：故意 `throw new Error('boom-from-userscript')` 的脚本 →
  `[us] 脚本报错 报错自检（execution）：Error: boom-from-userscript`。
- 匹配：`@match http://127.0.0.1:*/*` 只在测试页命中，GBF 页面不注入。
- 勾选：`注入自检=on → off → on`，只影响被点的那一条。
- 重新读取：磁盘上改成 1.2、`settings.json` 里还是 1.1，点重读后日志报
  `v1.2` —— 证明确实重读了文件。
- 运行时下发：`[cef] 用户脚本已下发：2 段`，随后 CDP 导航到新 URL，
  脚本仍注入、GM 值仍是 42。

## 十七、地址工具栏（`host/address_bar.{h,cc}`）

Chrome 风格的地址栏：后退 / 前进 / 刷新 / 主页 / 地址输入框 / 扩展图标 / 「…」。

### 为什么自绘

CEF 的 Views 工具栏只在 `use_views` 模式下提供，而那个模式要求外壳整个交给
CEF 画（含边框），与「Qt 外壳 + `SetAsChild` 原生子窗口」的结构冲突（见
`06-cef-runtime-choice.md`）。所以是普通 Qt 控件。

### 常驻悬浮（2026-10-30 改）

工具栏**不再有内嵌形态**，永远悬浮在游戏网页本体之上，宽度与游戏视口同宽。

**悬浮不能用布局叠层实现。** 游戏区挂的是 CEF 的**原生子窗口**，原生子窗口
由系统合成，永远画在父窗口的绘制内容之上——Qt 控件放上去会被整个盖住
（与 `WA_TranslucentBackground` 那个坑同源，见第二节）。

所以工具栏是**独立顶层窗口**：`setParent(主窗口, Qt::Tool |
FramelessWindowHint)`。既是独立窗口（能盖住原生子窗口），又因为是带 parent 的
`Qt::Tool`，会跟着主窗口一起隐藏 / 最小化。`AttachTo(viewport)` 在视口建好后
调用一次，几何取 `anchor->mapToGlobal(0,0)` + `anchor->width()`；主窗口
`Move/Resize/Show` 时由装在 `anchor_->window()` 上的 `eventFilter` 重算。
游戏画面因此直接顶到标题栏下方，工具栏是盖上去的，不占布局行。

### 显隐动画

竖栏「Globe」切换显隐，播 **220 ms** 的推入推出 + 淡入淡出：

- 显示：从「目标位置上方一个工具栏高度」滑下来，`windowOpacity` 0 → 1，OutCubic；
- 隐藏：向上滑出同样距离，透明度 → 0，InCubic，播完才真正 `hide()`；
- 位置和透明度用 `QParallelAnimationGroup` 并行跑，同一个缓动；
- 显隐状态以 `bar_visible()`（`visible_target_`）为准，**不要用 `isHidden()`**
  ——带 owner 的窗口在 owner 隐藏时 `isVisible()` 仍可能为 true；
- 拖动 / 缩放主窗口时 `Reposition()` 会先定格动画再贴回锚点，动画不会把窗口
  带回旧位置；
- 启动恢复**不播动画**（`SetBarVisible(visible, false)`），一打开就看到工具栏
  从上面滑下来会很怪。


### 高度

三档：紧凑 30 / 标准 36 / 宽松 44。按钮 = `height - 8`，图标 = 按钮的 0.54 倍
（比例与竖栏 34 → 28 → 15 一致）。**图标像素尺寸藏在 `ElaIconButton` 的 font
里**，只 `setFixedSize` 会得到「大按钮小图标」，必须连 `QFont::setPixelSize`
一起改。

### 界面状态存哪

`<profile>/shell_ui.json`，**不进 `settings.json`**——后者是旧版兼容契约
（90 个键、往返零新增），多塞一个键就破坏「旧版读回去不丢不增」。窗口几何
之所以能在 settings.json 里，是因为旧版本来就有 `WindowX/WindowY`。

```json
{
  "address_bar_visible": true, "address_bar_height": 36,
  "address_bar_navigation_visible": false, "address_bar_address_width": 0,
  "address_bar_address_visible": true
}
```

`address_bar_floating` 这个键已随内嵌形态一起删除；旧文件里残留的键在读取时
被忽略，下次保存就不再出现。

### 导航与状态

- 导航：`NormalizeUserUrl`（已知 scheme 放行 / 像域名补 `https://` / 其余走
  Bing 搜索）+ `NavigateTo`。**不能只判「冒号前像不像 scheme」**：
  `127.0.0.1:8899` 也符合那个形状，会被当成 scheme 直接导航失败。
- 状态：`CefDisplayHandler::OnAddressChange`（只认主框架，否则地址栏会被广告
  iframe 抢走）+ `OnTitleChange` + `OnLoadingStateChange` + `OnLoadEnd` →
  `SetBrowserStateCallback`。快照而不是三个独立 setter，避免「URL 已更新但
  后退按钮还是灰的」这种中间态。
- **`CanGoBack/CanGoForward` 在 `CefBrowser` 上，不在 `CefBrowserHost` 上**
  （host 那边只有 `GoBack/GoForward`）。

### 扩展图标

CEF 156 没有 CEF 层扩展 API（`08-extension-api-gap.md`），拿不到
`chrome.action` 的图标。所以直接读登记目录里的 `manifest.json`，取
`icons` 里最大的一张。**图标本身是静态的**：反映「装了这个扩展」，不反映
`setIcon` 换过的图标。角标是活的：`ExtensionBadgeWatcher` 轮询
`/json/list` 里的 service worker target，连它的 page WS 执行
`chrome.action.getBadgeText` / `getBadgeBackgroundColor`，再画在图标
右上角（见 `extension_badge.h`）。读的是**网页标签页**那一档，不是活动
标签页——扩展自己的 popup 也算标签页，会抢走活动位（2026-11-01 修正，详见
`12-extension-capability.md`）。左键开该扩展的 popup（再点一次收起，
没有 `default_popup` 的走 `chrome.action.onClicked` 语义），右键弹菜单
（名称 / 版本 / 打开扩展文件夹 / 在设置中管理扩展…）。

### 实测（2026-10-30）

- 几何：独立窗口 `Qt683QWindowToolSaveBits` 物理 535×45（428×36 逻辑 @125%），
  位置 (1301,38) = 游戏区左上角；与主窗口同宽的游戏视口对齐，宽度一致。
- 显隐动画（原生探针采样）：显示 `y=-8 → 38`、透明度 `3 → 255`；隐藏
  `y=38 → -8`、透明度 `255 → 0`，末尾 `IsWindowVisible=false`，全程约 220 ms。
- 截图：`harness/out/address_bar_overlay.png`（工具栏本身，535×45）。
- 启动恢复不播动画：`shell_ui.json` 里 `address_bar_visible=false` 启动后工具栏
  不出现，`[app] 地址栏初始状态: 隐藏`。

### 可调项：高度 / 导航按钮 / 地址框宽度 / 地址输入框

四项合成一个 `AddressBarOptions` 结构体，**不是四个独立参数**：它们总是一起
落盘、一起回调，拆开以后每加一项都要改三处签名（回调、`ShellUiState`、
`save/load`）。

| 项 | 取值 | 默认 |
| --- | --- | --- |
| 高度 | 30 / 36 / 44 | 36 |
| 导航按钮 | 显示 / 隐藏 | **隐藏** |
| 地址框宽度 | 自适应 / 320 / 480 / 640 | 自适应 |
| 地址输入框 | 显示 / 隐藏 | 显示 |

- **导航按钮默认隐藏**：这是游戏外壳，前进/后退/刷新在 GBF 里基本用不到，
  四个按钮白占一百多像素。隐藏后地址框因为 `stretch=1` 自然撑过去，不用手动
  补间距。
- 地址框宽度用 `setMaximumWidth` 而**不是** `setFixedWidth`：窗口变窄时地址框
  还能跟着缩，不会把扩展图标和「…」挤出可视区。0 表示自适应
  （恢复 `QWIDGETSIZE_MAX`）。
- **`ElaLineEdit` 构造函数里写死了 `setFixedHeight(35)`**，不跟着工具栏高度改
  就会溢出到游戏区上——固定高度优先级高于布局，父布局照样把它摆在中间，上下
  各被裁掉一截（截图见下）。`SetBarHeight` 里必须一起改它的高度。
- 菜单项全部当场生效，改完把整组选项回抛给调用方落盘。形态项已删除
  （工具栏常驻悬浮）。
- **地址输入框可以单独隐藏**（「…」菜单 →「显示地址输入框」）：这一行只剩
  扩展图标，扩展多的用户可以把工具栏当扩展条用。地址框隐藏后它的
  `stretch=1` 一并失效，尾部一个 0 宽撑杆（`tail_spacer_`）接手把「…」顶到
  右边；扩展图标留在左侧，与显示时的起点一致。地址栏整条仍然可见，
  导航按钮不受影响。
  实测：临时写 `address_bar_address_visible=false` 启动，工具栏只剩「…」
  在右（`harness/out/bar_hidden.png`）。菜单点是真鼠标操作，沙箱没注入；
  持久化路径与其它选项共用同一套 `ShellUiState`。
- 落盘位置仍是 `<profile>/shell_ui.json`（现在 5 个键）。**不写 `settings.json`**
  ——后者是旧版兼容契约。

实测（2026-10-29）：

- `紧凑 30` + 导航显示：四个箭头完整、地址框贴合工具栏，无溢出；
- `标准 36` + 导航隐藏 + 宽度 320：只有地址框 + 「…」，地址框宽 320；
- 日志 `[app] 地址栏初始状态: 显示，高度 36，导航按钮 隐藏，地址框宽度 320`。

## 十八、扩展 UI：popup 与侧边栏（F3/F4，`host/extension_view.{h,cc}`）

CEF 的 `CHROME` runtime 只是**渲染风格**，不是把 Chromium 的浏览器 UI 搬过来。
`chrome.action.openPopup()` 返回 `Could not find an active browser window.`，
`chrome.sidePanel.open()` 返回成功但什么都不建。完整实测矩阵见
`12-extension-capability.md`。

所以 popup 和侧边栏由**外壳自己开第二个 CEF 浏览器**渲染：

- `CreateAuxBrowser(parent_hwnd, bounds, url, on_closed, take_focus)` + 最小
  `AuxClient`。**不复用 `HostClient`**：它的 `OnAfterCreated` 会无条件接管
  `g_browser` / `g_browser_window`、挂 CDP 通道和页面消息桥、重新对齐游戏区几何、
  触发「主框架加载完成」——每一条对辅助浏览器都是错的。`take_focus` 只有 action
  popup 传 true，「点别处收起」靠它（见第三十一节）。
- 辅助浏览器用 `SetAsChild` 挂在 Qt 控件的原生子窗口上，和游戏区同一个机制，
  所以天然盖在游戏画面上，不需要任何合成技巧。
- 顶部留 26px 的 Qt 标题栏（名字 + ×），CEF 只占下面那块。**标题栏不能交给
  CEF**，否则关闭按钮点不到。
- 扩展 id 从 `ExtensionHost::Snapshot()` 的 `extension_id` 取，**不自己实现
  Chrome 那套按路径算 id 的 SHA256**。
- 地址栏图标：左键开 popup（再点一次收起），右键才是「打开扩展文件夹 / 在设置
  中管理扩展…」菜单。manifest 里没有 `action.default_popup` 的扩展仍走菜单。
- 侧栏入口是竖栏的 `Sidebar` 图标，打开「第一个声明了 `side_panel` 的扩展」。
- **侧栏落在主窗体外侧**（`AttachOutside`）：从竖栏那一侧往外长出去，宽 320、
  整高。三条路都不能走，所以只能是独立的 `Qt::Tool` 顶层窗口：
  * 插进布局 → CEF 视口变窄，GBF 会跟着重新裁切；
  * 盖在游戏区上 → 原生子窗口盖不住（Qt 控件会被它吃掉）；
  * 做成主窗口的子控件 → 同样被原生子窗口压住。
- 贴边规则：竖栏在右就贴右边、在左就贴左边。**放不下时先把主窗口往里挪刚好
  够**，而不是翻到另一侧——用户要的是「从竖栏往外长」，长到反方向会莫名其妙。
  只有主窗口已经贴边、挪不动了才翻边。挪窗口会发 `Move` 事件回调回来，用
  `repositioning_` 挡住重入。
- 顶层窗口要单独设标题（「侧边栏」）：否则任务栏和 Alt+Tab 里和主窗口同名
  （都叫 Grancypher），截图工具也分不清该抓哪个。

### 外观（Fluent）
- 底色 `PopupBase`，标题栏 32 高、底色 `BasicBase` + 1px `BasicBorder` 分隔线，
  四边 1px `PopupBorder`。**不做圆角**（外壳整体直角）。
- 标题 12px + `QFont::DemiBold`：Fluent 的标题是 Semibold，差这一档观感就从
  「标签」变成「标题」。文字色跟 `BasicText` 走，深色主题不能还是黑的。
- 关闭按钮 `ElaIconButton` 24×24、图标 12（Fluent `kChromeClose`）、圆角 3。
- `content_` 的兜底底色也用 `PopupBase` 而不是白色，否则深色主题下会闪一下白。
- 标题栏和内容区之间靠**色差分段**，不靠圆角/阴影——CEF 原生子窗口盖住的是
  它自己的矩形，标题栏必须留在 Qt 这边，否则关闭按钮点不到。

实测（2026-10-29，`GRANCYPHER_OPEN_EXT_POPUP=1` / `GRANCYPHER_TOGGLE_SIDE_PANEL=1`，
值给 `2` 时会再点一次验证收起）：

- popup：贴在地址栏下方，宽 `clamp(游戏区宽-24, 260, 380)`、高
  `clamp(游戏区高-12, 200, 560)`。**必须夹进游戏区**——外壳窗口跟着游戏画布
  自动裁切（GBF Small 档只有 ~320 CSS px），写死 360 会顶满整块窗口。
- 侧栏：主窗口在 `x=779`、侧栏在 `x=1216`（= 779+445+…），右侧正好贴到
  屏幕 1536 的边缘；主窗口是被自动左移让出来的位置。
- 内容侧：panel.html 的 `hasSidePanel ✓` / `runtimeId` / 「向 SW 报一次」按钮，
  `panel-ready` 回执 `{"ok":true}`。

多扩展侧栏 tab、`window.close()` 关宿主、点别处收起都已补（2026-10-30 实测）：

- 侧栏 tab：每个声明 `side_panel` 的扩展一个 tab（图标/首字 + 标题 tooltip），
  当前 tab 画 2px 下划线；点 tab 换页面，再点当前图标收起。实测 3 个扩展时
  tab 栏正好 3 个按钮，点第二个后内容换成 sidepanel-b，`侧栏切换 tab` 日志
  与最终 URL 一致。
- `window.close()`：AuxClient 在 `OnLoadEnd` 注入钩子，扩展页调 `window.close()`
  时先 `console.log` 一个哨兵，宿主在 `OnConsoleMessage` 里看到哨兵就
  `CloseBrowser`。日志链：`close-probe panel: calling window.close` →
  `辅助浏览器控制台 ... __grancypher_aux_close__` → `辅助浏览器已关闭` →
  `aux on_closed 回调` → `扩展侧边栏已关闭`。
- 点别处收起 popup：见第三十一节。

**仍未做**：动态图标（`chrome.action.setIcon`）。图标仍取 manifest 里的
静态图，角标不受影响——角标已能实时读取，见本节上方的 `ExtensionBadgeWatcher`。
2026-10-30 实测：测试扩展在 SW 里 `setBadgeText('7')`，地址栏第一个图标
右上角出现红底白字「7」；通过 CDP 改成 `'12'` 后 5 秒内变成「12」；
清空后角标消失。

## 十九、鼠标快捷键（D2，`host/mouse_shortcut.{h,cc}`）

对应旧版 `Interop/MouseShortcutListener.cs` + `MainWindow.MouseShortcuts.cs`。
右键 / 中键 / Mouse4 / Mouse5，支持 Ctrl、Alt、Shift 组合。

### 为什么必须是低级钩子

游戏区是 CEF 的原生子窗口，鼠标事件直接进渲染进程：Qt 的 `mousePressEvent`
收不到；CEF 没有「鼠标按下前」回调（只有键盘的 `OnPreKeyEvent`）；Mouse4/Mouse5
在 Chromium 里默认映射成前进/后退，页面会先吃掉。所以用 `WH_MOUSE_LL` 在系统
输入链上截，和旧版一致。

钩子跑在**独立线程**（低层钩子要求安装者自己泵消息）。回调里只做三件事：
查绑定表、判断指针是否在游戏区、把动作排队回 UI 线程。**回调不能直接碰 Qt**
——`QMetaObject::invokeMethod(..., Qt::QueuedConnection)` 负责过线。

### 只拦游戏区，且只在本窗口前台

- 命中判断用 `WindowFromPoint` + `IsChild(视口, 命中窗口)`，**不用矩形**。
  这样跨 DPI、窗口移动/缩放都不用同步坐标，地址栏、竖栏、悬浮书签栏上的
  点击也不会被误当成游戏手势。
- `GetForegroundWindow() == 主窗口` 才拦。设置对话框是独立顶层窗口，它在前台
  时钩子自动放行，用户才能在里面用右键/侧键录制绑定。

### 按下与抬起必须成对吞

只吞按下的话，页面会收到一个孤立的 `WM_*BUTTONUP`（有时表现为按钮卡住）。
`consumed_` 按鼠标键号记录，抬起时查表再吞一次。双击消息（`WM_*DBLCLK`）
不处理，与旧版一致。

### 录制

`KeyCapture` 增加鼠标捕获：点一下格子进入捕获，然后按右键/中键/侧键即可；
带修饰键的左键可录成 `Ctrl+Mouse1`，纯左键仍然只是「进入捕获」。
老板键的格子 `SetAllowMouse(false)`——`RegisterHotKey` 没有鼠标形态。

### 实测（2026-10-30）

- 编译通过（437 个单元，36s）；core 单测 84 条仍全过。
- Test 配置临时设 `ReloadKey=Mouse4`、`BackKey=Ctrl+Mouse5`，启动日志：
  `[app] 鼠标快捷键绑定: Ctrl+Mouse5, Mouse4`，无「监听启动失败」。
  同一轮还打了命中自检：`鼠标快捷键命中自检: 游戏区 ✓`——视口中心
  `WindowFromPoint` 命中的确实是 CEF 子窗口，钩子的拦截面判断成立。
  测试后已还原 `settings.json`，90 键未变。
- **未验证**：真实按侧键触发刷新。沙箱拦 `SetCursorPos` / `mouse_event`，
  `PostMessage` 又不经过低级钩子；需要人工在真机上按一次 Mouse4。

### 顺带发现的差距（已在第二十节解决）

D2 落地时外壳仍以 `BackKey` 等**标量字段**为真相源，列表里的绑定既看不到
也不生效。D3/D4 已把外壳切到列表模型（一条记录 = 手势 + 动作 + 可选书签），
鼠标钩子的绑定表也改为从列表生成，详见第二十节。

## 二十、快捷键列表（D3/D4，`core/app_settings.*` + 设置页）

对应旧版 `ShortcutBindings` / `BookmarkShortcuts` 模型与
`SettingsWindow.xaml.cs` 的动态绑定行。

### 一条绑定 = 手势 + 动作 + 可选书签

`ShortcutBindingEntry { Id, Gesture, Action, BookmarkId }`。`Action` 是
旧版 `ShortcutActions` 的十个字符串（Back / Forward / Reload / Home /
QuickAccess / IncreaseOpacity / DecreaseOpacity / ToggleTransparency /
BossKey / Bookmark），写进 `settings.json` 时**不能翻译**。

### 两种形态共存：运行时只读迁移 + 落盘前归一

- `EffectiveShortcutBindings()`：列表非空就以列表为准；为空时按旧版
  `SettingsService.Normalize` 的顺序把标量字段（BackKey…BossKey）和
  `BookmarkKey + ShortcutBookmarkId`、`BookmarkShortcuts` 现场迁成列表
  **副本**，不改 settings。老 `settings.json` 不需要先保存也能直接用。
- `MigrateLegacyShortcutBindings()`：点「应用 / 确定」写盘前调用（退出保存也走
  同一条保存路径）。把上面那次迁移写回 `shortcut_bindings`，清空所有旧标量与
  `BookmarkShortcuts`——否则用户把列表删空后，下次启动又会从标量里
  「复活」绑定。空手势的行（新增后没录键）直接丢弃；旧版是保存时弹窗
  拒绝，外壳保存时不打断，只能丢掉未完成项。
- `NormalizeShortcutGesture()` 对齐旧版 `ShortcutService.Normalize`：
  修饰键固定 Ctrl → Alt → Shift（Meta/Win 丢弃，全局热键也不注册 Win 组合
  以外的东西）、鼠标别名统一 Mouse1–Mouse5、`ArrowLeft` → `Left`、单字符
  大写。CEF 的 `GestureFromKeyEvent` 与 Qt 的 `PortableText` 都过这一层，
  两边对不上时不会再有「录进去了但按不到」。

### 分发

`run_shortcut()` 每次按规范化手势遍历列表（设置改完立即生效）：
Back / Forward / Reload / Home / QuickAccess / Bookmark 执行动作；
`Home` 改用 `settings.home_url`（原实现写死 `kHomeUrl`，会忽略用户主页）；
`Bookmark` 按 `BookmarkId` 查 `BookmarkStore`，找不到只记日志；
透明度三项改真实执行：每按一次 10%，夹在 0.35–1.0，落盘
`WindowOpacity` / `LastTransparentOpacity`；切换键在 100% 与上次透明值之间跳
（见第二十五节）。`BossKey` 不吞键，交给全局热键。

窗口内 `QShortcut`、鼠标钩子绑定表都从同一个列表生成：
- 同一手势重复绑定只登记一次——`QShortcut` 重复会进入 ambiguous 状态，
  结果是谁都不触发；`run_shortcut` 按列表顺序第一条生效。
- 老板键支持多条：每条一个 `GlobalHotkey` 实例，注册 id 改为线程内自增
  （原来固定 id，第二条 `RegisterHotKey` 必然失败）。
- 鼠标钩子不再读标量字段，`MouseShortcutListener::SetBindings` 直接收
  列表里的 `MouseN` 手势。

### 设置页

「快捷键」页从固定九行改成动态行：`KeyCapture`（键盘 + 鼠标）+ 动作下拉 +
书签下拉（仅 Bookmark 动作显示）+ 删除；底部「＋ 新增绑定」。动作表与
旧版逐项一致（含透明度、老板键、打开书签）。老板键行仍可录鼠标，
但运行时会拒绝并记日志——`RegisterHotKey` 没有鼠标形态。

### 实测（2026-10-30）

- core 单测 89 条全过（新增 5 条：手势规范化、标量迁移、列表优先、
  迁移幂等/防复活、丢弃空手势）。
- Test 配置临时写入 `BossKey=Ctrl+Alt+H`、`BackKey=Ctrl+Mouse5`、
  `ReloadKey=Mouse4`、`HomeKey=Alt+ArrowLeft`、
  `ForwardKey=shift+control+rightbutton`、一条 `BookmarkShortcuts`：
  启动日志 `老板键已注册: Ctrl+Alt+H`（只注册一次）、
  `鼠标快捷键绑定: Ctrl+Mouse5, Ctrl+Shift+Mouse2, Mouse4`、命中自检 ✓。
- 设置页截图确认六行正确显示（手势、动作、书签 `My Page`、删除按钮）。
- 优雅关闭后 `settings.json`：6 条 `ShortcutBindings`（gesture 已规范化、
  BookmarkId=bm01、Id=binding-1..6），旧标量全空，90 个键的键集合与
  迁移前**完全一致**；随后已还原 Test 配置。
- **未验证**：真实按键/鼠标注入仍受沙箱限制（见第十九节），
  「按下后导航/打开书签」需要真机手测；录入手势与切换动作若违反策略或与其他
  绑定重复，设置页会恢复原控件值并弹「快捷键」警告（代码路径已实现，完整
  图形交互验收仍未逐项完成）。


## 二十一、侧栏图标管理 / 更多溢出（B6/B7，`host/nav_rail.*` + 设置页）

### 旧版语义

`ToolOrder` / `HiddenTools` 是旧版就有的两个字符串列表：前者决定工具段
顺序，后者决定哪些图标不显示。`NavigationOrder` 同理作用于导航段。
旧版 `RebuildToolButtons` 的做法是「认识的 id 保持顺序、缺的补上」，
未知 id（已卸载的扩展、新版没有的功能）直接忽略；`MoreButton` 固定最后、
不参与排序。工具段放不下时，`LayoutToolButtons` 按段高算容量，多出来的
收进 `MoreFlyout`。

### 顺序归一化放进 core

`NormalizeItemOrder(order, known)`：先按 settings 顺序收认识的 id（去重），
再按注册顺序补齐缺的。未知 id 丢弃但不挤掉合法项。侧栏和设置页共用这
一份逻辑，不会出现「设置页显示的顺序和竖栏实际顺序不一样」。

`NormalizeNavigationOrder` 在它之上加一条：旧版没有「前进」按钮，
`NavigationOrder` 默认值里也没有 `navigation:forward`。老配置归一化后
forward 会被补到末尾，放在刷新后面很别扭。所以只在「配置本身没提到
forward」时把它挪到 back 后面；用户一旦在设置页排过序，配置里就有了
forward，不再干预。

### 竖栏

- `AddButton` 增加稳定 `id` 和 `pinned_last`。目录
  `SidebarItemCatalog()` 是 id / 中文名 / 所属段的唯一来源；菜单按钮
  (`menu`) 是 `pinned_last`，固定最后且不能被隐藏——对应旧版 MoreButton。
- `ApplySettings` 重排两段按钮（只调布局顺序，不重建控件，点击信号不丢），
  再按 `HiddenTools` 设置可见性。
- 溢出容量按**权重分到的理想高度**算，不按 `Distribute` 之后的高度：
  后者保证每段不小于内容高度，按钮越多段越高，容量永远够用，溢出会成为
  死代码。容量公式与旧版一致：`(理想高度 - 边距) / (按钮 + 间距)`，并给
  「更多」预留一个位置。溢出项只隐藏、不销毁，窗口变高后自动回来。
- 菜单按钮弹出时重建「更多工具」子菜单；没有溢出项就隐藏整个子菜单。
  点击子菜单项等价于点原按钮（`ClickTool` → `button->click()`）。
  隐藏项**不进**「更多」（按 `docs/01` 的验收口径；旧版代码里
  `HiddenToolActions` 实际会把隐藏项也塞进 More，这里按文档收口）。

### 设置页

「侧栏」页新增「图标管理」：按导航区 / 工具区分组，每行 = 勾选框 +
中文名 + ↑ / ↓。勾掉 = 写进 `HiddenTools`；上下箭头只在本段内交换，
写回 `ToolOrder` / `NavigationOrder` 的完整归一化列表。改完关闭对话框
由现有 `apply_sidebar` 路径重排竖栏，不需要重启。

### 实测（2026-10-30）

- core 单测 91 条全过（新增 2 条：`NormalizeItemOrder` 保留/补齐/去重/丢弃
  未知 id；`NormalizeNavigationOrder` 把 forward 放在 back 后、已有 forward
  时尊重用户顺序）。
- Test 配置临时写 `ToolOrder=["side-panel","address-bar","settings"]`、
  `HiddenTools=["side-panel"]`、旧版 `NavigationOrder`。启动日志：
  `侧栏按钮顺序 导航=navigation:back,navigation:forward,navigation:reload,navigation:home 工具=side-panel,address-bar,settings 隐藏=side-panel`；
  截图 `harness/out/settings_b6_rail.png` 工具段只剩地址栏 / 设置 / 菜单，
  导航段是后退 / 前进 / 刷新 / 主页。
- 设置页截图 `harness/out/settings_b6_icons2.png`、`settings_b6_tools.png`：
  前进在后退之后；「扩展侧边栏」未勾选，地址栏 / 设置勾选，顺序与
  `ToolOrder` 一致。
- 溢出：把 `SidebarSectionWeights.Tools` 临时压到 0.02，日志
  `侧栏工具溢出（容量 1）: side-panel,address-bar,settings`；截图
  `harness/out/settings_b7_overflow.png` 工具段只剩菜单图标。菜单截图
  `harness/out/b7_win_0.png` 显示「更多工具」子菜单项。
- 测试后已还原 Test 配置（90 键、`ToolOrder` / `HiddenTools` /
  `SidebarSectionWeights` 原值）。
- **未验证 / 已知差距**：
  - 「更多工具」子菜单展开后的条目没有截图（无鼠标环境下弹不出二级菜单），
    只验证了子菜单入口可见 + 溢出 id 日志。
  - 旧版支持直接在竖栏上拖动工具 / 导航按钮排序；这条已在第三十节补齐
    （事件过滤器 + 同段排序 + 落盘，锁定与「更多」不参与）。
  - 真实鼠标点勾选框 / 上下箭头未注入，验证用的是「改 settings + 启动」。

## 二十二、备份与还原（E6，`core/app_settings.*` + 设置页「数据」）

### 旧版语义

旧版 `SettingsService.ExportSettingsAsync / ImportSettingsAsync` 备份的是
**用户配置**，不含书签；书签走自己的导入导出。还原时本机专属字段
（配置目录、Cookies 路径）必须保留——把别人机器的绝对路径写进来，程序
起来就找不到配置。

### core

- 备份文件带 `"BackupType": "Grancypher.Settings"`；还原先看这个标记，
  普通 JSON 直接拒绝，不会把随便一个文件当成配置覆盖进来。
- `ExportSettingsBackup` 写出前把 `bookmarks` 清空，并删掉
  `cookies_directory` / `program_data_directory`——这两个是机器绑定项。
- `ImportSettingsBackup(path, current)`：成功时把备份读成 `AppSettings`，
  再把 `current` 的书签、配置目录、Cookies 路径盖回去；未知键沿用
  `SaveSettings` 的原样写回路径，不会因为还原丢掉新版字段。
- 单测 3 条：备份不含书签/机器路径且带标记；还原保留当前书签与路径；
  真实 90 键 settings.json 走一遍「读 → 备份 → 还原」键集合不变。

### 设置页

「数据」页这一节是两组：`用户配置`（备份…/还原…）与 `书签`（备份…/还原…），
主按钮（备份）用强调色。还原用户配置后标 `changed_` + `restart_required_`，
关闭对话框统一落盘；还原书签直接替换 `BookmarkStore` 与
`settings.bookmarks`，刷新书签栏 / 管理器，不重启。

### 实测（2026-10-30）

- `harness/build_and_test.sh` 95 条全过（含上述 3 条 E6）。
- 截图 `harness/out/ui_data_v2.png`、`page_10.png`：两行紧凑排布、
  状态行「还没有执行备份或还原」。
- **未端到端**：文件对话框是真人操作才走通的路径，沙箱里没有注入
  「选择文件 → 写盘 → 再读回」；core 层的往返已由单测覆盖。

## 二十三、界面光影与滚动条（2026-10-30）

用户反馈两条：窗口顶部有大块纯色留白；界面没有光影/渐变，滚动条还是
系统默认样式。

### 顶部留白的根因

`ElaAppBar::setAppBarHeight(30)` 内部已经调用
`window()->setContentsMargins(0, 30, 0, 0)`；设置对话框又在布局上加了
30 的顶部边距，两处叠加成 60px 的空带。现在只保留 10~12 的内容内边距，
标题栏高度统一 30。书签管理器、编辑书签对话框同样修正（它们此前是
`30 + 10` 的写法）。

### 统一表面：`host/ui_surface.h`

- `PaintWindowBackdrop`：窗口底从上到下 3~7% 的明度渐变 + 顶部一层
  白色径向光晕（深色主题换成极淡的青色）。幅度压得很小，正常看只是
  「不发死」。
- `PaintBar` / `PaintCard`：栏用 `BasicBase` 的竖向渐变 + 顶边白色高光；
  卡片用 `ElaSkyboundPaint::surface`（自带内侧高光）+ 半透明描边。
- `AttachCardShadow`：卡片挂 `QGraphicsDropShadowEffect`（blur 20、
  offset 0/3，浅色 alpha 26 / 深色 110），主题切换时重设颜色。
- `ApplyAccentColor`：读设置里的强调色，写入 Primary 三档（正常 /
  lighter(112) / darker(112)），并按旧版 `AppearanceService.Apply` 的比例
  把强调色混进外壳：标题栏 16%、竖栏与卡片（BasicBase）12%、窗口底
  （WindowBase / 中央栈底）4%、悬停/按下 18%（浅色）/ 25%（深色）。
  启动时在读设置之后、建控件之前调用；设置页换色与取消回滚共用同一函数，
  每次都从 install 时的原始色重算，反复切换不会叠加偏色。标题栏底色写死在
  vendor 的 `ElaAppBar` 里，经应用属性 `GrancypherAccentColor` 传入。
- 设置对话框、书签管理器、编辑对话框、地址栏、竖栏都已接这套画法。

### 滚动条

Fusion 默认画箭头 + 方角槽，和薄描边卡片不像同一套。`ui_surface.h` 里的
`ScrollBarStyle()` 用 QSS 统一成 12px 槽 / 6px 圆角滑块 / 无箭头 / 槽透明，
悬停加深、按下换强调色；`qt_main.cc` 在 `ElaSkybound::install` 之后设成
全局样式表，并接 `themeModeChanged` 重建（颜色随主题走）。

### 顺手修掉的

- **明暗模式重启丢失**：`ColorMode` 一直只在下拉里当场切，启动仍是 Dawn。
  现在读完 `settings.json` 后按 `ColorMode`（含 System 读
  `styleHints()->colorScheme()`）应用一次，赶在建控件之前。
- 强调色预设原来用 `ElaPushButton` + QSS 背景，Skybound 自绘忽略 QSS，
  显示成空圆圈；改成自绘的 `AccentSwatch`（圆点 + 选中环）。
- 「侧栏」页高度比例说明的悬空句号、「网络」页代理示例的折行。

### 验证

- `build_qt.sh` 通过；设置十一页逐页截图（`page_1.png`…`page_11.png`），
  浅色 / 深色各见 `ui_scroll_v1.png`、`ui_dark_v1.png`。
- 深色是把 Test 配置临时改成 `"ColorMode": "Dark"` 启动验证的，之后已
  还原（90 键、`ColorMode=Light`）。
- **未验证**：滚动条悬停/按下态没有截图（无鼠标注入）；深色主题下各
  弹窗、菜单只抽查了设置页；PrintWindow 抓不到 DWM 合成的标题栏，
  截图顶部那条深色是抓图伪影，真机是浅色渐变。

## 二十四、设置窗口：闪窗与构建耗时（2026-10-30）

### 现象

点齿轮后先闪出几个 268×91 的小窗口，过零点几秒设置窗口才出现。

### 根因一：`ElaLineEdit` 无父构造（闪窗）

`ElaLineEdit` 构造函数**末尾有一句 `QWidget::setVisible(true)`**。无父构造时
它就是一个独立顶层窗口，会先按默认尺寸（200×35）在屏幕上显示，等
`AddRow` 把它塞进布局、reparent 到对话框上，才从屏幕上消失。

「常规」页有三处 `AddText`（主页地址等），所以正好闪三次。Win32 层看到的是
合成后的无主弹出窗口，看不出是谁；`GRANCYPHER_LOG_TOPLEVELS=1` 在 Qt 层
抓 `QEvent::Show` 才定位到 `ElaLineEdit [ElaLineEdit] parent=null 448,390 200x35`。

修法：`new ElaLineEdit(this)`。`ElaToggleSwitch` / `ElaSpinBox` 也一并加上父控件，
消除同类隐患。`ElaComboBox` 之前那次 `new ElaComboBox(this)` 的修改保留——
不是闪窗的原因，但让内部 popup 容器从属在对话框下更合理。

### 根因二：11 页一次性构建（慢）

构造 `SettingsDialog` 时把所有 11 页的内容全部建完：11 个滚动页、几十张
卡片、全部开关/下拉/滑块，还有扩展与用户脚本页要读磁盘。实测构造耗时
约 **0.6 s**，这段时间窗口根本没出现。

改成**按需构建**：构造时只建导航项和空白滚动区，`currentRowChanged` 时
`EnsurePageBuilt(row)` 才真正塞控件。`ShowPage(title)` 显式调一次
`EnsurePageBuilt`（`setCurrentRow` 值没变时不发信号）。第一页在构造末尾
显式构建，保证打开就有内容。

### 验证

- `GRANCYPHER_LOG_TOPLEVELS=1`：设置窗口出现前不再有 `ElaLineEdit` 顶层
  显示/隐藏记录，只剩 `顶层显示: grancypher::SettingsDialog`。
- 构造耗时日志：**15–17 ms**（改前约 0.6 s）。
- 截图：`harness/out/settings_general.png`（默认页）、
  `harness/out/settings_sidebar.png`（`GRANCYPHER_SETTINGS_PAGE=侧栏`
  走 `ShowPage` 按需构建），页面内容完整、导航选中态正确。
- **未验证**：没有逐页点击验证 11 页全部按需构建（只验证了常规、侧栏两页，
  其余页走同一条 `EnsurePageBuilt` 路径）。

## 二十五、窗口透明度（A5，`host/window_opacity.h`，2026-10-30）

### 做法

`QWidget::setWindowOpacity()` 在 Windows 上就是给顶层窗口加 `WS_EX_LAYERED`
再调 `SetLayeredWindowAttributes(hwnd, 0, round(opacity*255), LWA_ALPHA)`。
旧版 `Interop/WindowInterop.cs` 的 `SetOpacity` 是手写的同一组 API
（`MainWindow.xaml.cs` 启动时、`SetBrowserOpacityAsync` 每次改值时都调它），
所以这里不再自己写 Win32，直接用 Qt 的封装，行为对齐。

第二节那个「分层窗口画不出原生子窗口」说的是 `WA_TranslucentBackground`
（窗口表面本身就是带 alpha 的逐像素位图，创建顺序一变就黑屏）。
`LWA_ALPHA` 不动表面格式，只是在合成时给整窗乘一个常量 alpha，是另一种机制。

### 数值与落盘

- 范围 `0.35 – 1.0`，`NormalizeWindowOpacity` 四舍五入到两位小数
  （`std::round(v*100)/100`）。NaN / 0 当 0.35，避免把窗口调成完全不可见。
- 快捷键：`IncreaseOpacity` = 更不透明（+0.1）、`DecreaseOpacity` = 更透明
  （−0.1）、`ToggleTransparency` = 100% ↔ `LastTransparentOpacity`
  （没记录过就 0.8）。每次落盘 `WindowOpacity`；小于 1.0 时同时记
  `LastTransparentOpacity`。`settings.json` 的键名和旧版一致。
- 设置「外观」页新增「窗口不透明度」滑块（35–100，`AddPercent` 加了最小值
  参数，存量配置低于 35 也会被夹到 35 显示）。拖动即时生效并同步落盘。
- 夹到 1.0 时 Qt 会去掉 `WS_EX_LAYERED`（日志与窗口样式都验证过）。

### 跟主窗口一起变的窗口

`window_opacity.h` 里有一张登记表：`TrackWindowOpacity` 登记过的顶层窗口，
任何一次 `ApplyWindowOpacity` 都会一起刷。登记的有主窗口、书签管理器、
悬浮书签栏、设置对话框。地址栏悬浮窗是个例外——它自己拿 `windowOpacity`
当显隐动画的中间值，所以改成挂钩子只记「基准值」：淡入终点从写死的 1.0
改成基准值，隐藏动画照旧到 0。

### 实测（无显示器会话，看窗口样式而不是像素）

用 `harness/tools/probe_layered.py`（`GetWindowLongPtr(GWL_EXSTYLE)` +
`GetLayeredWindowAttributes`）逐个窗口读真实 alpha：

| 场景 | 结果 |
| --- | --- |
| 启动 60% | 主窗口、悬浮地址栏、设置窗口三扇都是 `layered=True alpha=153` |
| 快捷键 60% → 70% | 主窗口与地址栏都是 `alpha=179`，`settings.json` 写 `0.7/0.7` |
| 打开书签管理器 | 管理器 `alpha=178`（和主窗口的 179 差 1/255，是 0.7 的浮点表示差异） |
| 70% 下隐藏地址栏再显示 | 显示动画落点 `alpha=179`，不是 255；隐藏后窗口不再可见 |
| 切到 100% | 主窗口 `layered=False`，再切回是 `179`（取 `LastTransparentOpacity`） |

排查用的两个开关都留着：`GRANCYPHER_TEST_OPACITY=Ctrl+Alt+9` 在 3 秒后
走一遍真实快捷键分发，`GRANCYPHER_TOGGLE_ADDRESS_BAR=twice` 连点两次
地址栏开关，用来核对显隐动画的落点。

### 验证到哪一步（如实说明）

**没验证到的**：游戏画面在 60% 下是不是真的半透明。这台机器是无显示器
会话：桌面 `BitBlt` 直接失败（返回 0），`PrintWindow` 拿不到 CEF 的 GPU
合成表面（改前就是这样，不是透明度造成的），所以拿不到任何像素证据。
也就是说「`LWA_ALPHA` 会不会把挂着的 DirectComposition 子窗口一起降 alpha」
这一步，本轮**只有窗口样式证据，没有画面证据**。

判断依据是：旧版对挂着 WebView2（同为 Chromium + DirectComposition）
的主窗口用的就是这一组 API，并作为功能发布过；Qt 的 `setWindowOpacity`
在同类窗口上也走这条路。有待在真实桌面会话里看一眼确认（本节开头写的
行为假设若在这台机器上不成立，现象会是「外壳变淡、游戏区不动」）。

### 顺手修的构建坑

`build_qt.sh` 原来只把「vendor 里最新的 Ela 头」当前置依赖，项目自己的头
文件改了不触发重编。给 `AddressBar` 加一个成员后只有 `address_bar.cc` 按新
布局编译、`qt_main.cc` 还按旧 `sizeof` 分配，启动即 `0xC0000374`
（堆损坏）——排查花了不少时间。现在 `grancypher/**/*.h` 全部作为 host 目标
的前置依赖写进 Makefile，头文件一改相关单元整体重编。

## 二十六、清除浏览器数据（E8）与缓存面板（`host/browser_data.*` + `core/cache_info.*`，2026-10-30）

### 旧版语义与 CEF 的缺口

旧版「数据」页是一整块：缓存统计面板（磁盘占用、条目数）、`更新缓存` /
`体检缓存` / `仅清除缓存`，再往下一组 `清除全部浏览器数据`（红字警告
「不可撤销」）/ `仅清除 Cookies`，确认用 `ContentDialog`，结果写
`ClearDataStatus`。真正干活的是 WebView2 的 `ClearBrowsingDataAsync()`，
一把连缓存、Cookies、站点数据全清。

CEF 156 没有对应接口：公开头里只有
`CefRequestContext::ClearHttpCache()` 和 `CefCookieManager::DeleteCookies()`，
没有清 localStorage / IndexedDB / Service Worker 的 API。继续找也没用，
所以走进程内 CDP（`CdpChannel()`，不占端口）。实测以下 page 级命令可用：

| 命令 | 作用 |
| --- | --- |
| `Network.clearBrowserCache` | 整个 profile 的磁盘 + 内存缓存 |
| `Network.clearBrowserCookies` | 整个 profile 的 Cookies |
| `Storage.clearDataForOrigin{origin, "all"}` | 某一个来源的站点数据 |

`Browser.clearBrowsingData` 在 page 级 session 里回 `-32601`（方法不存在），
不能当退路。

### 实现

- `BrowserDataScope { kCache, kCookies, kAll }`。`kAll` = 缓存 + Cookies +
  `https://game.granbluefantasy.jp` 的站点数据；当前主框架 URL 的来源如果
  不同（比如用户改过启动页），再补一条。
- `RunSteps` 顺序执行，某一步失败记下来但继续——缓存清不掉不该挡住清
  Cookies；全部跑完把失败项用「；」拼进 detail，UI 显示「清除失败：…」。
- 步骤本身是 `std::function`，不用 Qt 信号，回调都在 UI 线程。
- 设置页「数据」页最上面新增「清除浏览器数据」一段：说明文字 + 三行
  （本地缓存 / 登录与站点数据）+ 状态行。三个按钮分别走
  `QMessageBox::question` 确认（默认按钮是「否」），确认后状态行先写
  「正在清除…」，完成后写结果。文案照旧版：全部清除那条写明「不可撤销」
  「游戏账号可能需要重新登录」，并说明站点数据只覆盖当前站点与游戏站点。

### 实测（2026-10-30，Test 配置）

1. 用 CDP 种一个 `clear_probe` Cookie 和一条同名的 localStorage，正常
   退出再启动，页面里读回来是 `true|1`——说明数据确实落盘。
2. 启动时带 `GRANCYPHER_CLEAR_DATA=all`，8 秒后自动走一遍
   `ClearBrowserData(kAll)`，日志写「清除结果 成功」；再读是 `false|`，
   `Network.getCookies` 返回 0 条。
3. 截图 `harness/out/settings_data.png`：三行按钮、「还没有执行清除操作。」
   状态行正常。第一次截图发现 `清除 Cookies` / `清除全部数据` 被压成
   省略号（固定最小宽度 84 不够中文字宽），改成
   `max(84, fontMetrics().horizontalAdvance(text) + 36)` 后重截。

### 缓存面板

旧版的统计行有一部分来自 WebView2 的运行期指标（本次运行命中、累计命中），
CEF 没有等价数据源，硬凑只会编数字。这里只报文件系统能证明的东西：

- `core/cache_info.*` 从缓存目录出发，优先扫 `<缓存目录>/Default`（
  `--disk-cache-dir` 的落点），不存在时退回 `<缓存目录>`；只累加 `Cache` /
  `Code Cache` /
  `GPUCache` / `DawnCache` / `GrShaderCache` / `ShaderCache` / `Service Worker`
  这几个缓存子目录，**不把 Cookies、Local Storage、History 算进「缓存」**。
- 统计在后台线程跑（缓存目录可能上万文件），结果经 `QMetaObject::invokeMethod`
  回 UI 线程；对话框先关掉时用 `QPointer` 挡住已销毁的对象。进入页面自动统计
  一次，清除缓存成功后也会自动刷新。
- 界面：一行「缓存目录 + 文件数 / 占用 / 所在磁盘剩余 + 分类」，按钮
  `刷新统计` / `打开缓存目录` / `体检缓存` / `更新缓存 / 强制刷新`。
- `体检缓存` 重新扫一遍并说明结果：目录不存在、空目录、可读 + 文件数/容量；
  没有 `GPUCache` 时提示「通常是没启用 GPU 加速，不算错误」。
- `更新缓存 / 强制刷新` 调 `CefBrowser::ReloadIgnoreCache()`，只让当前游戏
  窗口绕过缓存重载，不动 Cookies。
- 长路径在窄卡片里会在分隔符处换行（零宽空格），否则 `Default` 会被拆成
  `Defaul` / `t`。

实测：Test 配置显示 `85 个文件，占用 9.1 MB`，与独立脚本遍历同样四个缓存
子目录的结果（85 个文件 / 9.0988 MB）一致；截图
`harness/out/settings_data_cache.png`。单测 4 条覆盖「只算缓存子目录、
Default 缺失时退回 profile、空目录、空参数」，core 合计 99 条全过。

**没做的**：运行期/累计命中统计（无数据源）、`管理缓存版本…`（旧版的
按游戏版本缓存管理，重写版没有版本化缓存，不适用）。

### 验证边界

- **站点数据按来源清，不是全部来源。** 旧版 `ClearBrowsingDataAsync()`
  清所有来源；这里只清游戏站点和当前页面。界面文案没有冒充「全部站点」。
  要真正做到全来源，需要遍历 `Storage.getUsageAndQuota` 之类的来源列表，
  或者用 browser 级 `Storage` 域，本轮没做。

- 文件对话框那种「用户点确认」路径没法在沙箱里点，但命令级行为已由
  上面的种数据 → 清除 → 复查走通。

`GRANCYPHER_CLEAR_DATA=cache|cookies|all` 这个排查开关保留，8 秒延迟是为了
等页面加载完、站点数据写下去之后再清。

## 二十七、材质（J3）：为什么新版不启用系统 Mica / 亚克力（2026-10-30）

**结论：不启用，并在设置界面里明说，不伪造效果。** 四项（纯色 / Mica /
亚克力 / Mica Alt）与「材质强度」「未激活时保持材质」仍然读写、仍然按旧版
`settings.json` 的键回写，但外壳不拿它们改画法。

### 旧版怎么做的（一手证据）

`Services/AppearanceService.cs`：

- `SurfaceMode` 为 Mica / MicaAlt / Acrylic 时，用 Windows App SDK 的
  `MicaController` / `DesktopAcrylicController` 给窗口挂系统背景；
  `MaterialStrength` 按 `255 - (255 - materialAlpha) * strength` 缩放
  三档表面 alpha（Mica：app 0 / chrome 40 / card 165；亚克力：18 / 75 / 145），
  亚克力还调 `TintOpacity = 0.72*(1-strength)`、`LuminosityOpacity = 0.55*(1-strength)`。
- 也就是说：**系统材质在窗口背后，XAML 把表面画成半透明让它透出来**。
  设置窗口的预览（`UpdateMaterialPreview`）用的是同一套 alpha。

### 新版为什么做不到

1. 游戏区是 **CEF 原生子窗口**（`CefWindowInfo::SetAsChild`）。
2. Windows 的**分层窗口不绘制它的原生子窗口**。Qt 实现半透明顶层窗口正是
   用 `WA_TranslucentBackground`（逐像素分层）。这一点本项目已经实测过：
   ElaSkybound 默认外观带透明背景时，日志与 CDP 截图都正常（status=200），
   但屏幕上游戏区永远是空的；去掉透明背景后才正常。证据在
   `qt_main.cc` 文件头第 3 条与 vendor 里 `ElaWindow.cpp` 的
   "Grancypher:" 注释。
3. 系统 Mica 只能从窗口的**透明像素**里透出来（DWM 在窗口背后铺材质）。
   Qt Widgets 的窗口表面是 GDI 位图，没有可用的逐像素 alpha；
   只要窗口保持不透明，`DwmSetWindowAttribute(DWMWA_SYSTEMBACKDROP_TYPE)`
   设下去也没有任何可见结果——**设了不生效比不设更容易误导**，所以不调。

### 设置界面怎么处理

「材质」「材质强度」「未激活时保持材质」三行的说明文字改成直说「当前外壳
不应用」，选项仍可改（值会保存、回写），避免出现「能选、看起来生效、其实
没变」的假象。

### 如果以后要真做

三条路，代价都清楚：

- **CEF 改 OSR（离屏渲染）**：外壳自己合成游戏画面，窗口可以半透明。
  但 chrome runtime 不支持 windowless（`SetAsWindowless` 会强制切回
  ALLOY），且输入法、焦点、性能都要重做——等于换掉内核嵌入方式。
- **游戏区改成独立的顶层窗口**（由主窗口 owns），主窗口半透明挂材质。
  需要自己同步移动/缩放/z 序/最小化，地址栏、popup 的层级又要重排。
- **Qt 侧换成 DirectComposition 表面**：Qt Widgets 没有公开入口，
  要换渲染栈。

在这三条之外，任何「用壁纸模糊假装 Mica」的做法都只是近似，不算实现。

## 二十八、游戏窗口静音（A14，`cef_host.cc` + 设置「常规」页，2026-10-30）

旧版 `BrowserAudioService` 给每个 `BrowserPane` 的 WebView2 登记静音状态：
`MuteGameWindows` 打开时把 `CoreWebView2.IsMuted` 置 true，关闭时恢复登记前
的值。只登记游戏窗口，不碰其它视图。

新版对应 `CefBrowserHost::SetAudioMuted(bool)`：

- `SetGameAudioMuted()` 立即作用于主 browser，并用 `IsAudioMuted()` 读回实际
  状态写日志——不让「调了 API」冒充「静音了」。
- browser 还没建时先记期望值，`OnAfterCreated` 里补应用（browser 重建、
  换 process 之后也走这条，避免状态丢回默认）。
- 只作用于主 browser；扩展 popup / 侧栏是工具界面，不跟着静音（旧版也只
  登记 BrowserPane）。
- 设置「常规 → 交互」的开关改完当场生效；对话框关闭时的统一应用再补一次，
  覆盖「设置备份还原」这种没经过开关回调的路径。

实测：Test 配置临时 `MuteGameWindows=true` 启动，日志
`游戏窗口静音已记录：开（browser 还没建…）` → `游戏窗口静音已应用：开
（IsAudioMuted=1）`；之后已还原为 false、90 键不变。**未验证**的是耳朵里的
声音（无显示器/音频会话的沙箱），但 `IsAudioMuted()` 是内核自己的状态，
不是外壳记的变量。

## 二十九、四语言界面（J5，`core/localization.*` + `host/ui_localization.*`，2026-10-30）

旧版把文案表放在 `LocalizationCatalog.cs`（731 行，730 个唯一键，键是简体
中文，值依次是繁中 / 英文 / 日文），运行时按当前语言查表。新版沿用同一份
契约，并补上重写后新增的文案。

### 词典

- `localization_catalog.inc`：从旧版 731 行原样生成，保持键值和旧版一致。
- `localization_extra.inc`：337 条补充词条，覆盖旧版没有的设置页、主菜单、
  地址栏、书签管理器、配置管理对话框、快捷键动作名与动态状态行。
  生成器是 `harness/out/generate_extra_localization.py`，输入
  `extra_settings.py` / `extra_chrome.py`；生成时校验四条文案都非空、译文
  里不许出现 `%n`，并跳过与旧版重复的键（旧版优先）。
- 两条词典都只在 `localization.cc` 里 include 一次，`Index()` 做精确匹配，
  `Patterns()` 处理模板。

### 模板与 `%n`

旧版模板用 `{0}`；新版 Qt 的 `QString::arg()` 用 `%1`。`Localize` 现在两种
都认：

- 模板编译时 `%1..%9` 和 `{n}` 都变成捕获组，模板里其余正则元字符转义；
- 译文统一用 `{n}` 取回捕获值，所以「已填值的整句」和「未填值的模板」两
  种输入都能翻；
- 普通句子里的 `%`（例如「35% – 100%」）不跟数字，不会被当成占位符。

### 运行时应用

`host/ui_localization.cc` 在 `qApp` 上装一个事件过滤器：

- 顶层窗口 / `QMenu` 的 Show：整棵树翻译（菜单是独立弹窗，必须单独处理）。
- `QLabel` / `QAbstractButton` / `QGroupBox` 的 Show：单独补翻。设置页是懒
  构建的隐藏页，异步结果可能在页面第一次显示之前就写进控件。
- 同类控件的 UpdateRequest：状态行在 Show 之后被改写时再翻一次。
- 同类控件的 Paint：自定义绘制的 `ElaText` 改完文字既不重发 UpdateRequest
  也不重新 Show，画完这一帧后排一次 `singleShot(0)` 再翻；同一段文字只试
  一次，避免重绘循环。缓存面板「缓存目录：… / … 个文件… / 分类：…」就是
  靠这条才翻到的。
- 控件原文存在动态属性 `_grancypher_i18n_text` 等里；当前值既不是原文也不
  是任一语言译文时，把当前值当作新原文（和旧版 `Value()` 的判断一致）。
- 列表只翻显式标了 `_grancypher_i18n_static` 的固定条目；书签、配置、脚本
  列表是用户数据，不动。

### 布局

英文文案普遍比中文长。设置页按钮宽度原本按中文量出来，翻译后会被省略号
截断（「+ Add binding」→「+ Add bindin」）。现在这类按钮标
`_grancypher_i18n_autosize`，本地化层每次改完文字按当前字体重算最小宽度。
缓存面板四个按钮从一行改成两行两列——英文一行放不下，会把整页撑出横向
滚动条；两行两列在中英两种语言下都完整显示。

### Qt 标准对话框

`QMessageBox` / `QFileDialog` 的按钮文字由 Qt 自己提供，不经过上面的词典。
`InstallQtStandardTranslator` 按当前语言加载 `qtbase_zh_CN` / `qtbase_zh_TW` /
`qtbase_ja`（英文不加载），查找顺序是程序目录 `translations/`、再退回
`QLibraryInfo::TranslationsPath`；切语言时先卸旧再装新。构建脚本把三个 `.qm`
复制进 `out/.../translations/`。没这一步时中文界面里的确认框仍是
`Yes(Y) / No(N)`；补上后实测删除确认框为「是(Y) / 否(N)」。

### 验证

- `bash harness/build_and_test.sh`：124 个 core 单测全过，其中
  `LocalizationTest` 覆盖命中、原文回退、`{n}` / `%n` 取值、多行缓存模板、
  `35%` 这种字面百分号、语言显示名。
- `GRANCYPHER_DUMP_UI_TEXTS=1` + `GRANCYPHER_SETTINGS_PAGE=数据` 构建全部
  设置页并打出 262 条控件文字；切到英文后只剩「简体中文 / 繁體中文 /
  日本語」三个语言自称，这是有意的（语言选择项用母语显示）。
- 2026-10-31 补齐缓存页 / 预取 / 环境报告 / 双视图 / 书签镜像提示等
  37 条遗漏词条（含 `缓存位置：%1` 四种动态形态），`extra` 增至 337 条。
  新增 `python harness/tools/probe_language_ui.py`：四种语言各启动一次，
  自动打开设置「数据」页、读取控件文字，断言 11 个导航项、底部按钮与代表
  文案，并**硬性要求英文界面除三个语言自称外不再出现汉字**。实测简中
  262 条 / 繁中 260 条 / 英文 261 条 / 日文 260 条，英文汉字控件从 32 条
  降到 3 条（仅语言自称），四语言全部通过。
- 截图核对：通用、数据、快捷键三页英文布局无截断；数据页缓存四按钮两行
  排布、备份 / 还原按钮完整。书签页也截过，未见截断。
- 日文实测：数据页全页日文，缓存三行模板正确取值；设置左栏「ユーザー
  スクリプト」原本被 124px 的固定宽度截成「ユーザースクリプ」，把
  `kNavWidth` 调到 172 后完整显示，英文页也没有因此溢出。

### 边界（如实记录）

- 301 条补充译文是这次手写的，繁中 / 日文的用词未经母语者审校；旧版
  730 条沿用原表。
- 主菜单、地址栏、书签右键菜单走的是同一套 Show 翻译路径，但没有逐项截图
  验证；设置页（含异步状态行）是实际跑出来看的。
- 用户数据（书签标题、配置名、脚本名、路径）不翻译；路径里的零宽空格是
  内核日志原有的可见性标记，翻译时原样保留。

## 三十、竖栏直接拖动排序（B7 补齐，`host/nav_rail.*`）

### 旧版语义

旧版 `MainWindow.Tools.cs` 的 `ConfigureToolDrag` 给工具 / 导航按钮同时设
`CanDrag = AllowDrop = !SidebarLayoutLocked`：拖起时带 `Grancypher.ToolId`
/ `Grancypher.NavigationId` 格式，落到同一段的另一个按钮上时把源 id 从
`ToolOrder`（或 `NavigationOrder`）里摘出来，插到目标前/后，存盘后重建。
插入位置由 `SidebarLayoutPolicy.InsertAfter(isFirst, y, height)` 决定：
**只有目标是该段第一个可见按钮时才按上下半区分前后，其余目标一律插到
它后面**。锁定布局时不响应，`More` 按钮没有拖拽。

### 外壳实现

- `NavRail` 在 `AddButton` 时给每个按钮装自己当事件过滤器。按下只记录
  候选，移动超过 `QApplication::startDragDistance()` 才进入拖动，普通点击
  完全不受影响。
- 拖动中按全局坐标找同段可见按钮（`ButtonAtGlobal`），在 `paintEvent` 里
  给目标按钮的上/下沿画 2px 插入线；拖动结束时吞掉松开事件并 `setDown(false)`，
  既复位按压态又不触发 `clicked`——拖「设置」图标不会顺带打开设置页。
- 插入规则逐字对齐旧版：目标不是第一个可见按钮时固定插到后面；是第一个
  时按上下半区。`MoveItem` 在段内重排并立即 `ApplyButtonOrder` +
  `Relayout`（溢出项随新顺序重算），日志打 `侧栏拖动排序 …`。
- 落盘回调给的是「source 挪到 target 前/后」，不是最终列表：qt_main 在
  **settings.json 的原始列表**上做同样的移动。这样旧版才认识的
  `accounts` / `split` / `fit` / `top` / `new-window` 等 id 不会被新版拖动
  顺手删掉；settings 里从没写过顺序时，用竖栏当前的完整顺序做底。
- 锁定（`SidebarLayoutLocked`）时事件过滤器直接放行，按钮连拖动候选都不记。

### 实测（2026-10-30）

用 `GRANCYPHER_SIDEBAR_DRAG_TEST=source>target`（或 `source<target`）在布局
完成后向源按钮投一遍「按下 → 移动 → 松开」，走的是与真实鼠标完全相同
的事件过滤器路径。LangTest 配置（测试后还原）：

- 工具：`ToolOrder` 含未知 id
  `["accounts","address-bar","split","top","settings","side-panel"]`，
  拖 `address-bar` 到 `settings` 后：
  `ToolOrder = ["accounts","split","top","settings","address-bar","side-panel"]`
  ——未知 id 原样保留，只移动了地址栏。
- 导航：`["navigation:quick-access","navigation:back","navigation:reload",
  "navigation:home"]`，把 `home` 拖到第一个按钮 `back` 的上半区后：
  `["navigation:quick-access","navigation:home","navigation:back",
  "navigation:reload"]`，`quick-access`（测这条时新版还没注册它，后来补了速达按钮）保留。
- 非首目标：`address-bar<side-panel`（目标第三个）按旧版规则仍插到
  side-panel 后面 → `["settings","side-panel","address-bar"]`，与 XAML
  行为一致。
- 锁定：`SidebarLayoutLocked=true` 时同样投事件，日志没有
  `侧栏拖动排序`，`ToolOrder` 原封不动。
- 拖动「设置」到别的按钮上后日志只有排序、没有打开设置窗口，`clicked`
  确实被挡掉了。
- 构建：`build_qt.sh` 通过；core 未改，124 条单测仍有效。

### 边界

- 插入线只在代码里画过，没有截到「拖到一半」的图——自检是瞬时完成按下 →
  移动 → 松开，中间帧没停住。
- 真实鼠标未做物理拖动（这台机器上 Qt 收不到 PostMessage 注入的鼠标消息），
  验证走的是 `QApplication::sendEvent`；命中与排序逻辑是同一条路径，但
  「真实光标 + 系统拖拽阈值」这一层没有肉眼确认。

## 三十一、扩展 popup「点别处收起」（F4 补齐，`cef_host.*` + `qt_main.cc` + `address_bar.*`，2026-10-30）

旧版 popup 是**独立顶层窗口**：`BrowserPopupService` 里 `extensionPopup` 分支监听
`WindowActivated`，`WindowActivationState.Deactivated` 就 `Close()`。点主窗口、
点别的程序都会走到。新版 popup 是主窗口里的子控件（第三十节十八），不会「失去
激活」，所以要补三个等价触发点：

| 触发 | 实现 | 覆盖场景 |
| --- | --- | --- |
| 左键按在 popup 外 | `PopupDismissWatcher`（`qApp` 事件过滤器） | 地址栏、竖栏、书签栏、标题栏 |
| 主浏览器拿到焦点 | `CefFocusHandler::OnGotFocus` → `SetGameFocusCallback` | 游戏区（CEF 原生子窗口，Qt 收不到事件） |
| 主窗口 WindowDeactivate | `PopupDismissWatcher` | 点到别的程序 / 任务栏 |

- **popup 要主动抢焦点**：`CreateAuxBrowser(..., take_focus=true)` 在
  `OnAfterCreated` 里 `SetFocus(true)`。焦点留在主浏览器时，点游戏区不产生焦点
  变化，`OnGotFocus` 就不会来。侧边栏不传（常驻面板不该打断游戏输入）。
- **扩展图标要放过**：左键点图标是「再点一次收起」，有自己的 `clicked` 处理。
  过滤器先关掉的话，紧接着 `clicked` 会把同一个 popup 重新打开，等于关不上。
  `AddressBar::IsExtensionIconWidget()` 沿父链认出图标行，Qt 点击路径跳过它。
- 只认左键：右键图标要弹扩展菜单，那一次点击不该提前收掉 popup。
- 顺带修了一个竞态：`AuxClient` 的 `OnBeforeClose` 是异步的，旧浏览器的回调
  可能在新 popup 已经打开之后才到，原代码无条件 `browser_ = 0; hide()`，会把
  新 popup 一起隐藏。`ExtensionView` 现在带 `generation_`（只认当前这一代）和
  `alive_` 共享标志（控件已析构就不再碰 `this`）。

### 实测（2026-10-30）

测试配置 `PopupTest`（LangTest 的副本，只把 `ExtensionFolders` 指向
`harness/probe_extension`，测完删除并恢复 `startup-profile.json`）。开关：
`GRANCYPHER_OPEN_EXT_POPUP=1 GRANCYPHER_EXT_POPUP_DISMISS_TEST=1
GRANCYPHER_LOG_FOCUS=1 GRANCYPHER_LOG_POPUP=1`。

- popup 落点 `909,30 380x560`（屏幕坐标），内容正常加载。
- 向地址栏合成一次左键按下 → `popup 收起触发：点击 QWidget []` →
  `扩展 popup 已关闭（点击外部）`，状态 `关`。
- 重新打开后旧 `slot=1` 的关闭回调到达 → `aux on_closed 回调（旧浏览器，忽略）`，
  新 popup 保持 `开`——竞态修复生效。
- 主窗口失活（测试机没有前台桌面，切换焦点时会自然触发）→
  `popup 收起触发：主窗口失活`，随后关闭。
- `OnGotFocus` 本身有效：启动时日志有 `主浏览器获得焦点`。
- 构建 `build_qt.sh` 通过；core 未改，124 条单测全过。

### 边界

- 这台测试机是**非交互桌面**（`GetForegroundWindow()` / `GetFocus()` 都是 0），
  `SetCursorPos + mouse_event` 不会产生真实输入，CEF 的 `SetFocus(true)` 也不会
  触发 `OnGotFocus`。所以「真实点游戏区 → 收起」这一整条链路**没有在本机目视
  验证**：机制两端（焦点回调存在、过滤器行为）都验过，中间那一步
  「popup 建好确实拿走焦点、真实点击把焦点还给主浏览器」依赖交互桌面，留待
  有显示会话的环境复核。
- 右键点 popup 外不会收起（过滤器只处理左键）；点进游戏区时会经焦点路径收起。

## 三十二、双视图（A12，`host/cef_host.*` + `qt_main.cc` + `nav_rail.cc`，2026-10-30）

旧版 `MainWindow.xaml.cs` 的分屏不是把同一页面切两半：`SetSplitView` 切换
`PrimaryColumn/SecondaryColumn` 两栏，每栏一个独立的 `WebView2`，各自导航、
各自登录，共用同一个用户数据目录。新版照这个模型做——两栏是**两个 CEF
browser**，不是一份页面的两个视口。

### 内核层（`cef_host.*`）

- 新增 `CreateSecondaryGameBrowser` / `ResizeSecondaryGameBrowser` /
  `CloseSecondaryGameBrowser`：与主浏览器同一套 `CHROME` runtime +
  `SetAsChild`，同一 `home_url`、同一 `extra_info`（自动裁切、元素拖动、
  用户脚本）。
- 复用 `HostClient`，构造时带 `secondary_` 标记。渲染进程收到的东西完全
  一样，宿主这边按标记分流：状态回调、焦点回调、消息路由各走各的。
- **CDP 只属于主窗格，页面测量两栏都上报**：`DevToolsChannel` 是全局单例；
  每个 browser 各挂一个 `PageBridge`，构造时带窗格编号（0 主 / 1 副），
  尺寸与布局消息都转给 `GameFitController`。旧版自动适配前会重量所有可见
  窗格，新版同样两栏一起测，见下文「双侧自动适配」。
- **副窗格没有滚动条隐藏**：那条走 CDP 注入，见边界。
- **关闭左窗口 = 提升副窗格**：`ClosePrimaryGameBrowserAndPromoteSecondary`
  先关主 browser，在它的 `OnBeforeClose` 里把副 browser 的全局句柄搬成主
  句柄、重新挂 `DevToolsChannel` 和 `PageBridge`，再回调外壳。外壳等
  `SetPrimaryClosedCallback` 到了才删旧 Qt 控件——此时 CEF 窗口已经不是它
  的原生子窗口。
- 退出顺序：`CloseCefBrowser` 先关副窗格，等副窗格的 `OnBeforeClose` 再关
  主窗格，避免 `CefShutdown` 之后还有 bridge 在析构。副窗格异步关闭期间
  `HasSecondaryGameBrowser()` 仍为真，外壳据此拒绝重复打开。
- 静音和用户脚本注入同时作用于两个浏览器；`NavigateTo` 走
  `ActiveGameBrowser()`。

### 外壳层（`qt_main.cc`）

- `PaneSplitter`（QSplitter 子类）：分隔条 8 DIP（旧版 `SplitDivider`
  宽度），`childrenCollapsible(false)`，并在 `resizeEvent` 里把两栏最小宽度
  钳到 `min(120, 总宽/2)`——旧版 `SetSplitWidths` 的
  `Math.Clamp(proposedLeft, minimum, total - minimum)`。回单窗口时清掉下限。
- 竖栏新增 `split` 按钮（Fluent `Split` 图标），左键开/关，右键
  「交换左右窗口 / 关闭左窗口 / 关闭右窗口」。交换用
  `insertWidget(0, widget(1))`，不销毁控件，点击信号不用重接。
- **活动窗格**：最后拿到焦点的那个（`OnGotFocus` / 按键事件更新）。
  地址栏锚点、前进后退、刷新、主页、书签跳转、快捷键都跟随活动窗格；
  两个窗格各留一份 `BrowserState` 快照，只有活动窗格的加载/导航状态会刷新
  地址栏，后台窗格自己刷新不会抢 URL。
- `StartInSplitView`：启动时恢复上次分屏；开分屏写 true，关任一侧写 false
  （与旧版一致）。恢复推迟一拍，保证主 browser 的 `CreateBrowser` 先发。
- 分屏开启时按当前宽度对半（`(总宽 - 8) / 2`），与旧版
  `InitializeSplitWidths` 一致。

### 实测（2026-10-30）

测试配置 `LangTest`，`GRANCYPHER_SPLIT_TEST` 只调用与按钮/菜单相同的函数：

| 模式 | 结果 |
| --- | --- |
| `cycle` | 开 → 交换 → 关右 → 再开 → 关左（提升）。最终 `secondary=无 主browser=2`，日志 `[cdp] 通道已挂载 browser id=2`、`旧主窗格已销毁，副窗格接管` |
| `close-right` | 副浏览器关闭、bridge 卸载、回到单窗口，`主browser=1` |
| `open` + WM_CLOSE | 退出顺序正确：`请求关闭副窗格` → `副游戏浏览器已关闭` → `副窗格已移除` → `[cdp] 通道已卸载` → `CefShutdown` → `已退出`，进程正常结束 |
| `minwidth` | 左栏拖到 10 DIP，实际停在 `120 / 812`（总宽 940、分隔条 8），钳制生效 |

另用 Win32 枚举确认过：分屏时窗口里有两个 `Chrome_WidgetWin_1` 子窗口，
并排等宽（781 宽窗口下各 361×785，间隔 8）。构建 `build_qt.sh` 通过；
core 未改，124 条单测全过。

### 边界

- 测试机是**非交互桌面**，分隔条的真实鼠标拖动没做目视验证；钳制逻辑用
  `setSizes` 走同一条 QSplitter 约束路径验证。
- 副窗格没有 CDP，因此：滚动条隐藏、扩展加载仍只作用于主窗格。旧版两栏
  都是 WebView2，这两项对两栏都生效；这一点新版是功能缺口，不是有意差异。
  游戏区自适应已经两栏都生效（见下节）。
- 分屏时若主窗格被关（左窗格），只有副窗格幸存；反向（关右窗格）是直接
  关闭副浏览器。两侧都关掉后回到普通单窗口。

### 双侧自动适配（2026-10-31）

旧版 `FitWindowToGameContent` / `FitVisibleGamePanesAsync` 的语义：

- 窗口宽度只改一次：每栏校正量 `(内容 - 视口) * 栏宽 / 视口`，全部相加后
  取整，目标钳在 `180..4096` DIP；不是把两栏差值平均分。
- 自动路径有 650ms 防抖，然后在同一宿主尺寸下重量所有可见窗格；200ms 后
  再测一遍，任一栏内容宽度变化超过 1.5 CSS px 就放弃本轮。
- 增长死区 `目标 - 当前 <= 16 * 可见栏数` 只对手动适配以外的场景生效；
  缩窄不需要死区。
- 手动「适配游戏区」先退出最大化/全屏，只测一轮就应用；自动路径保持在
  最大化/全屏下不动窗口。
- 分屏宽度：左栏 = 左栏宽 + 左栏校正，总宽 = 两栏宽 + 总校正，右栏 =
  总宽 - 左栏；QSplitter 的最小宽度钳制继续生效。

实现拆成两层：纯数学在 `host/game_fit_math.h`（9 条单测覆盖求和、死区、
钳制、分屏宽度），`GameFitController` 只负责测量时机、相位（空闲 / 首测 /
稳定窗口 / 复测 / 手动）和改尺寸。两栏的 `PageBridge` 用 0/1 标记上报，
`RequestGameFit` 同时请求两栏；窗口 resize 与 `setSizes` 都推迟到事件循环，
避免初始几何把结果盖回去。

实测 `python harness/tools/probe_dual_pane_fit.py`：本机 HTTPS 假游戏页固定
480 CSS 画布，`--host-resolver-rules` 把 `game.granbluefantasy.jp` 指到
127.0.0.1。两栏都报 `内容 481 / 视口 428`，窗口 900→1006（+106 = 两栏各
+53），分隔条 481/481；150% DPI 下两个 CEF 子窗口实测 722/722。

顺带修了一个启动即分屏的时序问题：主视口在内核窗口创建前就缩到半宽时，
`ResizeCefBrowser` 不再因句柄为空而丢掉尺寸，`OnAfterCreated` 用缓存对齐，
否则主栏渲染视口会一直停在整窗宽度。

### 分隔条拖动回归（2026-10-31）

`probe_splitter_drag.py` 用 `QSplitter` 的 8 DIP 手柄做一次真实拖动：启动
假游戏页的双视图，取两个 CEF 子窗口之间的手柄中心，向宿主窗口投递
`WM_LBUTTONDOWN` / `WM_MOUSEMOVE` / `WM_LBUTTONUP`，向左拖 120 DIP。
150% DPI 下实测左栏 722→543、右栏 722→900 物理像素（正好 180 px），
总宽不变；等待自动适配的 650ms + 200ms 防抖窗口后也没有回弹。

这里不用 `mouse_event`/`SendInput`：本机前台锁会拒绝后台进程
`SetForegroundWindow`，而且桌面上可能有其他顶层窗口（例如用户的浏览器）
盖住测试窗口，物理注入会点进别人的窗口。投递窗口消息走的是同一条 Qt
事件链，安全且可重复。

## 三十三、启动检查更新（K1，`core/update_check.*` + `host/update_service.*`，2026-10-30）

旧版 `Services/UpdateService.cs` + `MainWindow.Updates.cs`：启动时请求
`api.github.com/repos/rawlkian/grancypher-release/releases/latest`，比版本，
有新版本弹 ContentDialog。新版把这件事拆成两层：

- `core/update_check.*`：纯逻辑，不碰网络。照搬旧版 `ParseRelease` 的每条规则：

  | 规则 | 行为 |
  | --- | --- |
  | `draft` / `prerelease` | 不提示（不是错误） |
  | `tag_name` 去掉前导 `v` 后必须是 1–4 段数字 | 否则报「版本号必须采用 v1.2.3 格式」 |
  | 版本比较前补零（`0.5` ≡ `0.5.0.0`） | 不大于当前版本就不提示 |
  | 资产名 `Grancypher-{tag}-Portable-win-{arch}.zip`（安装版找 `Setup-...exe`） | 大小写不敏感 |
  | 下载地址必须 `https://github.com/{repo}/releases/download/...` | 其它 host / 仓库 / scheme 一律不选 |
  | `digest` 必须 `sha256:` + 64 位十六进制 | 缺 digest 不选 |
  | 包大小 `0 < size ≤ 2 GiB` | 越界不选 |

  没有匹配资产时仍然算「有更新」，只是不提供下载（旧版此时按钮变成「查看发布说明」）。
- `host/update_service.*`：QtNetwork 发 GET（30 秒超时，三件 GitHub 头），
  解析交给 core。按编译目标选 `x64` / `arm64`；程序目录有 `unins000.exe`
  视为安装版。`GRANCYPHER_UPDATE_API` 可覆盖端点，本机无外网时用于测试。
- 版本号取 `kAppVersion = "0.5.6"`：重写对齐旧版 v0.5.6 的功能面，
  旧版以后发新版时这里就会提示。**没有沿用旧程序的程序集版本**——新程序
  没有那个资源。

### 外壳接法

系统菜单新增两项：`检查更新`（点一下查；查到新版本后文字变成
`下载并更新 0.5.7`，再点进入 K2 下载流程）和 `跳过此版本`（默认隐藏）。
另有 `查看发布说明`（默认隐藏，有新版本时出现）。没有匹配资产的 Release
只保留「查看新版本」入口，点开 Release 页面。
「跳过」把版本写进 settings 的 `SkippedStartupUpdateVersion` 并立即落盘；
同一版本以后不再提示，更高版本照常提示——与旧版跳过语义一致。

设置项 `CheckForUpdatesOnStartup` 为真时，启动 3 秒后自动查一次；发现
未被跳过的版本时弹一次非模态提示（主按钮同菜单：下载并更新 / 查看新版本，
旁边是「稍后」），不拦首屏，关掉后菜单入口仍在。手动检查仍用原来的模态
对话框。临时配置目录（探针）默认不弹，`GRANCYPHER_SHOW_UPDATE_PROMPT=1`
可强制显示。

### 实测（2026-10-30）

- 用本地 HTTP 服务喂一份 `v0.5.7` 的 Release JSON（含 Portable 资产、
  12 MB 大小、合法 digest）：日志 `开始检查更新` → `发现新版本 0.5.7
  （tag v0.5.7，有匹配资产）` → `提示新版本 0.5.7`。
- `GRANCYPHER_UPDATE_TEST=skip`：`已跳过版本 0.5.7`，settings 里
  `SkippedStartupUpdateVersion` 落盘为 `"0.5.7"`；重启后同一 fixture
  只记 `新版本 0.5.7 已被用户跳过`，不再提示。
- 端点指向关闭的端口：`检查更新失败：Connection refused`，菜单项恢复可点。
- core 新增 12 条单测（版本解析/比较、draft/pre、资产挑选、URL/digest/size
  拒绝、跳过匹配、URL 转义），合计 136 条全过；`build_qt.sh` 通过。
- 2026-10-31 实网验收：`python harness/tools/probe_update_check_live.py`
  直接请求真实 `api.github.com/repos/rawlkian/grancypher-release/releases/latest`，
  宿主日志出现 `开始检查更新: https://api.github.com/...` 与
  `检查更新：已是最新（当前 0.5.6）`；同一时刻 Release 的 tag 为 `v0.5.6`，
  与本地版本一致，探针按「无更新」分支通过。API 结构、UA/版本头、
  JSON 解析和失败分支由此得到实网验证。

### 边界

- 实网只验证了「已是最新」分支：当前 Release 与本地同版本，没有构造
  真实可下载的新版本；「发现新版本 / 下载 / 替换」仍由本地 fixture 与
  安装版 stub 覆盖。
- **K2 已补齐**：下载、SHA-256、解压、PowerShell 替换脚本与二次确认见
  第三十四节。旧版的安装流程依赖 `ApplyUpdate.ps1` 与 `Grancypher.exe`
  的目录布局，重写版把脚本收进 `host/update_apply_script.h` 并按当前
  程序名参数化；旧版 C# 包（`Grancypher.exe`）不会被误当成新版载荷。
- **K4 已补齐**：「关于 Grancypher」窗口（480×570）已复刻，检查更新、
  下载进度、启动检查开关都收进窗口，见第三十五节。菜单里的检查/跳过入口
  保留，作为不打开窗口时的快捷路径。

## 三十四、更新下载 / 校验 / 安装（K2，`core/update_package.*` + `host/update_service.*`，2026-10-30）

旧版 `UpdateService.DownloadAsync / ExtractPortable / StartApplyAsync` 的三段：
边下边算 SHA-256 → 解压便携包 → 交给 `ApplyUpdate.ps1` 等进程退出后替换。
新版按同样的顺序实现，拆成「纯规则」与「Qt 落地」两层。

### 规则层：`core/update_package.*`

| 检查 | 行为 |
| --- | --- |
| 符号链接条目 | 拒（`ExternalAttributes` 的 symlink 位） |
| 解压总大小 | 超过 4 GiB 拒 |
| 绝对路径 / UNC / 驱动器盘符 | 拒 |
| 空段 / `.` / `..` | 拒（目录条目也查，因为 QZipReader 会真的建目录） |
| 段尾点 / 段尾空格 / `< > : " \| ? *` / 控制字符 | 拒 |
| Windows 保留名（CON / PRN / AUX / NUL / COM1-9 / LPT1-9） | 拒 |
| 用户数据（`settings.json`、`bookmarks.json`、`shell_ui.json`、`Profiles`、`WebView2`、`Cache`、`Logs`、`unins000.*`） | 拒 |
| 重复路径（大小写不敏感） | 拒 |
| 主程序 | 必须恰好一个，文件名等于当前运行的 exe（`grancypher_qt.exe`） |
| 其它文件 | 必须在主程序所在目录之下（`..` 之外的第二道闸） |

旧版写死 `Grancypher.exe`；新版用当前 exe 名，所以旧版 C# 包会被拒绝，
不会把 `Grancypher.exe` 覆盖进 Qt 安装目录。目录条目额外允许「主程序目录
本身」（`Grancypher/`），否则常见打包工具生成的根目录占位会让整包被拒。

### 落地层：`host/update_service.*`

- **下载**：QtNetwork GET，写到 `%TEMP%/Grancypher-Updates/<uuid>/<资产名>`；
  每块数据同时写盘、喂 `QCryptographicHash::Sha256`。超过 Release 声明
  大小立即中止；结束时长度必须完全相等、摘要必须相同。失败删除整个临时
  目录，成功保留（脚本与备份都在里面）。
- **解压**：QZipReader 列出条目 → core 校验 → 先按条目补父目录 → `extractAll`
  到 `<临时目录>/payload`。**Qt 6.8.3 的 `extractAll` 不会为
  `lib/Qt6Core.dll` 自动建 `lib/`**：实测只解出第一个文件就返回 false。
  先 `mkpath` 父目录即可，这个坑已写进代码注释。
- **安装**：`StartApply` 在更新目录写 `plan.json`（Pid / Target / Package /
  Installer / Profile / Executable / Payload）和 `ApplyUpdate.ps1`，用
  `-NoProfile -NonInteractive -ExecutionPolicy Bypass -EncodedCommand`
  拉起 Windows PowerShell；等脚本写出 `ready.flag`（最多 10 秒）后返回，
  调用方保存设置并关窗。脚本流程与旧版一致：等旧进程退出 → 检查同路径
  其它实例 → 安装版静默跑 Setup / 便携版逐文件备份后覆盖、失败回滚 →
  带 `--profile` 重启。脚本内容在 `host/update_apply_script.h`，纯 ASCII。
- **UI**：新版本时菜单项为「下载并更新 0.5.7」；点击弹出小进度窗
  （`ElaProgressBar` + 取消），完成后弹「关闭并更新 / 稍后」确认。
  取消下载会恢复菜单项，已下载的 Release 仍可再次点击。
- 测试钩子：`GRANCYPHER_UPDATE_ASSET_URL` 指向本地包，`GRANCYPHER_UPDATE_TARGET`
  把替换目标指向沙盒，`GRANCYPHER_UPDATE_TEST=download|apply` 自动走完流程。

### 实测（2026-10-30）

本地 HTTP 服务（`127.0.0.1:18799/18800`）+ 自行打包的 Portable zip：

- 正常包（550 字节，含 `Grancypher/grancypher_qt.exe`、`Grancypher/lib/Qt6Core.dll`）：
  `开始下载更新` → `更新包已下载并校验` → `payload/Grancypher/{exe,README.txt,lib/Qt6Core.dll}`
  齐全。
- 篡改 digest（64 个 0）：`更新包 SHA-256 校验失败，请重新下载。`，
  临时目录被删除。
- 声明大小 100 字节（实际 550）：`更新包长度校验失败（超过 Release 声明的大小）。`
- 完整 apply 测试：用两个真实小 exe（v1 在沙盒安装目录、v2 在包里）验证
  `StartApply` → PowerShell → 等进程退出 → 覆盖 exe/README/lib → 备份旧
  exe 与 README → 启动新 exe。`relaunched.txt` 内容 `v2 [--profile] [LangTest]`，
  说明替换与带配置重启都生效；主程序日志以 `已退出` 收尾。
- 安装版分支（`probe_update_setup_branch.py`，2026-10-31）：临时放置
  `unins000.exe` 让宿主判为安装版，本地 fixture 下载 stub Setup，断言日志出现
  `（安装版）`、Setup 收到 `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP-`
  与 `/DIR=<沙盒>`（沙盒路径含空格，覆盖 PowerShell 去引号的情形）、退出码为
  0、沙盒主程序哈希等于 Setup 自身，并以 `--profile SetupBranch` 重启；连续两次
  通过。stub 早期只认 `/DIR="…"` 因此落进普通启动分支，已改为两种形式都接受。
- core 新增 15 条 `update_package` 单测（根目录/套目录、缺 exe、多 exe、
  旧包 exe 名、越界、`..`、绝对路径、保留名、用户数据、符号链接、4 GiB、
  重复路径、非法字符、反斜杠规范化），合计 151 条全过；`build_qt.sh` 通过。

### 边界

- **安装版分支用的是 stub Setup**：`probe_update_setup_branch.py` 让 stub 按
  `/DIR` 复制自身并记录参数，验证的是宿主/脚本的判定、静默参数、退出码与重启，
  Inno Setup 本体的真实安装行为（注册表、卸载项、快捷方式）仍需用正式安装包
  走一遍。
- **真实 GitHub 下载没跑过**：本机无外网，资产 URL 由测试钩子改到本地；
  长度与摘要校验针对的是真实下载流，但 GitHub 的 302 跳转/CDN 行为未实测
  （QtNetwork 已设 `NoLessSafeRedirectPolicy`）。
- **进度窗与确认框没有目视验证**：测试机是非交互桌面，只能通过日志确认
  窗口创建、流程推进和关闭；布局需要交互环境复核。
- 和其它账户窗口并存时，脚本会拒绝替换（与旧版一致）。替换前只保存
  settings，没有旧版的 `ResourceCache.FlushAsync`（新版缓存由 CEF 管理，
  退出时统一收尾）。
- 临时目录里保留最后一次的 zip / payload / backup，不自动清理，方便回滚；
  旧版同样保留。需要时可手动删除 `%TEMP%/Grancypher-Updates`。

## 三十五、「关于 Grancypher」窗口（K4，`host/about_window.*` + `qt_main.cc`，2026-10-30）

旧版 `AboutWindow.xaml/.cs`：480×570 固定尺寸、无系统标题栏、26 px 自绘
标题栏、相对主窗口居中。新版逐项对齐，并复用 K1/K2 的 `UpdateService`：

- **窗口**：`Qt::Dialog | Qt::FramelessWindowHint`，固定 480×570，直角（外壳
  统一不做圆角）；26 px 标题栏，居中 10 px DemiBold「关于 Grancypher」，
  右侧 Fluent `kChromeClose`，左键按住标题栏/标题文字拖动；打开时居中到
  主窗口，再夹进屏幕工作区。跟随 settings 的窗口置顶与整体透明度。
- **内容**：按旧版 StackPanel 顺序——logo 132×54（`host/assets/granblue_logo.png`，
  构建时布置到 exe 旁 `assets/`）→ Grancypher 21 DemiBold → 版本
  `0.5.6 · Windows x64` → 「启动时检查更新」→ 检查/下载/取消按钮 → 进度条 →
  状态行 → 「查看发布说明」→ 简介卡片 → 作者、版权、免责声明。内容包在
  `QScrollArea` 里，对应旧版 ScrollViewer。
- **启动检查开关**：点击即写 `CheckForUpdatesOnStartup` 并保存 settings；
  保存失败把错误显示在状态行。
- **检查 / 下载 / 安装**：检查走 `CheckAsync`；下载走 `DownloadAsync`，进度与
  状态画在窗口内，不再另开小对话框；完成后弹二次确认，保存设置 →
  `StartApply` → 关主窗口。取消走 `CancelDownload`，窗口恢复可操作。
- **接线**：系统菜单新增「关于 Grancypher」。单实例：已开着只置顶激活；
  菜单里已有待处理 Release 时，打开窗口直接 `ShowRelease`。

### 实测（2026-10-30）

- 125% 缩放下截图 600×713（逻辑 480×570），logo、标题、版本行、复选框、
  按钮、卡片、作者段的顺序与旧版一致；「下载并更新」按最小宽度补到 96 px，
  不再截字。
- 本地 fixture（`v0.5.7`，含 Portable 资产）：点「检查更新」→
  `发现新版本 0.5.7`，「下载并更新」「查看发布说明」出现；点下载出现
  进度条 0%、取消按钮与「正在下载更新…」；点取消 → `更新下载已取消`。
- 复选框点击两次：`关于窗口：启动时检查更新 = 开` / `= 关`，
  `settings.json` 的 `CheckForUpdatesOnStartup` 随之落盘。
- 标题栏 ×：`关于窗口：收到关闭请求` → `关于窗口：已销毁`，主窗口与进程
  继续运行。
- 英文 / 日文各截一张：标题、版本行、复选框、按钮、卡片正文都随语言切换；
  `AutoWidthButton` 按当前文案重算 sizeHint，修掉了英文「Check for updates」
  首字被裁的问题；简介第二行补了四语言词条。
- `build_qt.sh` 通过；core 未改，151 条单测全过。

### 边界

- 测试机是非交互桌面：拖动标题栏只验证了代码路径，没有目视拖动；暗色主题
  下的排版没有逐张截图。
- 真实 `api.github.com` 仍无外网可测，检查/下载用本地 fixture 与
  `GRANCYPHER_UPDATE_API` 验证；K2 的安装脚本分支边界不变。
- 下载完成后「关闭并更新」的 `StartApply` 复用 K2 已验证路径；本窗口没有
  单独再做一次真实替换安装。

## 三十六、环境检查报告（L3，`core/environment_report.*` + `host/environment_report_host.*`，2026-10-30）

旧版发行包里是 `Check-Grancypher.cmd` + `Test-GrancypherEnvironment.ps1`，
检查 .NET Runtime、Windows App SDK、WebView2 Evergreen、VC++ 运行库、
系统版本/架构，再做 DNS / TCP / HTTPS 探测，最后把结果写成 txt + json。
新版内核换成 Qt 6 + 预编译 Chromium，前三项依赖已经不存在，照抄检查项会
把用户引向无关的安装包，所以只保留**用途**：生成一份可贴进问题反馈的
环境快照。

- **`core/environment_report.*`（纯逻辑，可单测）**：输入是已经采集好的值，
  输出固定顺序的检查项、摘要、`FAIL`/`WARN` 计数与退出码（0 通过、1 有
  FAIL、2 只有 WARN）。检查项：
  - 程序：Grancypher 版本与进程位数、Qt、CEF；
  - 系统：Windows 版本 / build（低于 17763 判 FAIL）、64 位架构；
  - 配置：当前配置名、配置目录、数据根目录、日志路径、磁盘可用/总量
    （低于 512 MiB 判 WARN）；
  - 网络：代理模式与「是否填了地址」、UA 模式（不读取地址、账号或密码）；
  - 图形后端；扩展目录数；用户脚本数。
- **`host/environment_report_host.*`**：从 `QSysInfo` / `QOperatingSystemVersion`
  / `QStorageInfo` 采集值，按 `yyyyMMdd-HHmmss-zzz` 写
  `%TEMP%\Grancypher-Diagnostics\Grancypher-Diagnostics-*.txt` 与 `.json`，
  两份都带 UTF-8 BOM（方便记事本直接打开）。失败时返回中文原因，成功时
  把两条绝对路径交给界面与日志。
- **入口**：设置 →「诊断」新增「环境报告」卡与「生成环境报告」按钮；
  生成后弹一个只读消息框列出两份路径。按钮文案、分节标题、提示与消息框
  文案都有四语言词条。
- **不采集**：代理凭据、Cookies、登录态、书签内容、设置文件全文；这些
  要么是隐私，要么是旧脚本也不碰的东西。

### 活动网卡 / DNS 服务器枚举（2026-10-31）

旧脚本用 `Get-NetAdapter`（Status -eq 'Up'）和 `Get-DnsClientServerAddress`
填这两项。新版加到 `host/network_config_win.*`，直接调 IP Helper 的
`GetAdaptersAddresses`，不启动 PowerShell、不需要管理员权限：

- 活动网卡：只取 `OperStatus == IfOperStatusUp`、非回环、非 `IF_TYPE_TUNNEL`
  的适配器（`Get-NetAdapter` 默认不列 Teredo/ISATAP 这类隐藏伪网卡），
  每条写成 `InterfaceDescription / 速率`，用 `; ` 连接；
  `FormatLinkSpeed` 按 1000 进制输出 `1 Gbps` / `2.5 Gbps` / `433.3 Mbps`，
  0 写「未知」而不是「0 Gbps」。
- DNS 服务器：遍历所有适配器的 `FirstDnsServerAddress`，IPv4/IPv6 都用
  `InetNtopA` 转文本，IPv6 带 scope 时补 `%12`，去重后按首次出现顺序用
  `, ` 连接。不按网卡状态过滤——断开的有线网卡也可能配着 DNS，与旧脚本一致。
- 两项各是一条 INFO；`GetAdaptersAddresses` 失败时只产出一条 WARN
  （带错误码和「检查 iphlpsvc」建议），报告其余部分照常生成。
- `EnvironmentReportContext::network_checks` 的顺序改为「网卡 → DNS →
  四目标 DNS/TCP/HTTPS → HTTPS 代理模式」，由 `WriteEnvironmentReport`
  在写文件前拼接，设置页无需知道采集细节。

实测（2026-10-31）：5 条新单测覆盖常用速率、小数 Mbps、三位小数进位、
Kbps/bps 回退与 0；树外共 **199 条全过**。真机运行 `CollectNetworkConfigurationChecks`
得到 `Rust Wintun Tunnel Tunnel / 100 Gbps; Intel(R) Wireless-AC 9462 #2 /
433.3 Mbps`（Teredo 已排除）与 `fec0:0:0:ffff::1%1, …, 192.168.31.1`；
UI Automation 在中文「诊断」页点击「生成环境报告」，txt 第 22–23 行就是这两项，
四目标探测与退出码 0 均未受影响。

### 实测（2026-10-30）

- `harness/build_and_test.sh`：新增 5 条单测（健康输入→退出码 0、Windows
  过旧/32 位/磁盘不足→FAIL+WARN、磁盘未知→INFO、文本格式、JSON 转义与
  UTF-8 透传），共 **156 条全过**。
- 启动 `GRANCYPHER_SETTINGS_PAGE=Diagnostics`（英文 UI），截图为
  Logs / Environment report / Data checkup 三张卡，按钮「Generate
  environment report」完整显示；通过 UI Automation 触发按钮，生成
  `Grancypher-Diagnostics-20261030-155216-931.txt/.json`：
  `检查结束：0 项不满足，0 项需关注。退出码 0`，Windows 11 25H2 /
  build 26200、CEF 156、Qt 6.8.3、磁盘 112.5 / 361.9 GiB 均写入；
  JSON 的 `ExitCode` 为 0，中文未被转义。
- 同步修了 `SettingsDialog::ShowPage`：导航项在构造时是中文原文，调试开关
  在 `exec()` 前调用，原先只认中文；现在中文与翻译后的标题都能跳转。

### 边界

- 初版只记录代理与 UA 配置；后续已补齐四目标 DNS/TCP/HTTPS HEAD 异步检测
  与活动网卡 / DNS 服务器枚举，真实网络及设置页报告生成通过，详见
  `13-parity-audit.md` 的 L3 网络检查章节。
- 报告只记录代理模式与 UA 模式，不证明 CEF 实际链路；代理与 UA 的投递修复
  及回环/CDP 实测见第三十八节。
- 消息框在非交互桌面上 `exec()` 会立即返回，已用文件和日志确认流程，
  没有目视确认弹框排版。
- 磁盘数字取配置目录所在卷；非 ASCII 路径、UNC 路径未单独测试。
- 报告不检查 .NET / Windows App SDK / WebView2 —— 新版不依赖它们，这是
  有意差异，不是漏项。

## 三十七、配置目录迁移（E5，`core/profile_manager.*` + `host/settings_dialog.cc` + `qt_main.cc`，2026-10-30）

旧版设置页可以把「当前配置」的物理目录搬走，并区分三种语义。新版按
`ProfileService.TryCompletePendingRelocation` 原样复刻，改动都在 core，外壳只负责
选目录、安排、重启。

### 三种模式

| 模式 | 何时用 | 行为 |
| --- | --- | --- |
| Move | 目标为空目录 | 递归复制配置与独立 Cookies → 改写目标 `settings.json`（`CookiesDirectory` 指向目标内 `WebView2`，`ProgramDataDirectory` 清空）→ 删除源配置目录与旧 Cookies → 位置注册表指向目标 |
| New | 目标为空目录，用户选「新建配置」 | 建一个空白配置（沿用当前界面语言），不带登录状态 / 书签；源数据不动 |
| Existing | 目标已有合法 `settings.json` | 只切换过去，不复制不删除；先按旧版规则校验配置（键名、类型、枚举名、非 null） |

三种模式都把 `CookiesCoLocated` 置 true，`PendingDirectory` 清空。

### 为什么必须「先安排、后重启」

当前进程持有该配置的共享租约，CEF 还开着数据目录里的文件句柄，运行中搬目录必然
失败。于是：

1. 设置页点「更改目录…」→ `ScheduleRelocation` 只把 `PendingDirectory` /
   `PendingMode` 写进 `<identity>.location.json`，不动任何数据。
2. 选「立即重启」时起一个自身进程 `--migrate-data --wait-for-pid <pid>`；它先等
   旧进程退出，再拿**独占租约**完成迁移。旧版也是这个辅助进程模型。
3. 选「稍后」或辅助进程启动失败，则下次正常启动时在 `MigrateLegacyProfile`
   之后调用 `TryCompletePendingRelocation` 收尾。

完成迁移有 `PendingDirectory → null` 与「数据根目录」日志两条可核对的事实；设置页
的路径提示也多一行「待迁移 → …」，方便用户在重启前确认。

### 安全边界（一条都不能省）

- 目标必须是绝对路径，拒绝 UNC；新旧目录不能互相包含，也不能落在程序目录里。
- 拒绝链接 / 重定向祖先目录（junction、symlink），防止复制时跟到别处。
- Move 时若缓存目录位于配置内，直接拒绝——否则缓存会被一起搬走。
- 目标非空且没有迁移标记时拒绝，避免覆盖别人的资料。
- 复制前用 `ValidateProfileFolderDeletion` / `ValidateDataDeletion` 复核源目录：
  不能装着别的账户的缓存 / Cookies / 旧版数据目录，也不能是盘根、程序目录、
  用户主目录或 `%LOCALAPPDATA%`。
- `Existing` 接管另一个已登记配置的目录时，会重写对方的位置文件，保证它不会
  因为多了一个引用而从列表里消失。

### 断点续跑

Move 在目标写 `.grancypher-relocation-in-progress` 标记，然后才开始复制。若进程
在复制中途被杀：下次启动看到标记 + 目标已有 `settings.json`，但源目录不存在，
就直接改注册表收尾；若源仍在，则允许往有标记的目标继续复制，不会因为「目标非空」
卡死。复制完成、目标配置改写成功后先落注册表，再删源目录，最后删标记——任何一步
失败都保持可重试状态。

### 删除（E1）

设置页「删除」改为调用 `ProfileManager::Delete`，不再自己 `remove_all`。顺序与旧版
`ProfileService.Delete` 一致：注册表写锁 → 拒绝 Default / 当前默认启动配置 →
幂等迁移 → 独占租约（正在使用就拒绝）→ 配置目录 / Cookies / 可选缓存三重校验 →
先删缓存（仅显式请求且未被共用时）、Cookies、配置目录、旧原位目录，最后删
`location.json`。外部登记目录和 `Profiles/<identity>` 都会清理；Cookies 或缓存
指向别的账户时整体中止，绝不误删别人的数据。

### 实测（2026-10-30）

- `harness/build_and_test.sh`：新增 8 条迁移单测（只安排不写数据、拒绝不安全目标、
  Move 复制并删除源、New 生成空配置并带语言、Existing 不复制只切换、非法 Existing
  被拒、有实例持租约时等待、标记续跑、无标记的非空目标被拒）与 8 条删除单测
  （删干净配置 / Cookies / location、拒绝 Default 与启动配置、拒绝被实例持有、
  拒绝 Cookies 指向别的账户、拒绝共享缓存、删除私有缓存、删除外部迁移目录、
  配置不存在报错），共 **174 条全过**。
- 辅助进程路径：临时配置 `E5Test` 安排 Move → 起 `--migrate-data --wait-for-pid`，
  退出码 0，日志「迁移进程完成: E5Test」；源目录消失，目标出现 `settings.json`，
  location 为 `Directory=目标 / PendingDirectory=null / CookiesCoLocated=true`。
- 启动续跑路径：手工把 `PendingDirectory` 指向第二个空目录后正常启动，首行日志
  「配置目录迁移完成: E5Test → …target2」，内核数据目录随之落在 target2，目标里
  `settings.json` 完整，源 target1 被删除。
- 设置页截图：配置列表显示当前配置与默认标记，「更改目录… / 删除 / 设为默认启动」
  按钮排布正常，路径提示显示「配置目录 / 数据根目录」，迁移完成后无「待迁移」残留。
- 删除按钮走完纯 UI 路径（UI Automation）：在配置页选中临时配置 `DelTest` →
  点「删除」→ 确认框按钮为「是(Y) / 否(N)」→ 点「是」→ 日志
  `已删除配置: DelTest`，`Profiles/DelTest` 与 `DelTest.location.json` 消失。
  这一步顺带修了两处：列表选择改用「选中项优先」（键盘 / UIA 的 Select 不一定
  更新 `currentItem`，原回调会拿错项），以及上面 J5 的 Qt 标准按钮翻译。
- 迁移后的配置能被正常打开：`LoadSettings` 读回 `CookiesDirectory` 指向新 `WebView2`，
  `ProgramDataDirectory` 为空串。

### 缓存目录独立搬移（E5 续，2026-10-31）

旧版 `Settings.CacheDirectory` 同时决定内核磁盘缓存和托管资源缓存的根目录。
新版按同一语义接线：

- **解析**：`ProfileManager::CacheDirectory(name)` 返回设置里的 `CacheDirectory`，
  空串回落到 `<data>/Cache`。默认所有配置共用同一份缓存。
- **托管缓存的根**：`<CacheDirectory>/ManagedResources`，不再挂在配置目录下。
- **内核**：`CefSettings.cache_path` 仍指向配置目录（Cookies、localStorage 等
  站点数据），磁盘 HTTP / Code Cache 用 `--disk-cache-dir=<CacheDirectory>`
  落位。实测自定义目录下出现 `Default/Cache/Cache_Data` 与 `Code Cache`，
  配置目录里不再生成 `Default/Cache`。
- **设置页**：数据页显示当前缓存目录与「键（是否已安排迁移）」；新增
  「更改缓存目录… / 恢复默认目录」。两者都校验绝对路径、拒绝 UNC、拒绝与
  配置目录或 Cookies 目录重叠。变更后弹出「迁移缓存 / 不迁移 / 取消」三选框：
  迁移只安排、重启后由辅助进程复制；不迁移则直接改设置，旧缓存留在原处。
- **搬移流程**：`ScheduleCacheCopy` 只写 `PendingCacheSource/PendingCacheTarget`；
  `--migrate-data --wait-for-pid` 等旧进程退出后拿独占租约复制
  （`overwrite: false`，不覆盖目标已有文件），改写 `settings.json` 的
  `CacheDirectory`，清空 pending，保留源目录。源缓存仍被其他账户共享使用时
  推迟到下次启动续跑；启动在拿共享租约**之前**完成待办复制，避免自己挡住自己。

实测：`python harness/tools/probe_cache_directory.py`（临时 LOCALAPPDATA）
三个阶段全过——自定义目录接管内核与托管缓存、辅助进程完成复制并改写设置、
迁移后的正常启动把 `--disk-cache-dir` 指向新目录。核心新增 5 条搬移单测
（只安排不搬数据、拒绝重叠、复制并切换、源缺失时建目标、共享租约等待），
当轮共 **244 条**全过。

故障注入（2026-10-31）：用 `CreateFileW(dwShareMode=0)` 独占源目录里的一个
文件，让 `CopyFileW` 返回共享冲突。配置 Move 与缓存复制各新增一条单测，断言
复制失败时错误含「无法复制文件」、`Pending*` 仍在、设置里的 `CacheDirectory`
未变、源目录完整；关闭句柄后再次调 `TryComplete*` 能从标记/半成品目标续做，
补齐文件并完成切换。两条均通过，测试总数 **252**。

进程级故障注入（2026-10-31）：新增
`python harness/tools/probe_cache_migration_faults.py`，在隔离 LOCALAPPDATA
下直接调用 `--migrate-data`，四个场景全部通过：

1. **ACL 拒绝**：`icacls` 对目标父目录拒绝 `(AD)`。辅助进程退出码 1，日志
   `迁移进程：缓存复制失败: 无法创建目标配置目录：…` / `迁移进程未完成`，
   目标未创建，`PendingCacheSource/Target` 保留，`settings.json` 的
   `CacheDirectory` 未变；`icacls /remove:d` 后重跑即完成复制并清空待办。
2. **半成品目标续做**：目标里预放 10 个已复制文件与一个无关文件。重跑时
   已存在文件按 `overwrite=false` 跳过，无关文件保留，其余补齐并切换设置。
3. **复制中途被杀**：源目录 8000 个小文件，辅助进程复制到 529/8000 时
   `taskkill /T /F`。待办与旧设置都保留；重跑后 8000 个文件齐全、待办清空。
4. **目录选择框**：自动化点击「更改缓存目录…」，确认原生「选择缓存目录」
   对话框弹出；发送 WM_CLOSE 取消后设置窗口与宿主仍在，无崩溃。

### 边界

- 磁盘满没有做真实配额注入：本机无法在不影响系统盘的情况下制造受控的
  `ERROR_DISK_FULL`。复制路径与 ACL 失败共用同一个错误返回（「无法复制
  文件」/「无法创建…」），失败保留待办的行为已由 ACL、共享冲突和中途
  被杀三种注入覆盖。
- 「恢复默认目录」→ 三选框的整条 UI 路径已用 Win32 自动化点完
  （迁移缓存 / Enter），确认框排版未逐张截图。删除确认框已通过 UI
  Automation 点完（见上）。
- 旧版「缓存目录与配置目录重叠」的配置在新版会被拒绝：缓存目录必须与配置
  目录、Cookies 目录分开，这一点与旧版 `ScheduleCacheCopy` 的校验一致。
- `EnsureCoLocatedCookies` 仍是有意差异：CEF 的 Cookies 本来就在配置目录里，
  WebView2 子目录不再是活动数据，无需此步骤。

## 三十八、内核命令行开关投递修复（`host/cef_host.cc`，2026-10-31）

对齐 L3 代理链路时发现：设置里的手动代理、PAC、UA 模式、图形后端和界面语言
从未真正到达 Chromium。

- **根因**：`KernelCommandLine` 产出的是 `--名字=值` 字符串；宿主用
  `CefCommandLine::AppendSwitch(CefString("proxy-server=http://…"))` 整串追加。
  `AppendSwitch` 只接受开关名，于是内核里多出一个名叫
  `proxy-server=http://…` 的布尔开关，`HasSwitch("proxy-server")` 永远是假。
  「直接」模式用的是无值的 `--no-proxy-server`，所以一直正常，掩盖了问题。
- **修复**：`OnBeforeCommandLineProcessing` 把带值的字符串按第一个 `=` 拆成
  名字和值，改用 `AppendSwitchWithValue`；`lang` / `accept-lang` 同样处理。
- **CEF 156 例外**：`--disable-features` 走 `AppendSwitchWithValue` 会在
  `CreateBrowser` 阶段直接 `0xC0000005`（任何 value 都一样，2026-10-31 逐项
  二分确认）。因此这一族保留整串追加——它进入不了内核开关表，等于旧版以来
  一直的空操作，但不会崩溃；其余带值开关均正常。
- **探针**：`harness/tools/probe_cef_proxy.py` 用本机回环服务器验证
  手动代理出现 `CONNECT game.granbluefantasy.jp:443`、PAC 模式先取
  `/proxy.pac` 再 CONNECT；`harness/tools/probe_cef_user_agent.py` 用 CDP
  读取 `navigator.userAgent`，确认 Default 保持原生、AndroidChrome 与
  IosSafari 都到达页面。
- **回归**：199 条树外单测全过；`probe_dual_pane_fit.py`、
  `probe_split_promotion.py` 与 UIA 环境报告生成均通过，退出码 0。
- **边界**：UA 是进程级 `--user-agent`，同进程两个窗格共用同一身份；旧版是
  逐 WebView 设置。若以后需要分窗格不同 UA，应改用 CDP
  `Emulation.setUserAgentOverride`（`kernel_command_line.h` 已注明）。

## 三十九、托管静态资源缓存（I1–I8，`host/managed_cache.*` + `core/cache_*`，2026-10-31）

旧版 `GbfResourceCacheService`（约 2400 行）是一套独立的静态资源缓存：不碰
Cookies、不碰内核 HTTP 缓存，只把官方 CDN 上带明确版本号的 JS / CSS / 图片 /
字体落盘，二次加载直接由宿主返回。本轮把它整体移植，**目录布局与 sidecar
格式保持旧版一致**，同一份缓存目录里的旧缓存可以直接复用：

```
<缓存目录>/ManagedResources/<sha 前 2 位>/<sha256(url)>.body
<缓存目录>/ManagedResources/<sha 前 2 位>/<sha256(url)>.json
<缓存目录>/ManagedResources/.cache-generation
<缓存目录>/ManagedResources/.cache-write.lock
```

缓存目录独立于配置目录（默认 `<data>/Cache`，所有配置共用；设置页可改，
见第三十七节），因此旧版挂在缓存目录下的 `ManagedResources` 可以直接复用。

旧版拿 SQLite 当可丢弃索引；这里换成 `cache-host-stats.json` 与
`cache-host-pages.json`（宿主持有，正文与 sidecar 才是权威数据，索引损坏
不影响命中）。分项实现与旧版语义如下。

### I1 静态资源缓存

- **准入**（`core/cache_policy.*`）：https + `prd-game-a[0-2]-granbluefantasy
  .akamaized.net`（含 `-steam` 变体）+ `assets/` 或 `assets_en/` + 静态扩展名
  白名单 + 默认端口 + 路径含 ≥6 位数字版本段或安全版本查询参数；总 URL 上限
  2048。没有版本号的地址一律不缓存——GBF 的资源名不变、内容随版本改。
- **拦截**：`CefRequestHandler::GetResourceRequestHandler` 只对游戏窗口
  （跳过 popup 与下载）返回 `ManagedCacheRequestHandler`；命中时
  `CefResourceHandler` 直接回 200 / 206 / 416，Range 解析与旧版一致
  （多段或坏头 Bypass）。带 `Authorization` / `Cookie` 等请求头或
  `Cache-Control: no-store/private` 的响应不写缓存。
- **写入**：`GetResourceResponseFilter` 在响应侧累积正文，交给服务自己的
  回写线程；采集是旁路，不改写页面字节。过滤器被释放只报告「这份正文定型了」，
  **完整性一律看 `OnResourceLoadComplete`**：状态必须是 `UR_SUCCESS`，采集到的
  字节要等于它报的 `received_content_length`，Content-Length 已知时还要等于
  Content-Length（带 Content-Encoding 时 `received` 是压缩后的线上字节、过滤器
  拿到的是解压正文，两个口径不同源，这时只按 Content-Length 对账）。两路信号
  到的先后不固定，谁后到谁定稿，且只认第一次；结束信号迟迟不到时由 1 秒节拍
  清掉待决条目。写入前做内容校验（前缀 512 字节、按扩展名检查魔数、拒绝 HTML
  错误页），单条上限 123 MiB。正文与 sidecar 原子落盘，`.download.lock` 与旧版
  一样按条目稳定保留。每次定稿写一行日志（入库/拒收 + 两路证据），拒收的方向
  是宁可漏命中，不留现场就查不出为什么没进缓存。
- **强制刷新**：`BeginManagedCacheRefresh()` 后 30 秒绕过命中，**并且照常采集**
  ——新响应覆盖旧条目，与旧版 `RefreshUntil` 一致；少了采集这一半，「更新缓存」
  就只能绕过命中、修不掉已经写坏的条目。

### I2/I3 内存热缓存

`core/cache_memory.*` 是按字节计数的 SLRU：只收 ≤1 MiB 的非音视频资源，
新条目进 probation、命中一次晋升 protected，protected 超过上限 3/4 时把最旧
的降回 probation；上限只接受 32 / 64 / 128 MiB，其他值夹成 64。配置或清空
时递增 epoch，正在读入的旧内容不会塞回新配置。音频、视频与 Range 请求不走
内存缓存，直接从磁盘读。

### I4/I5 预取与页面预热

- 页面学习（`core/cache_policy.*` 的页面分类 + 宿主记录）：只记
  `home / quest / party / inventory` 四类路由，7 天内出现 ≥2 次才作为转移
  候选；不保存任务 ID、编队或战斗细节。
- 预取计划：最多 8 条资源、总预算 4 MiB、4 个源 / 4 个目标、单条 1 MiB；
  前台命中后 750 ms、导航后 15 s 才允许后台补齐；页面不在安全列表或磁盘
  不足 2 GiB 时自动暂停。
- 依赖预取（`core/cache_dependency.*`）：只读 ≤1 MiB 的 `.js/.mjs/.json`
  字符串字面量，最多 32 条、单条 2048 字节；相对地址按源文件解析，只继承
  源文件自己的版本查询参数，目标必须同版本且不是音视频，不执行代码。
- 后台下载（`CefURLRequest`）：最多 8 条排队、1 条流式，不走重定向 /
  Cookies / 压缩；404/410 延后 24 小时、其他 5 分钟、响应无效 30 分钟、
  异常 1 分钟。前台请求与后台下载同一 URL 时合并，不重复抓。

### I6/I8 统计、体检与版本清理

- 统计分会话 / 累计两套：命中、未命中、写入次数与字节、送出字节、无效
  条目、低磁盘事件。数据页显示条目数、占用、磁盘剩余、命中率、内存用量、
  预取 / 依赖扫描 / 后台下载状态、分类与版本 top 6。
- 体检：逐条比对正文长度 / 魔数 / sidecar，删除损坏或过期条目并记录
  `HealthCheckedAt / Entries / RemovedEntries / RemovedBytes`。
- 版本清理（`core/cache_versions.*`）：按版本分组，最近 7 天用过或全局最近
  使用的版本建议保留；删除前逐字段复核 sidecar，预览之后重新写入 / 重新
  使用的条目会跳过。界面只列候选，不自动删。
- 低磁盘：可用空间低于 2 GiB 时停止后台写入，前台命中不受影响。

### 界面与接线

- 设置「网络」：本地资源缓存开关即时生效；新增「内存热缓存与预取」组
  （内存缓存开关、32/64/128 MiB、页面预取、依赖预取、暂停后台下载）。
  旧版「后台 JS 缓存优化」仍是命令行开关、需重启。
- 设置「数据」：托管缓存统计、刷新、打开目录、体检、版本管理、清空；
  管理操作都在 Qt 工作线程执行，结果经 `QMetaObject::invokeMethod` 回 UI。
- 页面感知：`OnAddressChange` / `OnLoadEnd` / `OnLoadingStateChange` /
  `OnGotFocus` 与提升逻辑都会同步通知缓存服务；刷新按钮先进入 30 秒刷新
  窗口再 `ReloadIgnoreCache()`。
- `host/browser_data.cc` 的「清除缓存 / 清除全部」会一并清空托管缓存。
- 设置页的六个缓存开关都走 `ConfigureManagedCache`，保存配置后会重新应用。

### 验证

- `bash harness/build_and_test.sh`：**247 条**树外单测全过（2026-11-02 复核）；
  托管缓存的 policy / range / memory / content / dependency / versions 六个模块
  均有独立单测（另有 `cache_info` 覆盖内核缓存面板）。
- 新增 `python harness/tools/probe_managed_cache.py`：本机 443 起回环
  HTTPS，`--host-resolver-rules` 把游戏域名和 CDN 域名映射到 127.0.0.1，
  加载一个引用带版本号 JS / PNG 的页面两次。第一次断言正文与 sidecar
  落盘、统计有 2 次未命中 / 写入；第二次断言 2 次命中、送出字节匹配，
  正文不被重写。全程使用临时 LOCALAPPDATA，不碰真实账户。
- **探针抓到的真问题**：`Shutdown()` 先把 `started_` 置 false 再
  `PersistStats()`，而落盘函数用 `started_` 判断服务是否配置好，导致
  短会话的统计永远不落盘。已改成先排空回写线程、落盘、最后清
  `started_`；探针现在能读到关机前的最终统计。
- 交互验收（隔离临时 profile）：数据页显示真实条目 / 命中率 / 分类 /
  版本；体检删除 6 个无效条目；版本管理列出两个版本，均标「建议保留」；
  清空确认框文案正确，确认后条目归零；网络页内存缓存开关即时变蓝。
- **边界**：预取与依赖预取目前只由单元测试和手动配置覆盖，尚未在真实
  游戏长跑中量化收益；媒体下载的重试间隔只按代码路径核对，没有等待
  24 小时的实测。缓存目录已独立并可搬移，见第三十七节。

### 三十九·补：采集截断（2026-11-02，主页白屏与共斗卡 READY 的真因）

用户报「主页加载有问题，把本地资源缓存关掉就正常」，并怀疑共斗卡在 READY
同源。两条都是同一个缺陷，且**只有从缓存回的那一遍才坏**。

- **真因（实测，不是从代码推的）**：`ManagedCacheCaptureFilter` 把 CEF 的
  **空输入回调**当成正文读完。CEF 在某次回调把输出缓冲填满之后（实测
  `data_in_size = data_out_size = 65536`）会再拿一个空缓冲调一次，让过滤器
  把剩余输出倒干净——`include/cef_response_filter.h` 里那句「may then be
  called an additional time with an empty input buffer」说的就是这个。旧写法
  在这一次就取走正文并提交，于是**任何 ≥64 KiB 的资源，入库的都是线上正文
  的前缀**（前缀长度取决于回写线程取走的那一瞬间，实测同一个 600 031 字节
  的资源先后截到 131 072 / 212 992 / 266 054 / 344 064）。更糟的是长度、
  sha256、sidecar 里的 `Length` 全按这次采集自己算，所以命中校验、内容校验、
  体检一律放行（`InvalidEntries: 0` 是「检测不出来」而不是「没有坏」），
  重放时还盖 `max-age=31536000, immutable`，坏条目能一直用到下个版本号。
- **真实账户上的证据**：`%LOCALAPPDATA%/Grancypher/Cache/ManagedResources`
  里由宿主写入（判据：`Sha256` 是小写；旧版 C# 写的是大写，共 1170 条不受本
  缺陷影响）且 `Length ≥ 64 KiB` 的一共 9 条，其中 `js/lib/locallib.js` 存
  99 224 字节而官方 CDN 上是 317 180 字节，`js/lib/common.js` 存 131 845 而
  实际 162 697（`curl --compressed` 逐个拉下来比对）。截断那两条正文分别停在
  `…debug.disable=function(){debug.` 和 `…n.currentSlide===n.last?n.limit`，
  后面直接没了。这两份都是主页和战斗必经的脚本。剩下 7 条尾部看着像正常收尾
  （`});`、`;\n`），本地分辨不出——截断前缀正好落在收尾字节上是可能的，所以
  只能靠「更新缓存」重新采集，不能靠程序挑出来。
- **为什么不能再问过滤器「读完了吗」**：把定稿交给它自己的判断，实测两个方向都
  会答错（`grancypher_host.log` 里新增的「托管缓存采集定稿」一行逐条记着两路
  证据）。正文正好是输出缓冲整数倍时（探针的 `exact-multiple` 档，131072 字节）
  唯一的空输入回调被当成「倒输出」，回答**没读完**，好条目随机漏写；服务器半路
  掐断连接时（`aborted` 档，600 KiB 只送到 212992 字节）它照样收到一次收尾
  回调，回答**读完了**。所以过滤器只报告「正文定型了」，完整性只看请求结束那
  一路。
- **修法**：采集器改成纯旁路，空输入不再定稿；定稿要 `CaptureState` 的两路信号
  都到（先后不固定，谁后到谁下结论，只认第一次），到齐后按**请求状态 + 两笔字节
  账**判定：`OnResourceLoadComplete` 必须是 `UR_SUCCESS`，采集到的字节必须等于
  它报的 `received_content_length`，有 Content-Length 时还得等于 Content-Length。
  这一笔账正好就是本缺陷的形状（正文只留 65536 而请求实收 600035），以后过滤器
  再提前收尾会被它拦住。带 Content-Encoding 时 `received` 记的是压缩后的线上
  字节（实测 gzip 那份：采集 600033、请求实收 204940），口径不同源，用
  `wire_bytes_comparable` 跳过这笔账，只按 Content-Length 对。请求结束信号迟迟
  不到时由 1 秒节拍清掉待决条目，宁可不入库也不让整份正文悬在内存里。
- **顺带修**：sidecar 的 `Sha256` 校验只认小写，而旧版 C# 用
  `Convert.ToHexString()` 写的是大写——旧条目一进命中/扫描/清理就被当成
  非法键，连带被删。新增 `IsHexDigest`（大小写都认）用于校验读回来的摘要。
- **新回归** `python harness/tools/probe_managed_cache_chunked.py`：7 档形态
  各 600 KB 左右（慢/快 chunked、有 Content-Length 的单次写与分片、gzip、
  正好 2×64 KiB 的边界档、以及服务器传一半就掐断 TLS 的 `aborted`），两遍
  加载分别核对线上字节 / 落盘字节 / sidecar 长度，并经 CDP 读页面标记确认
  **两份正文都被执行到最后一行**；再断言日志里每档的定稿结论——该入库的六档
  必须各有一条「入库」，`aborted` 必须每次都是「拒收」且理由写着
  `请求状态=4`。早先这里给边界档留了「可能没入库也算通过」的余量，正是它把
  判定的随机性藏掉了（60 秒只等到 5 条也报 `PROBLEMS: 0`），现在不留余量。
  修复后连跑两次：`body == sidecar == want` 全中、两遍都 `HT`、
  `Hits == Writes == 6`、`BytesServed == BytesWritten == 3131269`、
  `PROBLEMS: 0`。旧的 `probe_managed_cache.py` 用几百字节 + Content-Length
  的小资源，正是它让 239 条单测一路绿——大资源必须有这条新探针才测得到。
- **坏条目怎么修**：`CreateManagedCacheResponseFilter` 原本「盘上已经有条目就
  不再采集」，连刷新窗口也不例外——那让设置「数据」的「更新缓存 / 强制刷新」
  只是绕过 30 秒命中，一条坏条目永远修不掉（文档里写的行为当时并没有实现）。
  现在刷新窗口里照常采集，新正文覆盖旧条目。新回归 `python harness/tools/
  probe_managed_cache_refresh.py` 按用户实际操作走一遍：采集 → 手工把
  `plain-chunked` 截到 1000 字节并把 sidecar 的 `Length`/`Sha256` 改成截断结果
  自己的值 → 再加载，断言页面首行跑到、末行跑不到且条目**不会**被自动修好（程序
  看不出坏）→ 打开设置「数据」点「更新缓存 / 强制刷新」（PostMessage 按
  `GRANCYPHER_DUMP_SETTINGS` 的几何点，动的是本探针自己开的窗口）→ 断言日志里
  出现该条的「入库」定稿、`Length` 回到 600035、`Sha256` 等于线上正文的摘要 →
  最后再加载一遍，全命中页面上这份脚本又能跑到末行。连跑两次 `PROBLEMS: 0`。
- **升级后要做的**：修复前写坏的条目按自己的元数据是「自洽」的，程序无法
  分辨哪条被截断（上面那条回归就是照这个形状验的），所以不能指望它自己修好。
  换到修好的程序后走设置「数据」→「清空托管缓存」：`ManagedCacheService::Clear()`
  会一并清内存热缓存、取消在途采集与后台下载队列，再删掉缓存目录里的
  `.body` / sidecar / `.tmp`，**不需要重启进程**。只点「更新缓存 / 强制刷新」
  不够——它只重采集这 30 秒里页面真正请求到的资源，战斗用的立绘和敌人脚本
  不开进战斗根本不会被请求，坏条目就一直留着。
- **发货验证**（2026-11-02 13:35）：两条回归都改成不带 `GRANCYPHER_PROBE_BINARY`
  跑，直接打默认产物 `harness/out/grancypher_qt.exe`——即真正进包的这一份。
  分档探针 `PROBLEMS: 0`（六档「入库」、`aborted` 拒收且 `请求状态=4`、
  `Hits == Writes == 6`），刷新探针 `PROBLEMS: 0`（截断条目在刷新后
  `Length` 回到 600035、`Sha256` 等于线上正文摘要）。新包
  `dist/Grancypher-Preview-20261102-133744`（+ 同名 zip，259 个条目，
  `testzip()` 无损坏、不含运行日志）里的 exe 与构建产物 md5 一致且含
  「托管缓存采集定稿」这条判定日志；13 个 dll 与上一版逐字节相同，
  所以旧包目录里只替换 `grancypher_qt.exe` 也能拿到修复。

## 四十、扩展读书签（F8，`core/bookmark_native_mirror.*` + `qt_main.cc`，2026-10-31）

旧版用 `ExtensionBookmarksScript.cs` 把宿主书签代理给 WebView2 里的
`chrome.bookmarks`。CEF 156 的原生实现读的是
`<profile>/Default/Bookmarks`，而宿主的书签在 `bookmarks.json`，两者互不相干。
实测还确认了两件事：

- **没有 `Bookmarks` CDP 域**：`Bookmarks.getTree` 直接报 `wasn't found`，
  没法像角标那样从扩展侧读数据。
- **运行中改文件不会被重载**：先启动再改 `Default/Bookmarks`，扩展侧的
  `getTree` 仍是旧内容。

所以方向只能是**宿主 → 内核**的单向镜像，而且必须在 `CefInitialize` 之前写。

### 实现

- `core/bookmark_native_mirror.*` 把 `BookmarkStore` 转成 Chromium 的
  Bookmarks 文件：`bookmark_bar`（id 1，名字沿用旧版「Grancypher」）、
  `other`（id 2）、`synced`（id 3），宿主节点按数组顺序从 id 4 起编号。
- 32 位十六进制的宿主 ID（旧版 `Guid.ToString("N")`）直接切成 UUID；
  手改过的非十六进制 ID 用 FNV-1a 生成稳定 GUID，保证每次启动一致。
- 父子关系沿用旧版桥接的容错：父级不存在或不是文件夹 → 挂到书签栏；
  祖先成环 → 环内和环下游都挂到书签栏。同级顺序 = `Bookmarks` 数组顺序。
- `qt_main.cc` 在 `store.Reset()` 之后、建窗口和 `CefInitialize` 之前写
  `<profile>/Default/Bookmarks`，日志记「原生书签镜像: N 条 → 路径」。

### 踩到的坑：三个根缺一不可

第一版镜像只写了 `bookmark_bar` 和 `other`，文件本身合法、单测也过，
但扩展侧 `getTree` 永远是空树。原因是 Chromium 的 `BookmarkCodec` 要求
`roots` 里同时有 `synced` 根，缺一个就整份文件解码失败，模型静默回落成
空树——**不报错、不写日志**。补上 `synced` 后立即加载成功。校验和沿用
全零占位也能加载；内核在关机时会用自己的格式重写文件（含本地化根名）。

### 验证

- `bash harness/build_and_test.sh`：**252 条**全过，其中 6 条镜像单测覆盖
  空库三根、层级与同级顺序、父级缺失/非文件夹回落、环断开、重复 ID 取首条、
  非十六进制 ID 的稳定 GUID。
- 新增 `python harness/tools/probe_native_bookmarks.py`：临时 LOCALAPPDATA
  下建三条书签（顶层 Wiki、收藏夹、子项 Granblue，含中文标题），启动宿主
  后加载 `harness/probe_extension`，连接扩展 service worker 断言
  `getTree` 的层级/顺序/URL/数字 ID、`search` 与 `get`；连续两次通过。
- 运行期刷新边界已在书签管理器顶部用一行说明收口：
  「扩展通过原生书签接口读取；这里的修改需重启程序后才会同步给扩展。」
  四语言词条齐全（繁中 / 英 / 日），截图
  `harness/out/f8_bookmark_manager_hint.png` 确认没有截断或挤压布局；
  改完后重跑 `probe_native_bookmarks.py` 仍通过。

### 边界

镜像只在启动时写一次：本次运行内新增、删除或改名的书签要重启后才对扩展
可见；扩展对 `chrome.bookmarks` 的写操作也不会回写宿主的 `bookmarks.json`。
旧版桥接本身就是只读代理，这一点与旧版语义一致。

## 四十一、全局主题一致性：一块表面、一套材质、一个强调色（2026-10-31）

用户要求「侧边栏和窗口栏合并为一个整体，整个程序包括设置界面全部适用同一套
主题风格，要么都 Mica、要么都纯色、要么都 Alt、要么都亚克力，强调色也一
致，不允许一点不一致」。本轮按这条线做了跨窗口核查与修补。

### 表面模型收口

- 所有窗口共用 `ui_surface.h` 的同一套画法：纯色时画同一条 WindowBase
  渐变；材质生效时窗口表面清成透明，只留 `LayerAlpha(kApp)` 一层主题色，
  系统材质从背后透上来。标题栏、竖栏、书签栏、设置页、书签管理器、关于
  窗口不再各自铺底色。
- 强调色只混入一次：WindowBase / 中央栈底 4%、BasicBase/Deep 12%、悬停/按下
  18%（浅）/ 25%（深）。此前标题栏 16%、竖栏 12% 的分区染色已删除——那是
  侧栏与标题栏之间出现色差的根源。
- 材质模式下卡片是唯一「抬起来」的一层：`PaintCard` 用 kCard alpha；
  挂 `QGraphicsDropShadowEffect` 的卡片由调用方传 `context`（效果会把控件
  先画进 pixmap，`painter.device()` 已查不到材质状态，关于窗口因此曾退回
  不透明卡片）。

### 书签管理器的内容层

复查像素时发现：Mica 浅色下标题栏是 243，而左侧树与右侧编辑区分别是
237 与 227（深色 32 对 52,80,96 / 28,48,61）——树和 `ElaScrollArea` 的内容
各自铺了不透明主题色，材质被挡在下面。修法：

- `BookmarkTree` 关帧、`QTreeWidget{background:transparent;border:none}`
  + 视口 `autoFillBackground(false)` + `WA_TranslucentBackground`；
- `QScrollArea::setWidget` 会把内容控件重新设成 `autoFillBackground`，在
  `setWidget` 之后再关一次，并调 `ui::MakeScrollTransparent(scroll)`；
- 左栏容器同样透明，`RootDropBar` 保留自己的强调色淡底（它本来就该是
  一条可见的投放条）。

修后同一截图取样：Mica 浅色标题/树/编辑/页脚全部 243,243,243，深色全部
32,32,32；Solid 浅色只剩同一条 234,241,245 → 227,234,238 的窗口渐变。
与设置窗口结论一致。

### 关于窗口 / 文字图标对话框

- 关于窗口的 QLabel 颜色改为按 `ElaThemeRole` 属性缓存，明暗切换时统一
  重刷；卡片走 `PaintCard(..., context=this)` 并在材质模式下透明。
- 文字图标对话框（`shell_dialog`）与设置、书签管理器共用同一个标题栏、
  表面与强调色；材质模式下窗口自身也挂系统材质。

### 验证

`python harness/tools/probe_unified_surface.py --extras`（Windows Graphics
Capture，不受其他窗口遮挡影响）覆盖：

- 主窗口 + 设置窗口 × Solid/Mica/MicaAlt/Acrylic × 浅/深，共 8 组，
  DWM 属性 38 读回均与所选一致（1/2/4/3）；
- 书签管理器、关于、文字图标对话框 × Solid 浅 / Mica 浅 / Mica 深，
  DWM 读回 1/2/2，截图在 `harness/out/unified-*`；
- 取样确认标题栏、竖栏、页面底、页脚、树、编辑区同材质下同色。

2026-11-02 补记：读回值相等不等于画面对。DWM 只在建 backdrop 时采一次属性 38/20，
运行中改材质或改深浅，读回是新值、表面仍是旧的那块，所以上面这条只对「建窗时就带
该材质」的窗口成立；同时「同色」的判据当时没覆盖没画过的全黑行（纯色深色的书签栏
就是这么漏过去的）。`probe_unified_surface.py` 现在除了比读回，还量屏幕像素：全黑
行为 0、深色主题条带亮度 <128、主窗口与设置窗口同位置色差 ≤12。运行中切换的当场
刷新另见 `harness/tools/probe_material_refresh.py` 与
`docs/14-material-feasibility.md` 的 2026-11-02 一节。

`harness/tools/probe_accent_color.py` 同步改判据：分区染色删除后，竖栏/
标题栏相对窗口底只剩 4% 统一色调（实测 +3/-1/-4），原 12%/16% 阈值不再
适用。`probe_material_settings.ps1` 增加「设置窗口必须跟随所选材质」断言。

## 四十二、书签图标跟随强调色（`host/bookmark_visuals.cc` + 书签数据侧，2026-11-01）

用户报「顶部和底部书签栏图标没有应用强调色」。读实际数据后定位到三层原因，
不是「染色比例算错」：

- `Profiles/Default/settings.json` 的强调色是 `#D98E73`，而 `bookmarks.json`
  里 8 条书签有 **6 条的 `IconColor` 仍是 `#88AEE0`**。旧版建书签时把**创建那一刻**
  的强调色烤进数据（`Bookmark.icon_color` 的默认值就是 `kDefaultAccentColor`），
  改强调色不会回头改这些值，所以这些图标永远停在出厂蓝。
- 这 6 条都没有 `IconText`，走**首字图标**——而首字图标根本不读 `IconColor`，
  三档颜色是写死的 `#E6EEFA`/`#B5CCE7`/`#315C8B`（旧版 `ColorfulIcons.BookmarkInitials`
  原值）。这才是屏幕上那一整排冷蓝灰块的直接来源。
- 内嵌书签栏的星标 / 加号用 `BasicText`，而竖栏书签段的两个固定行早就用
  `PrimaryNormal`（`sidebar_bookmarks.cc`），同一个动作在两处颜色不同。

### 改动

- **绘制端认「跟随」**：`ParseAccent` 里空值和 `#88AEE0` 都解析成
  `ui::Role(PrimaryNormal)`。不需要额外重画钩子——`ApplyAccentColor` 换色时已经
  对所有控件调 `update()`，绘制时读一次就是新色。
  取舍写在注释里：色板里的「晴空蓝」正好也是 `#88AEE0`，强调色不是它时这一档会
  被一起带成强调色；反过来保留字面默认蓝，代价是没挑过色的图标齐刷刷停在旧蓝。
- **首字图标按明度取三档**：保留强调色的色相与饱和度，明度换成从旧版那三档写死
  的蓝反推的 94% / 81% / 37%（深色 36% / 66% / 83%）。用 Qt 的整数量化 HSL 实测：
  默认强调色得到 `(231,239,249)/(179,203,235)/(39,87,149)`，旧版是
  `(230,238,250)/(181,204,231)/(49,92,139)`，最大差 10/255 —— 默认皮肤不变；
  `#D98E73` 下得到 `(249,236,231)/(234,193,180)/(148,67,40)`，即暖色块 + 深棕字。
- **数据端不再烤快照**：`Bookmark::icon_color` 默认改为空（`core/app_settings.h`）；
  收藏对话框去掉 `accent_color` 形参（`bookmark_add_dialog.{h,cc}` + `qt_main.cc`）；
  书签管理器 `BeginNew` / `BeginNewBookmark` 两处不再写强调色。
- **编辑入口能显式表达「跟随」**：文字图标色板加第一格「跟随强调色」（存空值，
  色块用当前强调色画，否则那一格是空白）；`FillEditor` 读入时把 `#88AEE0` 归一成
  空，下次保存就写清；右键「编辑书签」的颜色框留空即清除，标签与占位文案写明
  「留空 = 跟随强调色」。
- **工具图标统一**：内嵌书签栏的星标 / 加号、悬浮面板的 `kHeader` / `kAdd` 行改用
  `PrimaryNormal`，与竖栏一致；悬浮面板的展开箭头 `ChevronDown` 保持正文色。

### 验证

`harness/build_and_test.sh` 242 条单测全通过（`IconColor` 往返只断言显式值，默认值
改成空不影响）；`bash grancypher/host/build_qt.sh` 465 个编译单元通过，链接被运行中的
`grancypher_qt.exe` 挡住（`Permission denied`，与既往一致），换色后的视觉确认待实机截图。

## 四十三、运行中切明暗后下拉框的字变成空心（`ElaComboBoxPrivate.cpp`，2026-11-02）

用户报「浅色切深色或深色切浅色，应用后下拉菜单这边字体颜色不会立刻刷新」，重开设置
窗口才恢复。量下来的根因在控件自己的调色板，不在绘制代码：

- `ElaComboBox` 构造里 `setStyle(d->_comboBoxStyle)`。Qt 在 `setStyle()` 时会按**当时**
  的应用调色板重解析并把结果定成该控件的本地调色板（`WA_SetPalette`），之后换主题就
  传不进来了。`ElaComboBoxPrivate::onThemeChanged` 原来只刷 `lineEdit()`，而设置页的
  下拉框不可编辑 → 等于什么都没刷。
- Qt 画 ClearType 文字时的混色底色正是从这个本地调色板取的：底色停在旧主题、笔色是
  新主题，笔画中心被算成和背景同色，只剩一圈 1px 边缘——屏幕上就是「空心字」。灰度
  抗锯齿不走这条混色路径，所以只有子像素渲染的中文/拉丁字受影响。
- 像素实测（`harness/out/combo-text-*.png`、`_asciimap.txt`）：文字反差 158→46（切到
  深色）、178→54（切到浅色），高反差字形像素 602→9。`ElaText` 同屏不出问题，因为它
  自己给本地调色板赋过值——和用户只看到下拉框坏掉一致。
- 纠正一条早先的推断：**不是**「停在建窗那个主题」。建窗深色→切浅色→再切回深色，
  反差仍是 46，只要经历过任意一次切换就画坏。凡是拿画面做基准的探针，参照组一次都
  不能切，否则是拿坏画面比坏画面。

### 改动

`onThemeChanged` 里按当前主题把控件自己的 7 个角色重铺一遍（值取自 `ElaThemeColor`
颜色表，表在 emit 前就更新完，所以不依赖槽和 `qtPalette()` 的先后顺序），`lineEdit`
复用同一份。

### 同类排查

- `GRANCYPHER_DUMP_PALETTE=1`：设置对话框扫一遍所有挂着本地调色板的控件，按「类名 +
  Window/Base/Text」归组，只报和应用调色板对不上的（`settings_dialog.cc`，与
  `GRANCYPHER_DUMP_UI_TEXTS` 同类的排查开关）。
- 新增 `harness/tools/probe_theme_pixel_parity.py`：同一主题的「建窗就是它」和「运行中
  切到它」两张截图逐像素比对，差异染红出图（`parity-*-diff.png`），差异块坐标直接指向
  控件。页脚状态行两边天生不是一句话、被探针点过的「应用」按钮带着点击态，这两块按
  UIA 矩形挖掉；`probe_combo_rects.ps1` 补了 `[Console]::OutputEncoding`，否则子进程按
  UTF-8 解出来的是替换符，中文元素名匹配不上。
- 负对照：把 `q->setPalette(palette)` 注释掉重编，浅→深、深→浅两个方向各 0.084% 差异，
  差异块全部落在两个下拉框上；改回来后同为 0.000%。
- `probe_combo_text_theme.py`（绝对反差判据）8/8 通过。
