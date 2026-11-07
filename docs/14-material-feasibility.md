# 材质与跨平台可行性核查（2026-10-31）

初次核查范围是核对进度、阅读实际宿主/旧版实现、验证 Windows API 能力及提出实现路线。后续主窗口材质选择已接入启动配置和设置应用；最新状态见文末。材质强度已按旧版的表面 alpha 公式生效（亚克力那两档 Tint / Luminosity 没有公开接口，仍调不了），失焦保持按 2026-11-01 的决定不实现，跨平台仍未完成。

初次核查时重新运行 `harness/build_and_test.ps1`：252 条测试，0 失败。日志为 `harness/out/progress-audit-tests.log`。缓存、迁移、双栏、扩展、更新等探针的历史结果见 `13-parity-audit.md`；材质实验的新增验证与打包见文末。

## 初次核查时的代码状态

- `SurfaceMode` 已保存 Solid / Mica / Acrylic / MicaAlt，材质强度也已保存；未激活保持在重写版没有对应字段（旧版 `KeepBackdropWhenInactive`，见文末决定）。
- `settings_dialog.cc` 明确提示这些设置尚不生效；`ui_surface.h` 仍绘制不透明渐变，宿主没有 DWM / Composition 材质实现。
- CEF 使用 CHROME runtime + 原生子窗口，BrowserViewport 为不透明原生 QWidget。
- `qt_main.cc` 与 vendor 注释记录了本项目早先启用 Qt 分层透明窗口后 CEF 空白的问题。这是当前集成路径的实际故障，不能推广为“所有原生子窗口都不支持任何系统材质”。
- Qt、CEF 本身提供跨平台基础，但当前宿主直接依赖 windows.h / HWND，构建脚本固定 MinGW 与 Windows SDK，尚不能称为已具备 macOS / Linux 成品。

## Windows：原生三种材质有实现路径

Windows 11 Build 22621 起，公开 `DWMWA_SYSTEMBACKDROP_TYPE` 支持 MAINWINDOW（Mica）、TABBEDWINDOW（Mica Alt）、TRANSIENTWINDOW（Desktop Acrylic）。Windows App SDK 控制器路线支持范围不同，不应将该 DWM 门槛说成所有实现的最低版本。

本机 build 26300；在本轮创建并销毁的独立隐藏 HWND 上，三项 DwmSetWindowAttribute 均返回 S_OK，读回分别为 2 / 4 / 3。此结果只验证本机 API 接受请求，不证明 Qt + CEF 窗口已经显示材质。

优先验证保持 CEF 原生子窗口的不分层合成路线：系统材质处于窗口底层，外壳表面让出相应区域，游戏区保持不透明。需要验证 Qt backing store 是否覆盖材质、DWM 扩展区域、重绘及 DPI；调用 DWM 成功本身不足以通过验收。如该路径无法可靠组合，才考虑单独材质宿主 / Composition 表面等结构调整。

旧版还通过 Windows App SDK 的 MicaController / DesktopAcrylicController 和 SystemBackdropConfiguration 实现：

- Mica / MicaAlt 使用 Base / BaseAlt；
- 表面分窗口、竖栏、卡片设置 alpha；
- Acrylic TintOpacity = 0.72 × (1-strength)，LuminosityOpacity = 0.55 × (1-strength)；
- 焦点变化结合 KeepBackdropWhenInactive 更新 IsInputActive。

因此仅接 DWM 类型切换不能宣称全部复刻；强度、非激活保持、深浅主题、系统关闭透明/高对比度/省电回退也需接线与验证。现有 MinGW 构建接 Windows App SDK / C++/WinRT 还需单独验证工具链，不能直接假定旧版 C# 控制器可复用。

不建议为材质直接切 CEF OSR：当前 CHROME runtime 的窗口化扩展能力是已有成果，改用 windowless / ALLOY 会引入额外扩展、输入及绘制回归。

## 跨平台边界

| 平台 | 可实现效果 | 限制 |
| --- | --- | --- |
| Windows 11 | 原生 Mica / Mica Alt / Desktop Acrylic | 需解决宿主合成并验证旧版参数行为 |
| Windows 10 | 需另行评估模糊/合成或仿制回退 | 不可使用上述 Windows 11 DWM 接口承诺原生 Mica |
| macOS | NSVisualEffectView 的原生磨砂/背景融合；可做风格近似 | 不存在同一 Windows Mica 材质，不能承诺像素一致；需 Cocoa 适配与真机验收 |
| Linux | 在支持的合成器上请求背景模糊，例如 KWindowEffects | 需运行时探测桌面、显示协议及合成器能力；不能保证所有桌面生效 |
| 无系统材质能力 | 纯色，或明确标为模拟的渐变/纹理效果 | 渐变不是背景模糊；不能将模拟标为原生材质 |

Mica 主要融合壁纸与主题，并不是对后面其他应用窗口实时模糊；Acrylic 才具有背景磨砂透明特征。跨平台产品可以统一三种选择及强度语义，但底层应分别适配，明确实际生效模式与回退原因。

## 验收顺序

先对当前 Windows + Qt + CEF 实例验证三种材质与游戏共存，再补主窗口 / 设置窗口 / 浮动窗口、深浅主题、强度、失焦保持、系统回退、双视图、菜单、缩放/DPI、最小化恢复。跨平台随后处理原生句柄与构建适配，在对应系统运行同一清单。

## 官方依据

- [DWM_SYSTEMBACKDROP_TYPE](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwm_systembackdrop_type)
- [Mica / Mica Alt 的含义与平台范围](https://learn.microsoft.com/en-us/windows/apps/design/style/mica)
- [系统材质控制器与自定义参数](https://learn.microsoft.com/en-us/windows/apps/develop/ui/system-backdrops)
- [Qt QWidget 透明窗口](https://doc.qt.io/qt-6/qwidget.html#creating-translucent-windows)
- [Apple NSVisualEffectView](https://developer.apple.com/documentation/appkit/nsvisualeffectview)
- [KDE KWindowEffects 能力探测与背景模糊](https://api.kde.org/kwindoweffects.html)

## Windows 共存实验进展（2026-10-31）

实现 `host/native_backdrop_probe.h`，仅在 `GRANCYPHER_BACKDROP_PROBE` 为
`Mica / MicaAlt / Acrylic / Solid` 时启用，普通启动不改变表面和设置。
在 ElaWindow 创建后、首次 native handle 创建前设置 alpha 表面，保留原生
frame flags，通过 `DwmExtendFrameIntoClientArea` 与公开属性 38 选择背景。
根窗口清理 alpha，标题栏与竖栏让出背景；CEF 视口保持不透明。系统请求
失败或发现已分层/无框时恢复不透明绘制，不冒充已启用材质。

关键修正：Qt 6.8.3 的 Windows raster 实现在有原生框架时能以 BitBlt
提交 alpha backing store；只有透明且无原生框架等条件才走逐像素分层路径。
本项目 Ela 的 Windows 标题栏处理 NCCALCSIZE，但保留 Qt 原生框架标志，
所以此路线实测 `layered=0 framed=1 alpha=1`，CEF 没有空白。
依据：[Qt 6.8.3 backing store](https://github.com/qt/qtbase/blob/v6.8.3/src/plugins/platforms/windows/qwindowsbackingstore.cpp)
及 [Windows window 实现](https://github.com/qt/qtbase/blob/v6.8.3/src/plugins/platforms/windows/qwindowswindow.cpp)。

### 本轮已运行验证

- 最新实验外壳 `harness/out/grancypher_material_probe.exe` 编译/链接成功。
- `python harness/tools/probe_native_backdrop.py`：隔离 profile、本机 HTTP 页面，
  Solid → Mica → MicaAlt → Acrylic → Solid；逐项原生类型读回匹配，主窗口
  无 WS_EX_LAYERED；屏幕像素确认 CEF 的蓝色测试页仍显示。
- 输入通过 CDP Input.insertText 进入真实 CEF 输入框；窗口缩放、最小化/
  恢复、再次导航、正常退出码 0。
- 标题栏相对纯色的 RGB 平均差分别约为 Mica 3.43/6.12/6.47、MicaAlt
  13.89/16.77/16.98、Acrylic 33.99/37.13/37.13；切回纯色差值 0。
  这是不同系统背景实际输出的证据，不等于已验收模糊质量。
- `python harness/tools/probe_native_backdrop.py --baseline`：不启用实验的
  普通启动同样通过页面可见、输入、缩放、恢复、导航及正常关闭。
- 工具只抓隔离测试窗口，并检测遮挡；被其他应用覆盖时中止截图。受控红/蓝
  背景实验的前台请求没有成功，Acrylic 对背景的差值为 0，因此 **激活时的
  背景模糊效果仍未通过视觉验收**。保留 `--activate` 供空闲桌面请求前台
  复测，不强制接管其他应用的输入队列。
- 成功记录：`C:/Users/taki/AppData/Local/Temp/grancypher_backdrop_zwzxgv7y/result.json`
  （三种背景与受控背景检查）及 `grancypher_backdrop_8wl7bkfr/result.json`
  （默认路径）；实际输入截图见前者 `Mica-restored.png`。

### 初期实验尚未完成的内容（后续接线见文末）

尚未接入正式材质选择、旧版强度公式与未激活保持。只处理主标题栏/竖栏；
设置、书签管理、浮动地址栏等独立窗口未适配。深色主题、低于 100% 的整体
透明度、高对比度/省电/透明开关、多显示器/DPI、真实游戏硬件渲染与扩展回归
仍未验收。不能把本实验计为 J3/J4 全部完成。

打包工具的 `-MaterialProbe -BinaryName grancypher_material_probe.exe` 会追加
`launch-Mica.cmd / launch-MicaAlt.cmd / launch-Acrylic.cmd / launch-Solid.cmd`。
各入口使用包内 Data 的独立 profile，普通 `launch-preview.cmd` 不启用实验。

本轮验证包：`dist/Grancypher-Preview-20261031-114234.zip`。
打包目录中的实际可执行文件已用 `--binary <包目录>/grancypher_qt.exe --no-screen`
复测：三种类型切换、原生样式、CEF 页面、输入、缩放/恢复/导航与退出均通过；
这次部署复测没有抓屏，不增加视觉结论。日志见
`C:/Users/taki/AppData/Local/Temp/grancypher_backdrop_62k9rnq3/result.json`。

## 统一自绘边框与标题栏（2026-10-31）

针对材质版两侧/底部露出系统缩放条、标题栏清空底色后失去原有层次的问题：

- 主窗口设置 `GrancypherCustomFrame`；ElaAppBar 在 NCCALCSIZE 中将整个
  普通窗口交给客户端绘制，最大化时使用当前显示器的工作区。保留原生框架
  **样式标志**供 Qt 的非分层 alpha 提交使用，不显示系统标题栏或缩放条。
- 通过公开 DWM 属性请求隐藏系统描边、关闭系统圆角，保留 Skybound 自绘
  细边框。边框/圆角设置 HRESULT 记录到 `[frame]`；不假定这些属性都支持
  DwmGetWindowAttribute（本机查询描边属性返回不支持）。
- 为自绘缩放边缘补上随 DPI 的命中区域；CEF 内容区保留 1 DIP 细边框空间。
- 标题栏与竖栏保留原渐变和按钮，在材质模式下降低底色 alpha，避免完全
  清空底色后看起来像系统纯色栏。纯色与三种材质采用同一主窗口边框结构。

`harness/out/grancypher_material_chrome.exe` 构建成功。
`probe_native_backdrop.py --binary harness/out/grancypher_material_chrome.exe
--no-screen --check-frame` 与追加 `--baseline` 均通过：
客户端覆盖整个普通窗口（无 11px 原生侧条/底条）、DWM 设置成功、四边缩放
命中返回正确、最大化占用工作区、还原后几何正确、类型切换/CEF 输入/导航/
最小化恢复及退出码 0。
结果：`grancypher_backdrop_gfv98_m5` 与 `grancypher_backdrop_pf6sa90q` 临时目录。
这些命中测试使用窗口消息，不等于物理鼠标、多显示器和触控板验收。

同一外观实现还运行过带屏幕像素检查的完整探针，CEF 可见且三种材质的
标题栏输出仍有差异（`grancypher_backdrop_bzjc2gqj/result.json`）；切回纯色
差为 0。该次二进制未包含随后补充的 `[frame]` 状态日志，外观代码相同。
早期一次过早调用 PrintWindow 的截图没有抓到 CEF，不用作成功证据。

新版验证包：`dist/Grancypher-Preview-20261031-120118.zip`，继续提供三个
材质启动入口与纯色入口。激活 Acrylic 的实际背景模糊、完整强度/失焦策略、
其他独立窗口、跨平台等既有边界不因边框统一而视作完成。

## 用户截图暴露的回归：亮蓝标题栏与圆角丢失

用户后续截图证明上一轮的外观验收不充分：半透明自绘标题栏会透出 Windows
激活强调色，显得亮蓝；上一轮主动设置 DONOTROUND，确实移除了柔和圆角。
不能以窗口结构与操作测试通过，推断实际外观已经正确。

修正：

- 撤销 DONOTROUND，改用公开的 DWMWCP_ROUND；保留系统抗锯齿和阴影，
  不用硬边窗口 mask，也不引入逐像素分层窗口。
- Skybound 自绘边框使用匹配的 8 DIP 圆角；最大化时仍不绘制圆角边框。
- 原生 caption 明确使用外壳浅/深主题的中性色，避免 Windows 强调色透出。
  自绘标题栏增加底色覆盖率，保留柔和渐变。
- 全局观察普通窗口与对话框的显示、句柄创建及主题切换，应用相同的系统圆角
  和 caption 配色。胶囊地址栏、浮动书签及菜单保留各自已有的形状。
- 显式同步 DWM 深浅模式，修复深色外壳下竖栏底层仍为浅色材质的问题。

新增 `probe_native_backdrop.py --soft-chrome`，可选依赖 `windows-capture`：
它用 Windows Graphics Capture 按指定的隔离测试 HWND 捕获窗口，在窗口被
其他应用覆盖时也可验证，避免抓取其他应用或把失焦截图当成全部验收。
测试主动对该 HWND 注入 #0078D7 caption，再发送它自己的设置变更消息，
确认刷新后中性色恢复。主窗口截图显示 CEF 内容和真实抗锯齿圆角。

已运行的第一版视觉验证：三种材质、浅深两种主题均通过；极角 alpha 为
9 / 9 / 31 / 31（有微弱阴影，窗口内部 alpha=255），不再是实心方角。
浅色标题栏 RGB 均值约 245 / 249 / 248，深色约 31 / 50 / 62，均无亮蓝
强调色泄漏。证据在 `grancypher_backdrop_vitxbger`、`grancypher_backdrop_p07f881a`。
随后观察到深色竖栏底层配色仍偏亮，已补 DWM dark mode 同步，需以最终构建
的追加验证为准。

设置窗口也通过按 HWND 的捕获与四角 alpha 检查；截图
`harness/out/soft-chrome-settings.png`。该探针第一次关闭仅退出模态设置对话框，
主窗口仍在，随后单独向本探针的主窗口发送关闭并确认日志 `已退出`。
其运行目录为 `grancypher_soft_settings_j3ya463i`，未接触用户正在使用的实例。

最终构建 `harness/out/grancypher_soft_theme.exe` 已编译/链接成功，追加验证：

- `--binary harness/out/grancypher_soft_theme.exe --no-screen --check-frame
  --soft-chrome --dark`：三种材质的四角 alpha 为 19/20/64/64，内部 255；
  标题栏 RGB 31/50/62，竖栏系统背景也已匹配深色。类型切换、输入、导航、
  缩放命中、最大化工作区、恢复与正常退出均通过。
  证据：`grancypher_backdrop___dn61mv/result.json`。
- 实际打包目录的 `grancypher_qt.exe` 用相同参数（浅色）通过全部上述检查与
  三种材质的窗口捕获，四角 alpha 9/9/31/31，标题栏 RGB 245/249/248。
  证据：`grancypher_backdrop_vrt3kns0/result.json`。
- 浅/深色实测截图分别保存为 `harness/out/soft-chrome-light.png` 与
  `harness/out/soft-chrome-dark.png`，均直接来自指定 HWND 的系统捕获，未修图。
- 新包 `dist/Grancypher-Preview-20261031-122254.zip` 已核对可执行文件哈希，
  无测试 profile 或日志。材质完整复刻、真实游戏/GPU、实际焦点策略与跨平台的
  既有验收边界仍保留；本轮视觉验收针对圆角、caption 强调色和深浅协调。

## 标题栏/窗口边缘共用材质，并接通设置

用户指出上一版仍像 Solid 是正确的：固定 caption 中性色和高 alpha 的自绘
渐变实际上挡住了标题栏下的材质。仅把 native caption 样式位移除，也不能
完全阻止激活时的系统强调色绘制；实际操作设置窗口后曾再次捕获到亮蓝色。

最终方案：主窗口保留 Qt 的非 Frameless 标志和 WS_THICKFRAME 以支持
非分层 alpha；移除 native WS_CAPTION，并通过公开 DWMNCRP_DISABLED
关闭系统非客户区绘制，系统 client backdrop 单独保持启用。实际捕获验证
此组合仍有 Mica、圆角和 CEF 内容，不需要切换渲染模式。
依据：[DWM 非客户区绘制策略](https://learn.microsoft.com/en-us/windows/win32/api/dwmapi/ne-dwmapi-dwmncrenderingpolicy)
与 [Qt 6.8.3 的分层条件](https://github.com/qt/qtbase/blob/v6.8.3/src/plugins/platforms/windows/qwindowswindow.cpp)。

- 标题栏仅叠加 alpha 24→36 的弱渐变；边框线在材质模式下降低覆盖率。
  CEF 外侧保留 4 DIP 材质窄边，标题栏、四周和竖栏共享系统背景。
- 默认启动读取 SurfaceMode，设置「外观 → 材质 → 应用」直接调用控制器，
  不重建 CEF。还原配置也经过同一应用路径。
- 预览启动器选择初始 SurfaceMode，界面不再显示错误的 Solid 当前值。
  正常启动器恢复自己 profile 保存的材质。测试专用 WM_APP 开关仍只在
  指定预览环境变量时开放。
- 更新材质说明及四语言翻译；强度/未激活保持仍明确标为未生效。

验证中使用真实 UI Automation 打开材质下拉框、向本探针自己的弹出窗口发送
选项点击，并调用实际「应用」按钮；不向其他应用或桌面发送鼠标/键盘输入。
亚克力 → Mica Alt → Solid → Mica 均确认原生类型更新及 settings.json
保存一致，CEF 输入框中的文本完整保留。UIA SelectionItem 单独选择只高亮
列表行、不提交 QComboBox 的问题已在探针中处理，未据此误判程序故障。

捕获回归采用标题栏与其边缘材质之间的相对色差，允许 Mica 从失焦灰色向
壁纸色自然过渡，同时拒绝独立的蓝色 caption 覆盖。第一版绝对色差断言曾
误把正常激活过渡当成回归，已改为相对检查，并检查 native 非客户区绘制关闭。

最终构建：`harness/out/grancypher_material_integrated.exe`。
设置 UI 完整通过记录 `harness/out/material-integrated-settings.log`，运行目录
`grancypher_backdrop_fhxedz7o`；深色三种材质、与 Solid 的标题栏/窄边差异、
四角、缩放命中、最大化/恢复、输入/导航/退出均通过（`grancypher_backdrop_smm5oqzc`）。
普通 Solid 配置路径也通过（`grancypher_backdrop_30ojy8w0`）。
真实游戏硬件渲染、完整 Acrylic 活动背景质量、强度/失焦保持及其他窗口材质、
跨平台等边界仍不能据此宣称完成。

新包：`dist/Grancypher-Preview-20261031-124441.zip`。可运行普通
`launch-preview.cmd`，在设置中选择材质并应用。
打包目录中的真实可执行文件也通过浅色全部模式的材质表面差异与窗口回归，
记录 `harness/out/material-integrated-package-tests.log`、
`grancypher_backdrop_b6k5srsa/result.json`。ZIP 已核对可执行文件哈希和无用户数据。
主窗口实测图：`harness/out/material-title-edge-mica.png`、
`material-title-edge-mica-alt.png`、`material-title-edge-acrylic.png`。

## 跨窗口材质：主窗口 / 设置 / 书签管理器 / 关于 / 文字图标

材质切换不再只作用于主窗口。`EnsureShellBackdrop` 注册的每个外壳窗口
（`GrancypherShellWindow` / `GrancypherCustomFrame`）各自挂一个
`NativeBackdropProbe`，DWM 属性 38 按 `GrancypherSurfaceMode` 设置；
`MaterialActive(widget)` 只认窗口自己的 `GrancypherNativeBackdrop`，
材质被系统拒绝时退回不透明渐变，不会出现「窗口透明但没材质」的黑底。

统一结果：

- 主窗口与设置窗口在 Solid / Mica / MicaAlt / Acrylic × 浅 / 深 8 组中，
  DWM 类型读回一致（1/2/4/3），`probe_unified_surface.py` 断言两者相等；
  读回相等不等于画面对——见 2026-11-02 一节，该探针现在同时量表面像素；
- 书签管理器、关于窗口、文字图标对话框同样跟随当前材质（读回 1/2），
  截图见 `harness/out/unified-extra-*`；
- 材质模式下窗口表面只保留 `LayerAlpha` 一层主题色，标题栏 / 竖栏 /
  页面 / 页脚 / 列表 / 编辑区取样同色（Mica 浅 243，深 32），不再出现
  「标题栏有材质、内容区被不透明控件挡住」的半材质状态；
  这一条当时只在「建窗时就带材质」的窗口上量到，运行中改材质仍然画旧表面。
- 卡片用 kCard alpha 浮在表面之上；纯色模式仍由 `PaintCard` 的
  Skybound surface 画不透明卡片。两种模式同一套代码，不靠开关分支布局。

边界（本轮）：跨平台原生材质不在范围。材质强度与失焦保持的后续处理见下一节。

## 2026-11-01：layered=1 归因、亚克力 alpha 下调、失焦保持决定

诊断日志点名（`native_backdrop_probe.h` 的 `[material]` 行新增窗口类名/
objectName、窗口标题、`alpha`（表面带 alpha 通道）与 `opa`（整体不透明度））。
之前只能看到 `mode=3 active=0 layered=1`，分不清是哪扇窗口被拒；现在每行都能
对应到 ElaWindow / ElaDialog / QWidget 网页弹窗。

用隔离 profile 把 `WindowOpacity` 设成 0.9 复现出同一条失败行：

```
[material] hwnd=0x16007a ElaWindow title=Grancypher mode=3 active=0 layered=1
           framed=1 alpha=1 opa=0.90 hr=0x80004001
```

结论：此前记录里的 14 条 `layered=1` 全部来自「窗口不透明度 < 100%」——Qt 把
窗口变成分层窗口，DWM 就拒绝挂材质，不是某扇窗口的画法 bug。同一实例把不透明度
回到 100% 后，主窗口、设置、书签管理器、网页弹窗都是 `active=1`。设置页的
「窗口不透明度」说明据此写明这个代价。

亚克力表面层 alpha 从旧版的 18 / 75 / 145 下调到 10 / 40 / 96（`ui_surface.h`
`LayerAlpha`）。原因是两条路线不等价：旧版走 Windows App SDK 控制器，强度 100%
时 `TintOpacity = 0.72*(1-strength) = 0`，即由控制器自己不带着色；公开 DWM 属性
只能选材质类型，调不了它自带的默认着色，那层着色已经在吃透明度。照抄旧版数字
再叠一层，磨砂会被压平到和 Skybound 看不出差别。Mica / MicaAlt 仍按旧版
0 / 40 / 165。强度缩放公式不变（`255 - (255 - base) * strength`）。

失焦保持（J4，旧版 `KeepBackdropWhenInactive`）决定不做：公开 DWM 属性路线没有
「失焦仍保持材质」的开关，要靠 WinRT `SystemBackdropConfiguration.IsInputActive`，
需要为材质这一项引入 C++/WinRT 工具链，收益只是窗口失焦时不退回灰色。重写版
从来没有这个设置字段，本轮只把旧版遗留的四语言词条（设置项标题与其说明）删掉，
并把「材质」「材质强度」「窗口不透明度」三行说明的译文补齐成当前生效语义。

## 2026-11-02：运行中改材质不刷新（DWM 只在建背景时读一次属性）

用户报的三条：Skybound 深色下书签栏发黑、Mica 深色下整个外壳偏亮、以及「要保存
设置、关掉设置窗口再打开才刷新外观」。三条都是量出来的，不是猜的。

**偏亮这条的根因**：`DwmGetWindowAttribute` 读回的 38 会跟着新值变，但 DWM 只在
**创建那块背景时**采一次 38（和 20 深浅模式），运行中 `DwmSetWindowAttribute`
改的是属性，不是画面。所以深色 Mica 的实际表面仍然停在浅色建窗时的那块
(243,243,243)，读回却写着 Mica——之前所有断言只对比读回值，正好瞎在这一格。
重开设置窗口之所以能刷出来，是因为那一下让 DWM 重新建了背景。

修法：`RebuildDwmBackdrop` 在运行中把材质/深浅真的换上去——给窗口样式加上
`WS_CAPTION` 再摘掉，配 `SWP_FRAMECHANGED`，强制 DWM 重建背景。Ela 的
`WM_NCCALCSIZE` 对 `GrancypherCustomFrame` 返回「客户区 == 整窗矩形」，所以这个
来回不会改变客户区大小，实测切换前后 `rect` 不变、最大化仍等于工作区
`(0,0,2560,1368)`、样式位不残留。`Apply()` 用 `(mode, dark)` 组合键决定要不要
重建：首帧不重建（建窗挂的材质本来就对，白白闪一下边框），按下「应用」但值没变
不重建，重建自己触发的 `WM_STYLECHANGED` 回流也不重建；纯色不重建（表面是 Qt
自己铺的）。`[material]` 行新增 `rebuild=` 字段，一次切换恰好两行（主窗口 +
设置窗口）。

**书签栏发黑这条的根因**：`bookmark_bar.cc` 构造时声明了
`WA_OpaquePaintEvent`（「每个像素都归我」），但 `paintEvent` 故意不铺底色，于是
那一条从来没被写过，纯色深色下量到 (0,0,0)，而标题栏是 (29,49,63)。去掉这个属性
后与标题栏 / 竖栏同色，也和 NavRail 的做法一致。其余带 opaque / 无背景标记的控件
一起扫过，没有同类缺陷。

验证补上的缺口：

- `probe_unified_surface.py` 除了对比 38 读回，现在直接量屏幕像素——全黑行数必须
  为 0，深色主题的条带主色亮度必须 <128，主窗口与设置窗口同一位置色差 ≤12。
  8 组 × 浅/深 + 书签管理器 / 关于 / 文字图标全部通过
  （`harness/out/unified-surface-pixels.log`）：Solid 浅 (234,241,245)、Solid 深
  (29,49,63)、Mica 浅 (243,243,243) / 深 (32,32,32)、亚克力深 (84,84,84)
  （设置窗口 (82,83,83)）、MicaAlt 深 (32,32,32)。
- 新增 `harness/tools/probe_material_refresh.py`（配
  `harness/tools/probe_appearance_choice.ps1`）：建窗固定一种材质，用 UIA 展开
  材质 / 明暗下拉、点自己弹出的列表项、再点「应用」，全程只操作本探针创建的
  「设置」窗口，然后在**不重开窗口**的前提下量主窗口和设置窗口的表面，和「建窗
  就是该材质」的参考基准逐色对比。主窗口 5 个切换用例全部与基准差 0
  （`harness/out/material-refresh-full.log`），产物
  `harness/out/material-refresh-*.png`。
- 书签栏 Top / Bottom / Floating 三种模式的表面都单独量过：Bottom 模式条带
  (28,48,61) 与标题栏同色，Floating 无脏行。

顺手挖出来的一条测量学：材质表面的**绝对色**吃「窗口背后此刻是什么」。首轮
全量跑里「设置窗口跟着换材质」有两例报 (129,130,130) / (25,4,0)，看着像没刷新；
用屏幕 DC（`capture_window.py`，桌面合成后的真值）对同一块条带复量，并把设置
窗口置顶后 WGC 与屏幕完全一致 (82,83,83)，同两个用例重跑也回到 (82,83,83) /
(32,32,32)——差的是背景，不是刷新。所以那条判据改成与环境无关的三件事：读回
等于所选材质、主窗口与设置窗口深浅同一档、色差只打印不断言；主窗口对基准的逐色
相等仍然照旧严格（它每轮都在同一块桌面上）。`RebuildDwmBackdrop` 里第二次写
样式改为按**当前**样式摘 `WS_CAPTION`，不再回写第一次的快照：加样式位会让 Qt /
Ela 在 `WM_STYLECHANGED` 里自己动窗口样式，拿旧快照回写会抹掉它们刚设的位。

换主题的当场刷新还漏了一类不在 DWM 上的：下拉框的文字在切完明暗后画成空心，细节与
负对照见 `docs/10-rewrite-status.md` 第四十三节。测量学上值得记两条——Qt 画 ClearType
时的混色底色取自**控件自己的**调色板，所以「表面颜色对、字却空了」是可能同时成立的；
以及只要经历过一次明暗切换就画坏（切回原档也不恢复），所以画面比对的参照组必须一次
都不切，否则是拿坏画面比坏画面。`harness/tools/probe_theme_pixel_parity.py` 就是照这
条建的：同主题「建出来的」vs「切出来的」逐像素，负对照 0.084%、修好后 0.000%。

遗留（本轮不修，先记录）：探针关闭进程时偶发 `0xc0000005`，日志停在
`[cef] 游戏窗口静音已记录：关（browser 还没建，建好后应用）` 之后；用改动前的
`grancypher_qt.exe` 做 A/B 同样复现，与材质无关，探针把它打印成 note 而不是失败。
