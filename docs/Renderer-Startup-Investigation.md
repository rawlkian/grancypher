# v0.4.13 启动渲染进程退出调查

2026-10-18：用户反馈多位用户启动后立刻黑屏，上一版本无此问题。
截图环境检查全部通过，WebView2 Runtime 已安装155.0.4283.62；安装器
显示已安装不能解释 RenderProcessExited。优先作为疑似版本回归调查，
但尚无受影响机器的 Reason、ExitCode、转储或同环境开关测试结果。

## 本地检查

- 使用缓存中的真实 RequireJS 2.1.17、jQuery 2.0.3、util/touch 与当前
  边界修正运行隔离 WebView2 测试，导航与90个输入位置均通过。
  这不覆盖在线完整启动流程、用户插件或驱动，不能据此排除回归。
- 新增 ProcessFailed 详情日志：原因、十进制/十六进制退出码、Runtime、
  崩溃报告目录、程序版本/构建标识、系统/架构、图形后端及地图修正开关。
  无需 Debug；读取失效原生对象时逐项容错。不记录 URL 查询、Cookie 或账户资料。
- 隔离 WinUI 测试主动崩溃自己的 about:blank 渲染器，验证日志与提示，
  并验证手动 Reload 可恢复。此人为崩溃只验证诊断能力，不是用户问题的复现。

## 对照测试包

`GRANCYPHER_DISABLE_MAP_INPUT_FIX=1` 只在当前进程内跳过地图修正注册，
不改变设置文件。默认行为保持开启。真实 WinUI 测试验证开、关两种文档
创建路径与崩溃详情记录均通过。

本地诊断包 `0.4.13-render-diagnostics.1` 包含 A-Normal.cmd 与
B-Without-Map-Fix.cmd；测试前须完全退出已有窗口，再用同一配置分别启动。
两种启动方式仅在地图修正是否注册这一点上不同；均包含新增诊断记录。

若 A 稳定失败、B 稳定正常，优先锁定新兼容接入；若 A/B 都失败，仍需
进一步对比正式旧版和故障日志，不能据此排除其他版本相关因素。

## 受影响用户的 A/B 日志

用户提供 app-20261018.log：10:20:47 的 A 为 mapInputBoundaryFixEnabled=True，
10:21:03 的 B 为 False，且存在明确的 process-local override 日志，确认
B确实跳过注册。两次均为 RenderProcessExited / Crashed，退出码
-1073741819（0xC0000005，访问冲突）；Runtime=155.0.4283.62，X64，
Windows build26300，graphicsBackend=Default，页面缩放1。

这排除了“只有地图修正开启才会崩溃”的假设，尚不能排除其他版本相关
因素或同一配置下的运行时/插件兼容问题。A 的后续0x8007139F来自渲染器
退出后再次尝试测量页面，是后续失败，不应倒置为原始崩溃原因。

两次均记录 Extension ready: Tarou 3.7.1, enabled=True。
ExtensionService 明确保留太郎独立于 ChromeExtensionsEnabled 的启用
规则，因此 extensionsEnabled=False 不是完全禁用插件。下一步应单独
禁用太郎后完全重启作对照，并保留故障时间对应的 Crashpad .dmp，
以故障模块和调用栈继续定位；不能仅凭太郎已加载就认定其为根因。

## 清理后暂时恢复、重启复发

用户确认不是太郎问题，并反馈“缓存全删后能暂时运行，重启又黑屏”。
清理范围为“全都删了”，因此这次对照没有分离托管 GBF 资源缓存、
WebView2 HTTP/脚本缓存、GPU 缓存和其他持久化状态，不能断言某一种
缓存已损坏。优先调查运行时重新生成并在后续启动复用的状态。

现有 GBF 静态资源缓存设置在重启后生效：关闭时不注册托管资源缓存，
并禁用 WebView2 HTTP 缓存且在每次进程初始化清理 DiskCache/CacheStorage。
下一步可在清理后能运行时关闭此设置，保存后完全退出，并连续启动两次。
若不再复发，进一步拆分托管资源命中与 WebView2 缓存路径；若仍复发，
继续检查不在该设置控制范围内的运行时持久化数据及原生崩溃转储。
关闭该设置的对照不能单独证明是托管资源缓存的实现错误。

## 正式版本对照与跨进程验证

对正式 v0.4.12/v0.4.13 两个免安装 ZIP 逐文件比较，文件列表相同，
仅 Grancypher.dll、Grancypher.exe、Grancypher.deps.json 不同。
deps.json 的变化只有 Grancypher 项目的版本号0.4.12→0.4.13；所有依赖
DLL、runtimeconfig、WinUI资源均逐字节相同。源码生产逻辑仅新增
GameInputBoundaryScript 及文档创建注册，缓存、图形参数和插件逻辑未改。
不能将其归因为这次发布升级了 WebView2 SDK 或改变了缓存读写代码。

新增启动脚本在100%缩放时也会注册，并通过 accessor/Proxy 接入全局
AMD define，直到命名 util/touch factory 获得局部 jQuery 代理。这是
启动阶段的实际行为变化，应重点审查；仅凭差异仍不能证明其触发原生崩溃。

此前 A/B 共用用户配置和缓存：B确实不注册新脚本，但不回滚此前生成的
持久化缓存。因此先前将该结果用于排除新增脚本的影响，结论过强；它
只证明故障缓存状态下单独停用脚本仍失败。

新增 CacheStartupProbe 使用真实 WinUI MainWindow、生产缓存、真实
RequireJS/jQuery/util/touch，全部资源在本地拦截。保持隔离配置目录和
缓存不变运行5次独立进程启动，涵盖冷启动、热启动、开/关修正及开启后
关闭的共享缓存状态；每次3次正常 HTTP 缓存重载、2次强制托管缓存重载。
确认 Code Cache 文件实际生成，确认热启动和托管重载存在磁盘命中。
Runtime155.0.4283.62，本机均通过，未出现 RenderProcessExited。
该测试不包含在线完整启动流程、用户全部缓存内容或用户系统/驱动。

截至此处尚未取得受影响环境的崩溃调用栈，未证实具体故障模块，也未
宣称修复。应继续以用户实际正常的旧版号为基准；当前已完整对比的是
v0.4.12与v0.4.13，不把“旧版”默认等同任意更早版本。

## 移除全局 AMD 接入的候选实现

用户确认正常旧版为v0.4.12，并授权优先移除可疑全局 AMD 接入。
删除 GameInputBoundaryScript，不再注入全局 define accessor、AMD factory
Proxy、jQuery Proxy 或任何用于该修正的文档创建脚本。

替代为 GameInputBoundaryService：原生 Fetch 响应阶段仅匹配 GBF CDN
`/js/lib/locallib.js`。确认顶层游戏域名、公共版本化资源URL、GET和200后，
只在具名 util/touch 模块内将唯一的 `(offset.left + width) * zoom`
公式改成容器 getBoundingClientRect().right。未匹配、重复公式、重定向、
错误状态和协议失败继续原响应，不猜测或执行未知源代码。保留原始
响应CORS/类型等头，移除不再正确的长度、编码和内容校验头。

改写响应设置 no-store，并标记为内部临时响应；托管缓存跳过此类响应
写入，避免将宿主改写后的程序保存成原始CDN文件。已有原始托管缓存
仍可命中并在响应阶段修正。其他资源缓存不受影响。

验证通过：真实 RequireJS/jQuery/util/touch 的90个输入位置，原生
WinUI宿主32次鼠标点击与引擎命中，define/jQuery原对象身份、未知响应/
503继续、重复注册/改写幂等、6次独立进程冷/热启动与正常/强制托管缓存
重载。启动测试断言全局身份不变、边缘输入有效、磁盘未写入改写源码。
主动隔离渲染器崩溃后的日志与手动刷新恢复检查也通过。

候选包标识0.4.13-amd-free.1；未证明这就是用户原生崩溃的根因，仍需
受影响机器保留原有缓存进行启动和重启验证。未发布新的正式版本。
尚未发布正式新版本，也没有宣称修复了用户启动崩溃。

## 用户DMP：定位到V8后台代码缓存消费路径

2026-10-18补充反馈：用户关闭的是程序缓存功能，而非手动删除缓存数据；
正式v0.4.13可暂时运行，之后仍崩溃。用户进一步确认amd-free版本也已
测试，仍然崩溃，因此全局AMD接入不再作为主要根因假设；这也不等于
证明旧版程序的所有行为与崩溃无关。

输入为 `E:/下载/fkQ59-5r6tZ1w.zip`，包含两份Crashpad mini dump。
用Microsoft CDB及严格匹配的msedge.dll PDB解析，结果如下（北京时间）：

| 转储 | 崩溃时间 | 进程存活 | 崩溃位置 |
| --- | --- | --- | --- |
| 91cc4e34-4861-44c6-a956-cf65a5cd65a4 | 10:20:47 | 2秒 | CodeSerializer::NotifySourceTextAvailable+0x61 |
| 19c4bd81-3e51-46c2-b984-7da067829cb0 | 10:21:03 | 1秒 | CodeSerializer::NotifySourceTextAvailable+0x61 |

两份均为AMD64、Windows build26300、WebView2 155.0.4283.62，
异常0xC0000005（读），故障模块msedge.dll+0x2191d1。
崩溃线程为CrRendererMain；同一条指令 `cmp dword ptr [r8+8],r11d`
分别读取0x198e3db0018及0x1e69a140018失败。匹配PDB签名为
`29CB6181921D73B44C4C44205044422E`，age=1。

两份的关键调用栈一致：

```text
v8::internal::CodeSerializer::NotifySourceTextAvailable+0x61
v8::internal::BackgroundDeserializeTask::SourceTextAvailable+0x2d
v8::ScriptCompiler::ConsumeCodeCacheTask::SourceTextAvailable+0x79
blink::ScriptCacheConsumer::NotifyClientWaiting+0x139
blink::ClassicPendingScript::NotifyFinished [优化符号偏移较大，不据此定位源行]
blink::Resource::NotifyFinished
blink::ScriptResource::NotifyFinished
blink::ResourceFetcher::HandleLoaderFinish
blink::ResourceLoader::DidFinishLoading
blink::BackgroundURLLoader::Context::OnCompletedRequest
blink::BackgroundURLLoader::Context::DidFinishBackgroundResponseProcessor
```

这是JavaScript编译代码缓存消费/后台反序列化路径的直接证据，
不是C#托管资源缓存读写异常，也不是GPU崩溃栈。故障实际落在原生引擎，
但宿主响应处理、运行时缺陷或数据生命周期问题谁是触发因素，仍不能
仅凭mini dump确定；尚不能证明磁盘缓存损坏或具体的释放后使用。
mini dump未解析出具体脚本URL，也未取得关闭缓存后复发及amd-free
失败时的新转储。现有两份时间吻合先前A/B日志，不当作后两种情形的
直接调用栈证据。

程序的LocalCacheEnabled=False不只是跳过托管缓存注册：
BrowserEnvironmentService.ConfigureCacheAsync还执行Network.setCacheDisabled，
并在每次进程首次配置时清理DiskCache|CacheStorage。它不明确关闭V8
后台代码缓存消费特性，因而“关闭后仍崩溃”不能排除此调用栈路径；
暂时恢复也不能证明仅是托管缓存问题。

### 针对性对照材料

本地已准备 `artifacts/crash-investigation-20261018/Grancypher-code-cache-AB-launchers.zip`，
含普通启动A与附加以下临时WebView2参数的B，可放在同一份amd-free
程序旁运行，不需要再构建一份程序：

```text
--disable-features=ConsumeCodeCacheOffThread,BackgroundResourceFetch
```

两个特性名称均在本机同版本msedge.dll中确认存在。Chromium源码表明
ConsumeCodeCacheOffThread控制ScriptResource的后台缓存消费，而后台
响应处理还有BackgroundResourceFetch下的代码缓存解码路径；因此本轮
同时绕开两条相关路径，若有效再拆分。BackgroundCodeCacheDecoderStart
是特性参数，不应误当独立Feature名直接加入disable-features。

脚本只添加子进程环境参数，没有删除数据或修改设置的命令；启动后的
程序仍遵循自身设置。测试时保持同一缓存设置及原缓存，完全退出后
分别启动，覆盖原本复发时长及至少三次重启。普通运行，管理员运行可能
忽略环境参数。现阶段仅核实参数名称、源码控制关系及脚本缺少程序时
的退出路径，尚未在受影响机器证明参数生效或问题解决。未改生产默认值，
未发布正式版本。

原始输出留在 `artifacts/crash-investigation-20261018/` 的
`91cc4e34-symbolicated.txt` 与 `19c4bd81-symbolicated.txt`。
注意后者的通用!analyze因缺少目标系统ntdll符号产生WRONG_SYMBOLS
诊断，不能把它输出的ntdll故障归因当作证据；上述结论使用.ecxr、
异常记录、已匹配msedge PDB的栈及lmvm版本信息。

参考：
- [Chromium ScriptResource](https://chromium.googlesource.com/chromium/src/+/442d568fdef84fff12fd6735c8762f34be830c7b/third_party/blink/renderer/core/loader/resource/script_resource.cc)
- [Chromium后台脚本加载源码](https://github.com/chromium/chromium/blob/main/third_party/blink/renderer/bindings/core/v8/script_streamer.cc)
- [WebView2诊断启动参数](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/webview-features-flags)

## B启动方式的用户验证反馈

用户反馈“基本确认B正常”。结合相同程序A/B对照及两份一致的原生栈，
后台代码缓存消费/后台资源加载路径已成为有实测支持的绕过方向。
此反馈尚未给出具体持续时长、重启次数或最终进程参数，不写成已完成
长期稳定性验证。B同时禁用了ConsumeCodeCacheOffThread与
BackgroundResourceFetch，不能单独归因到其中一个特性。

当前可以解释崩溃机制为：脚本资源加载结束，在告知V8后台代码缓存
任务源码可用时，原生代码读取无效内存而令渲染器退出，外部表现为黑屏。
并发时序/缓存缓冲区生命周期是候选原因，尚未证明具体的释放后使用、
上游缺陷编号或磁盘文件损坏。

v0.4.12到正式v0.4.13的新增脚本接入可能影响脚本执行时序或缓存状态，
但amd-free仍崩溃说明它不是故障继续出现的必要条件；不能据此倒推它
必然制造了坏缓存。也没有两版在相同Runtime、同一份可复现缓存快照
下的受控对照，故暂不能回答究竟哪项版本变化首次触发。
两版SDK依赖一致，不等于Evergreen运行时在用户先前使用旧版与后来
使用新版期间没有自动更新；目前没有旧版正常时的Runtime版本证据。
需要同环境回切旧版，并拆分B的两个特性，才能继续区分这些解释。

### B运行后直接启动EXE也恢复

用户进一步反馈：用B的CMD运行后，直接运行EXE也不再崩溃。已复核
分发脚本，使用setlocal/set及start，不使用setx、不写注册表或设置。
因此从资源管理器独立启动的新进程不会因该脚本获得永久参数。
尚不清楚反馈是否包含程序及关联WebView2进程完全退出、是否为同一份
EXE/同一配置，以及持续运行时长。

这使“B必须每次启用才能工作”的判断不再成立。候选解释包括B期间
正常加载改变了持久化缓存/校验状态、尚未完全退出的旧进程影响观察，
或时序相关故障暂未复发。不能把B当作已执行缓存修复/清理的证据，
也不能认定实际复用了带有B参数的WebView2进程：启动选项不兼容时
运行时还可能拒绝共享。需要完整重启电脑后，从资源管理器直接启动
同一份EXE，不运行B、不手动清理缓存，覆盖此前复发时长并多次启动。
若重启后持续正常，支持跨进程保留的状态变化；若恢复失败，则需取得
该轮日志/新DMP。当前无故障前后缓存快照，不能事后证明具体哪个
文件被更新或哪种时序问题发生。

## 救援筛选脚本与无脚本用户的补充反馈

用户报告：部分受影响用户禁用救援筛选用户脚本后恢复；另有用户确认
没有加载任何用户脚本或插件也会黑屏。尚无这两组情形各自的新DMP。
因此救援筛选脚本不能被认定为全部故障的必要条件或共同根因。
它可能改变脚本加载、执行或缓存时序，从而触发同一原生缺陷，也可能
对应另一种故障；这两种解释都需要转储或受控开关对照才能区分。

目前一致的调用栈证据仅来自先前两份DMP，不能将所有“黑屏/Crashed”
直接归为CodeSerializer::NotifySourceTextAvailable崩溃。下一步应分别
确认无脚本/无插件环境的兼容模式开关结果与新DMP；脚本相关环境则
保持兼容模式、账户、缓存和其他条件一致，仅切换该脚本并完整重启。
检查宿主的脚本注入和依赖加载属于调查范围，但不能以旧的功能隔离
测试通过作为排除原生崩溃的依据，也不据当前反馈发布脚本专属修复。

新增四份“未装插件和脚本”环境转储已解析，四份全部命中相同函数与
偏移，不再只是相同黑屏表象。六份内存映射均确认缓存指针位于MEM_FREE，
缓存消费对象均仍持有任务、但cached_metadata_为空。详细的字段核对、
宿主审查结果及480次离线响应交付/GC压力测试见
[原生代码缓存生命周期复核](Native-Code-Cache-Lifetime-Audit.md)。
