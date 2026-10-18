# 原生代码缓存生命周期复核

2026-10-18。结合之前两份转储，以及用户新提供的四份“未装插件和用户脚本”
环境转储，审查宿主缓存响应交付、用户脚本注册与原生缓存消费对象。
“未装插件和脚本”是用户提供的环境描述，不是从mini dump独立枚举得到。

## 六份转储的共同证据

全部使用WebView2 155.0.4283.62，Windows build26300，AMD64。
严格匹配msedge PDB：29CB6181921D73B44C4C44205044422E，age=1。
故障均为0xC0000005读，msedge.dll+0x2191d1：

```text
v8::internal::CodeSerializer::NotifySourceTextAvailable+0x61
v8::internal::BackgroundDeserializeTask::SourceTextAvailable+0x2d
v8::ScriptCompiler::ConsumeCodeCacheTask::SourceTextAvailable+0x79
blink::ScriptCacheConsumer::NotifyClientWaiting+0x139
```

新增四份的时间为北京时间：

| 转储前缀 | 时间 | 渲染进程存活时间 | V8缓存长度 |
| --- | --- | --- | --- |
| d201de00 | 16:54:58 | 1秒 | 263064字节 |
| 5280274c | 17:34:57 | 5分40秒 | 166944字节 |
| 8b06bfdb | 17:38:18 | 31秒 | 166944字节 |
| 45301391 | 17:38:28 | 1秒 | 166944字节 |

原两份19c4bd81、91cc4e34缓存长度均为263040字节。不同长度仍命中同一
故障，不能只针对某一个脚本内容解释；当前未从转储恢复出具体脚本URL。

## 比只有调用栈更强的内存证据

反汇编确认该函数先从AlignedCachedData对象读取长度和数据指针，再读取
数据指针+8处的缓存头。并非从NULL指针附近读取，也不是错误的返回码。

逐份解析MemoryInfoListStream后，六份的缓存数据指针均落在MEM_FREE
区域（State=0x10000，Protect=PAGE_NOACCESS，AllocationBase=0）。
这与“该地址只是在mini dump中未采集”不同，是崩溃现场内存映射状态的证据。
任务对象仍可读，记录着有效大小的缓存长度和失效的数据指针。

按当前二进制构造函数的字段写入指令核对ScriptCacheConsumer布局：
Isolate在+0，cached_metadata_在+8，consume_task_在+0x10，state在+0x40。
通过.frame /r 3恢复各份的this寄存器，再直接读取mini dump中的对象：

- 六份cached_metadata_均为NULL。
- 六份consume_task_均非NULL，解引用后都对应当前崩溃的V8任务。
- 六份state均为2，即后台消费已完成、客户端通知尚未完成。
- AlignedCachedData的owns_data位为0；该任务本身不拥有数据缓冲区。

所以当前最强的解释是：后台任务还在、原始数据的持有关系已经断开，
主线程通知源码可用时又访问了原始缓存头。这强烈支持引擎缓存缓冲区
生命周期/所有权异常，但mini dump不含分配和释放历史，尚不能指出
哪个函数在何时释放或取消了那块映射，也不能排除更早的内存破坏。

公开Chromium头文件要求ScriptCacheConsumer持有CachedMetadata，以便
ScriptResource清除元数据后原始数据仍存活。公开V8变更9d9ccafe3b95引入
了SourceTextAvailable阶段的提前源码校验，解释该阶段为何会重新读取
缓存头；它并不是此次崩溃已获官方确认的修复编号。当前公开主线和
用户Edge二进制的具体实现存在差异，不将主线源码当作精确构建源码。

## 宿主代码审查

| 路径 | 检查结果与边界 |
| --- | --- |
| GbfResourceCacheService.OnWebResourceRequested | 成功交付后没有using/Dispose关闭实际响应流；仅在RAM响应时关闭不再参与交付的磁盘句柄，或在创建响应失败时清理流。 |
| CacheSliceStream与WinRT适配器 | 包装器持有源Stream，源持有文件句柄或byte[]。没有把临时原生指针交给V8，也不使用ArrayPool提前归还响应缓冲。 |
| GbfResourceMemoryCache | 淘汰/清空只移除字典引用；已交付的MemoryStream仍引用byte[]，不会因LRU淘汰立即失效。 |
| 缓存写入及清理 | 正文写入临时文件后替换，不原地截断正在交付的正文；文件流允许删除共享。清缓存会使缓存任务代际失效。仍不能据此排除所有跨进程文件竞争。 |
| 响应捕获GetContentAsync | 读取的是网络响应内容，经Stream复制到宿主临时文件；不是直接映射或释放V8编译缓存。当前缺少显式释放的读取适配流，可能延长资源存活，不是已发现的提前释放。 |
| 用户脚本和依赖 | PrepareAsync生成托管字符串，AddScriptToExecuteOnDocumentCreatedAsync传入字符串；本路径没有原生缓存映射地址或释放操作。注册刷新缺少独立的并发门，属于可继续加固点，尚无证据连接到此次崩溃。 |
| 资源请求结束/窗口关闭 | GetDeferral后的Complete在finally中，未单独捕获关闭时的Complete异常；若发生会是宿主托管异常路径，不与这六份渲染器栈直接等同。 |

上述检查未发现能够直接解释六份失效缓存指针的宿主提前释放代码。
这不证明宿主无责：宿主合成响应改变响应头、加载顺序、缓存元数据有效性，
或注入脚本改变执行时序，仍可能触发引擎内部没有处理好的路径。
未发布 speculative 的延迟释放/强制GC生产修复，也未修改缓存默认行为。

## 本地验证

新增ResourceCacheWebViewProbe的--response-lifetime离线路径，使用生产
缓存类和WinRT流适配器。十个32KiB/256KiB级脚本，三阶段48次页面加载：
磁盘160次命中、RAM阶段160次命中（150次RAM命中）、清空并重建后160次命中。
期间强制压缩.NET GC共98次，检查HTTP状态、脚本执行总和与页面错误。
WebView2 155.0.4283.62未出现渲染器退出，所有480次生产命中正常。

本测试每轮清理浏览器缓存以强制穿过托管响应路径，因此没有验证热的
Chromium编译缓存消费，不是原生故障已复现或已被修复的证明。
此前CacheStartupProbe覆盖冷/热启动，但本机也未复现用户故障。

后续最有区分度的验证仍为：同一受影响环境/同一故障缓存，分离关闭
ConsumeCodeCacheOffThread与BackgroundResourceFetch；以及切换受控的
WebView2 Runtime版本。宿主层如需进一步验证，应单独停用资源拦截，
同时保持原WebView2资料，避免把清数据后的变化误判为代码修复。

原始转储、匹配栈、指针审计JSON、反汇编及解析脚本保留在本地
artifacts/crash-investigation-20261018；不把用户转储提交到仓库。

参考：

- [Windows内存区域状态定义](https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-memory_basic_information)
- [Chromium ScriptCacheConsumer持有关系](https://github.com/chromium/chromium/blob/fb5e8bb1fab397740aa15df40a16243c98f91c30/third_party/blink/renderer/bindings/core/v8/script_cache_consumer.h)
- [V8提前校验源码的变更](https://github.com/v8/v8/commit/9d9ccafe3b95e4658806c1d7514257d6042a1ba4)
- [WebView2响应流异步读取说明](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/working-with-local-content)

## 公开问题与历史修复检索

2026-10-18检索精确函数名、后台特性名、WebView2版本号，并查询GitHub
公开issue索引。截至本次检索，未找到公开可核实的“155.0.4283.62 +
NotifySourceTextAvailable+0x61 + MEM_FREE”完全匹配报告。
不能把搜索无结果理解为没有其他受影响应用；部分Chromium问题页面只显示登录入口。

- [Brave #42550](https://github.com/brave/brave-browser/issues/42550)：
  2024-11-27提交，Brave 1.73.91 / Chromium 131.0.6778.85 / Windows。
  维护者于12月9日公开的栈经过CodeSerializer::StartDeserializeOffThread、
  BackgroundDeserializeTask::Run、ScriptCacheConsumer::RunTaskOffThread。
  属于相同后台代码缓存子系统的实际用户崩溃报告，但崩在反序列化读取对象，
  不是本次主线程SourceTextAvailable读取缓存头，不能认定同一个bug。
- [V8 c8d1ca8，2022-09-12](https://github.com/v8/v8/commit/c8d1ca8a2c445d4031852398c50c2d1b095727f1)：
  官方修复“Fix crash in background merging of deserialized scripts”，
  修正BackgroundMergeTask对SharedFunctionInfo含字节码数组的错误假设。
  是该机制有过崩溃修复的历史证据，并非本次失效缓冲区的已知补丁。
- [Chromium 730351b，2026-09-28](https://github.com/chromium/chromium/commit/730351b2e423)：
  对Service Worker脚本编译缓存强化哈希验证，并调整与本次相同的消费路径：
  在通知ScriptCacheConsumer前检查元数据，避免未验证/不匹配的缓存继续
  进入后台合并。与本次调查有直接代码路径关联；尚未证明用户WebView2
  包含其全部改动，或应用该补丁就能修复本次故障。

VS Code等“清缓存后恢复、重启又空白”的搜索结果有资源解析或Service Worker
机制不同的案例，本次不把仅有表象相似的案例当成相同原生故障的证据。
