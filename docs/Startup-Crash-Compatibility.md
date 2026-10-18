# 启动黑屏兼容模式

设置 → 实验性功能 → 启动黑屏兼容模式。默认关闭，按账户保存；
应用或保存后提示重启，可选择稍后重启。当前浏览器环境在重启前保持原状。

开启时，浏览器环境创建参数增加：

```text
--disable-features=ConsumeCodeCacheOffThread,BackgroundResourceFetch
```

与用户验证有效的 B 启动方式相同，用于绕开 WebView2 后台代码缓存消费及
后台资源加载路径。原生转储定位到 V8 CodeSerializer::NotifySourceTextAvailable
中的访问冲突；本选项是兼容性绕过，不代表已修复引擎内存错误。

不修改 GBF 资源磁盘缓存、RAM 缓存、预取开关或登录数据。两项运行时优化
同时停用，可能降低加载性能；尚无性能影响的定量结论。若从外部 CMD 或
系统策略额外传入相同参数，关闭程序开关不会移除这些外部参数。

2026-10-18 本地验证（WebView2 155.0.4283.62）：

- Release x64 构建通过。
- 实际 WinUI 宿主在两个隔离进程中分别检查开启/关闭时的 WebView2 参数。
- 检查默认关闭、设置界面初始值、保存到账户、重启提示和稍后重启行为。
- 两种模式下保留托管缓存注册以及磁盘/RAM 缓存设置；离线页面的 JavaScript、
  Cookie 与 localStorage 均正常，未发生渲染器退出。
- 资源缓存策略、Range、有界流、RAM SLRU、页面策略及依赖解析检查通过。

这不代表本机复现了用户的原生崩溃，也不覆盖用户全部插件或在线游戏流程。
测试入口与使用方式见 tests/ExtensionHostProbe/README.md。
