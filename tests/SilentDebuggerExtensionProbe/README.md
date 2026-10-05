# 扩展静默调试验证

以独立临时配置和合成扩展验证正式 `BrowserEnvironmentService`：默认开启、设置保存与还原、实际 WebView2 启动参数（含原缓存参数），以及原生 `chrome.debugger` 附加、执行命令与分离。Chrome 插件总开关保持关闭，验证此启动选项的独立性。不访问游戏或用户 Cookies。

分别启动两个进程检查关闭和开启：

```powershell
dotnet run --project tests/SilentDebuggerExtensionProbe -r win-x64
dotnet run --project tests/SilentDebuggerExtensionProbe -r win-x64 -- --enabled
```

探针不检查 Chrome 提示条的像素，也不将 MV3 Service Worker 等同于 MV2 后台页面；后台页面 API 支持取决于 Runtime。临时测试配置保留在系统临时目录，以便排查。

只验证正式环境的图形后端设置、保存与还原、实际启动参数和实际 WebGL renderer：

```powershell
dotnet run --project tests/SilentDebuggerExtensionProbe -r win-x64 -- --enabled --graphics default --graphics-only
dotnet run --project tests/SilentDebuggerExtensionProbe -r win-x64 -- --enabled --graphics d3d11 --graphics-only
dotnet run --project tests/SilentDebuggerExtensionProbe -r win-x64 -- --enabled --graphics gl --graphics-only
```

上述模式跳过扩展安装及 debugger 功能测试，保留缓存、扩展总开关关闭和静默调试启动参数的共存验证。
实际 renderer 仅打印供核对；OpenGL 不受 Runtime 支持而发生软件回退不代表设置传递测试失败，也不代表兼容性测试成功。
