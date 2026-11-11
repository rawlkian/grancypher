# 旧版功能复刻复核（2026-10-31）

目标仍为 v0.5.6 全功能对齐；当前不能标记为全部完成。
旧版只读副本：`D:/GrancypherToolchain/legacy-reference`。

## 本轮推进

- 恢复 Qt 6.8.3（含 private headers）、MinGW 13.1 与官方 CEF 156 SDK（长度/SHA-1 校验通过）。
- 从当前源码用 MinGW 重编测试，182 条全部通过，含两条宿主日志测试。
- 日志开关启动恢复、设置即时生效、还原配置后更新状态；CDP 失败和脚本错误保留。
- 双视图副窗格独立 CDP、导航后应用滚动条设置、提升时转移会话并更新 handler 角色。
- 录入重复快捷键时提示并恢复原手势；补齐四语言提示。
- wrapper 构建移除仓库外证书校验桩依赖，改为原 CEF 实现加 MinGW 声明适配。
- 完整 Qt 外壳编译/链接通过；wrapper 181 个常规单元及原证书校验单元构建通过。
- 修复运行时部署：比较实际内容后更新 DLL；补 `Resources/` 中 ICU、pak 与 locales 的部署。
  旧输出目录的损坏 libcef.dll 曾导致 0xC000012F，不匹配的 ICU 曾导致 0x80000003；修复后启动通过。
- `python harness/tools/probe_split_promotion.py` 通过：隔离 LOCALAPPDATA，创建双视图→关闭左侧→
  提升右侧→CDP 导航→刷新→关闭，退出码 0。日志确认提升后的两次导航均走主窗格 handler。
  实测日志：`C:/Users/taki/AppData/Local/Temp/grancypher_split_promotion_xrude77e/grancypher_host.log`。
- A12 双侧自适应补齐：两个 `PageBridge` 都上报尺寸，`GameFitController` 按旧版
  `FitWindowToGameContent` 语义做 650ms 防抖 + 200ms 复测，窗口宽度取两栏差值之和、
  分隔条按每栏差值分别修正。`python harness/tools/probe_dual_pane_fit.py` 通过：
  假游戏页两栏均报 `内容 481 / 视口 428`，窗口 900→1006，分屏 481/481，CEF 子窗口
  按 150% DPI 实测 722/722。顺带修复主视口在内核创建前缩进分屏时尺寸缓存不更新的问题。
- 托管静态资源缓存 I1–I8 完成：旧版目录 / sidecar 兼容，准入、Range、
  内存 SLRU、页面学习与预取、依赖解析、后台下载、体检、版本清理全部接线；
  数据页统计与管理操作可用。`python harness/tools/probe_managed_cache.py`
  用回环 HTTPS 验证「首次写入 → 二次命中」；树外单测 239 条全过。
  探针同时抓到关机统计不落盘的问题（`started_` 清得太早），已修复。
- K 安装版更新分支用本地 stub Setup 走通：宿主判定 `（安装版）`、脚本以
  `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /DIR="<含空格沙盒>"` 安装、
  校验退出码与替换结果，最后带原 profile 重启；`probe_update_setup_branch.py`
  连续两次通过。
- E5 迁移故障注入：独占源文件让复制返回共享冲突，配置 Move 与缓存复制各一条
  单测验证「失败保留待办、解锁后从标记续做」；树外测试增至 252 条全过。
- 本机仍记录 GPU 子进程崩溃与回退；本轮不宣称真实游戏硬件渲染通过。
- 日志开关的文件行为已由两条测试验证；设置页四语言 GUI 已由
  `probe_language_ui.py` 自动验收（英文除语言自称外无汉字）；快捷键冲突
  提示、原生菜单与弹窗的四语言仍待逐项点击验收。

## 已确认仍需处理或验收的差距

| 范围 | 下一步 |
| --- | --- |
| A12 双视图 | 双侧自动测量/适配已对齐（两栏差值求和、成对复测、分屏逐栏修正），`probe_dual_pane_fit.py` 通过；分隔条拖动已由 `probe_splitter_drag.py` 以宿主窗口消息回归（左栏 722→543、右栏 722→900 物理像素，防抖窗口后不回弹）；物理鼠标/触控板与真实多显示器仍待验收；主侧关闭提升及后续导航/刷新/退出已通过 |
| D6 快捷键 | 已统一重复手势、系统保留键、老板键无修饰键/鼠标限制，并接入录入、动作切换和配置还原；已增加未知键名检查；完整 UI 交互验收仍待补齐 |
| E7 登录态 | 不能由 settings/bookmarks 迁移成功推断 WebView2 Cookie 加密数据可供 CEF 直接使用；需真实账户迁移验收 |
| F 扩展 | `tabs` / `windows` 语义已在真实外壳复核（CHROME runtime 返回真实 tab / 窗口，`probe_extension_window_model.py`）；扩展加载、popup、侧栏、角标已有探针；太郎与真实第三方扩展的端到端验收仍缺测试资产（本机没有 `D:\ProgramDesign\Chrome-Extension-Tarou`），需在有扩展的机器上补跑 |
| F8 书签 | 已恢复：宿主启动时把 `BookmarkStore` 写成 `<profile>/Default/Bookmarks` 原生镜像（三个根齐全、层级/顺序/中文标题保留），扩展调用原生 `chrome.bookmarks`；`probe_native_bookmarks.py` 验证 getTree/search/get。镜像只在启动时写，本次运行内新增/删除的书签要重启才对扩展可见；该边界已写进书签管理器顶部提示（四语言），截图 `f8_bookmark_manager_hint.png` 核对 |
| I2–I8 缓存 | 已实现并经 `probe_managed_cache.py` 验证写入/复用；预取与依赖预取尚缺真实游戏长跑收益数据，媒体下载 24 小时重试间隔未实测 |
| E5 缓存目录 | 已接线：`CacheDirectory` 同时驱动 `--disk-cache-dir` 与 `<缓存目录>/ManagedResources`，默认所有配置共用；设置页可改 / 恢复默认，迁移走「三选框 + 辅助进程 + 启动续跑」，`probe_cache_directory.py` 三阶段通过；`probe_cache_migration_faults.py` 已注入 ACL 拒绝、半成品目标续做、复制中途被杀、QFileDialog 打开/取消四种场景并全部通过；磁盘满因无法制造受控配额仍未实测，但复制失败共用同一保留待办路径 |
| J3/J4 材质 | Windows 主窗口已接通 SurfaceMode 启动恢复和设置应用；标题栏、4 DIP 四周窄边与竖栏共享材质，保留圆角/自绘按钮，实际 UI 切换四种模式与保存通过，CEF 内容不重载；设置、书签管理器、关于、网页弹窗已共用同一套材质，材质强度按旧版表面 alpha 公式生效；失焦保持（J4）按 2026-11-01 的决定不实现；完整 Acrylic 活动背景质量与跨平台仍未完成，见 `14-material-feasibility.md` |
| L1/L2 日志 | 已复刻 Logs/app-yyyyMMdd.log、debug.enabled 标记与 Logs/debug.log（含 PID/ISO 时间），菜单开关跨重启；设置页四语言已由 `probe_language_ui.py` 验收，原生菜单/弹窗的语言仍未逐项点击 |
| L3 环境检查 | 四目标 DNS/TCP/HTTPS 异步检测、活动网卡 / DNS 服务器枚举与报告写入均已恢复；CEF 专用代理链路已用 `probe_cef_proxy.py` 实测（手动/PAC），UA 模式已用 `probe_cef_user_agent.py` 实测 |
| K 更新 | Setup 分支已由 `probe_update_setup_branch.py` 走通（安装版判定、静默参数 `/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /SP- /DIR="…"`、退出码、同配置重启）；真实 GitHub 发布源已由 `probe_update_check_live.py` 实网请求，确认「已是最新（当前 0.5.6）」且 API tag 为 `v0.5.6`；「发现新版本 / 下载」分支仍靠本地 fixture 与安装版 stub 覆盖 |
| A/B/C/G/J 交互 | 真实物理输入、多显示器/DPI、真实 HTTPS 脚本依赖、四语言菜单与弹窗仍需回归 |

旧版 A6 的 `ToggleFullScreen()` 实际调用 presenter.Maximize()/Restore()；
不能因新版没有 `showFullScreen()` 就认定缺功能。新版标题栏最大化需按此语义验收。


## 快捷键策略补齐（D6）

`ValidateShortcutBindings` 在 core 实现，沿用旧版三条策略：规范化后手势唯一、
拒绝 Alt+Tab / LeftWindows / RightWindows、老板键要求带修饰键的键盘手势。
普通功能仍允许鼠标手势，空白新增行不算冲突。

设置页在录入手势和切换动作时先验证候选项，失败恢复原控件值；
配置备份还原在应用任何设置前验证整组有效绑定，失败返回原配置。
四条新增单测覆盖别名/大小写冲突、保留键、老板键限制及备份拒绝。
测试共 182 条全过。本轮已增加未知键名检查及测试；完整图形交互验收仍未完成。


## 当前预览包

另有材质预览包 `dist/Grancypher-Preview-20261031-124441.zip`，提供 Mica /
MicaAlt / Acrylic / Solid 四个独立启动入口；这是 Windows 主窗口共存验证版，
不代表正式材质功能已完成。验证边界见 `14-material-feasibility.md` 文末。
本版已统一主窗口的自绘标题栏/渐变/细描边，去除露出的原生侧条和底条，
四边命中、最大化工作区与恢复、CEF 输入/导航/退出已回归。
后续用户截图暴露的亮蓝标题栏、圆角丢失已修正：恢复系统抗锯齿圆角与匹配
自绘轮廓，caption 显式跟随外壳配色，DWM 材质同步深浅模式。三种材质在
浅/深主题下均已用按 HWND 的实际系统捕获验收四角与配色；设置窗口圆角也
已实测。详见 `14-material-feasibility.md` 最新记录，不能沿用旧版“直角”结论。

`dist/Grancypher-Preview-20261031-011722.zip`，约 221 MB。
使用 `harness/tools/package_preview.ps1` 仅收集运行时文件，再压缩。
包中无开发日志、测试配置或用户账户数据；`launch-preview.cmd` 将 LOCALAPPDATA
限定在包内 Data 目录。

新包已用隔离 LOCALAPPDATA 从打包目录启动：主框架加载完成、正常关闭退出码 0。
更早一次真实 GBF 进入页面与设置窗口的截图见 `harness/out/current-preview-main.png`
与 `harness/out/current-preview.png`。这不等于已验证登录态、战斗、扩展或硬件加速。


## L3 网络检查补齐

新增 `host/network_diagnostics.*`，四个旧版目标各检测 DNS、直连 TCP 和 HEAD。
DNS/TCP 不走代理；HTTPS 显式使用系统代理工厂，与 CEF 配置隔离，不调整全局代理。
保持 TLS 证书验证，不跟随重定向；2xx/3xx 为 PASS，4xx/5xx/连接失败/超时为 WARN。
每阶段超时 8 秒；DNS 失败/超时明确写入 TCP 跳过。设置页运行期间仅禁用生成按钮，
关闭设置页取消任务；生成使用设置快照，不持有可失效的设置指针。
报告不写请求头、代理 URL/凭据或原始网络错误字符串。

验证：182 条 core/日志测试全过；完整 Qt 构建通过。
本地 Qt HTTP 服务器覆盖 HEAD 200、404、超时、事件循环响应和 owner 销毁取消。
`harness/tools/test_network_diagnostics.ps1` 可复测；加 `-Live` 检查真实目标。
本机真实四目标共 12 项均 PASS；UI Automation 实际点击生成按钮，TXT/JSON 落盘，
JSON 包含全部 12 项，ExitCode=0。报告在
`C:/Users/taki/AppData/Local/Temp/Grancypher-Diagnostics/Grancypher-Diagnostics-20261030-233409-604.json`。
诊断页截图 `harness/out/diagnostics-network.png`。测试配置已正常退出，原预览包不受影响。

### 活动网卡与 DNS 服务器（2026-10-31）

新增 `host/network_config_win.*`，用 `GetAdaptersAddresses` 取代旧脚本的
`Get-NetAdapter` / `Get-DnsClientServerAddress`：活动网卡取非回环、非隧道、
`IfOperStatusUp` 的适配器，写 `描述 / 速率`；DNS 取所有适配器的服务器地址，
IPv4/IPv6 转文本、IPv6 补 scope、去重后用 `, ` 连接；失败只产出一条 WARN。
本机输出 `Rust Wintun Tunnel Tunnel / 100 Gbps; Intel(R) Wireless-AC 9462 #2 /
433.3 Mbps` 与 `fec0:0:0:ffff::1%1, …, 192.168.31.1`；UIA 生成的真实报告
（`Grancypher-Diagnostics-20261031-061701-738.txt`）第 22–23 行即这两项，
退出码仍为 0。速率文本由 5 条树外单测固定，树外共 199 条全过。

### 内核开关投递（2026-10-31）

L3 代理链路验证时发现 `AppendSwitch("名字=值")` 只生成名为 `名字=值` 的布尔
开关，Chromium 的 `HasSwitch(名字)` 读不到，手动代理 / PAC / UA / 图形后端 /
语言全部静默失效；「直接」模式的无值 `--no-proxy-server` 因此一直正常。宿主的
`OnBeforeCommandLineProcessing` 已改为按第一个 `=` 拆分并调用
`AppendSwitchWithValue`。`--disable-features` 是 CEF 156 的已知崩溃点
（拆分后在 `CreateBrowser` 阶段 `0xC0000005`），保留整串追加，等价于空操作。

验证：`probe_cef_proxy.py` 在本机回环代理上看到手动模式与 PAC 模式的
`CONNECT game.granbluefantasy.jp:443`；`probe_cef_user_agent.py` 经 CDP
确认 AndroidChrome / IosSafari 的 `navigator.userAgent` 与 Default 原生值。
199 条单测、双视图 / 分屏提升探针与 UIA 环境报告生成均通过。


## 地址栏、页面语言/滚动条、菜单外观

- 地址栏改为透明圆角胶囊，仅 QLineEdit 与强调色圆形跳转按钮。
  旧导航/隐藏输入框配置不再恢复这些控件；旧宽度仍读取但限制到视口宽度减两侧留白。
  原尺寸显隐、窗口透明度、移动与缩放跟随保留。
- CEF locale / lang / accept-language 按 AppLanguage 映射 zh-CN、zh-TW、en-US、ja。
  切换应用语言即时翻译外壳，CEF 语言重启后生效，设置提示已说明。
- 当时页面 document-start 注入细圆角滚动条；此方案仍占页面宽度，
  已由下文「原生悬浮滚动条修正」替换。
- 系统菜单与两个子菜单采用轻边框 QMenu，取消 ElaMenu 额外偏移和图像滑入；
  按钮顶部对齐、向竖栏内侧展开，按菜单实际大小夹到主窗口内，屏幕边缘由 Qt 处理。
- 当前 185 条测试通过，最新外壳构建为 `harness/out/grancypher_polished.exe`。
  UIA 确认地址栏只有一个按钮（跳转）；620/300/460 宽窗口下地址栏均在游戏视口内。
  CDP 实测 navigator.language=zh-CN、页面 scrollbar 宽度 8px。
  独立进程验证菜单边界并截图：`harness/out/menu-polished-only.png`。
  当前干净预览包：`dist/Grancypher-Preview-20261031-000744.zip`。


## L1/L2 日志路径与 Debug 模式

- 日志落盘对齐旧版 `DebugLogService` / `RuntimeLogService`：
  * `grancypher_host.log` 仅在用户开启运行日志或 Debug 时写在程序当前目录；关闭日志时不创建文件、不构造日志消息，CEF 内核日志同时禁用（初始化时应用）；
  * `<profile>/Logs/app-yyyyMMdd.log` 在「记录程序运行日志」开启时写入；
  * `<profile>/Logs/debug.log` 在 profile 下存在 `debug.enabled` 时写入，
    每行带 `[PID n]` 与 ISO 8601 本地时间（含时区偏移）。
- 竖栏菜单新增「开启/关闭 Debug 模式」：开启写标记与启用记录，关闭先写停用记录
  再删标记，并提供「打开文件 / 打开所在文件夹」。菜单文字随标记状态刷新，
  四语文案复用旧版目录。
- 设置页诊断区改为旧版措辞「记录程序运行日志」；「打开日志目录」指向
  profile 的 `Logs`，环境报告的日志路径也改为当天运行日志。
- 测试：5 条宿主日志单测覆盖开关门控、按天文件名、标记跨重启、debug.log
  行格式与关闭后停止写入；core/宿主合计 185 条全过。
- 实测 `harness/tools/probe_logs.py`（隔离 LOCALAPPDATA）：
  运行日志与 debug.log 同时出现、时间戳格式正确；同一 profile 二次启动
  debug.log 追加另一 PID；菜单动作开启 Debug 模式后标记与启用记录落盘；
  关闭运行日志且无标记的配置不产生任何 Logs 文件。退出均走正常关闭。

## 原生悬浮滚动条修正（2026-10-31）

- 旧版 `BrowserEnvironmentService` 使用 WebView2 `FluentOverlay`；
  重写版移除 `grancypher-page-scrollbars` 自定义宽度/轨道样式，启用
  Chromium `OverlayScrollbar`。显示时由内核绘制悬浮细条，无背景轨道，不占布局宽度。
- 「隐藏页面滚动条」此前漏接即时设置回调和设置应用回调；现已接入，取消设置恢复原值。
- 本机 CEF 156 的 `Emulation.setScrollbarsHidden` 返回成功但仍绘制悬浮条，
  外部 CDP 和进程内 CDP 都能重现。因此保留内核命令并增加仅隐藏时生效的
  `scrollbar-width:none` / `::-webkit-scrollbar{display:none}` 兜底；
  不改 `overflow`，显示时删除该样式。两窗格、所有框架 document-start 和运行时同步状态。
- 回归探针 `harness/tools/probe_page_scrollbars.py` 使用隔离配置、真实设置对话框、
  自有测试进程窗口的 Windows Graphics Capture，检查即时显隐、保存、取消、导航及滚轮滚动。

## 首次启动闪退诊断（2026-10-31）

- Windows 事件记录确认预览包主进程发生 `0xc0000374`（堆损坏），故障模块为 ntdll。
  这与日志中 GPU 子进程 `0x80000003` 的失败/软件回退是两种不同异常。
- 原包普通启动、关闭本地缓存、关闭自动适配各 45 秒，以及不预置任何设置的首次启动
  60 秒均正常退出；尚未复现用户的主进程堆损坏，不能据此排除缓存或适配等原因。
- 新增 CEF `crash_reporter.cfg` 和本地转储路径，启动器保存到包内
  `Data/Grancypher/CrashReports`，没有配置上传地址。
- `probe_crash_capture.py` 仅对探针自己创建的进程触发合成 `0xc0000374`，
  已验证生成转储中的主进程 PID 和异常码均匹配。此验证只证明捕获链路有效，
  **不代表真实闪退的根因已修复**。
