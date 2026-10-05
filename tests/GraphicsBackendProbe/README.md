# WebView2 图形后端诊断

使用独立临时配置和离线页面，对比请求的 ANGLE 后端与实际生效的后端。
不读取用户 Cookies，不附加到已运行的游戏，不修改应用设置。

```powershell
dotnet build .\tests\GraphicsBackendProbe\GraphicsBackendProbe.csproj -c Release
dotnet .\tests\GraphicsBackendProbe\bin\Release\net10.0-windows\GraphicsBackendProbe.dll default
dotnet .\tests\GraphicsBackendProbe\bin\Release\net10.0-windows\GraphicsBackendProbe.dll gl
dotnet .\tests\GraphicsBackendProbe\bin\Release\net10.0-windows\GraphicsBackendProbe.dll d3d11
```

必须逐个运行，避免多个探针互相争用图形资源。运行期间保持诊断窗口可见。
第一个参数为 `default`、`gl` 或 `d3d11`，第二个可选参数为报告输出目录。
默认写入 `artifacts/graphics/<后端>/`：

- `report.json`：Runtime、启动参数、WebGL renderer 和 Canvas2D 的 rAF 采样。
- `gpu.txt`：`edge://gpu` 的报告，包含实际 ANGLE 实现、硬件加速状态和初始化错误。
- `chromium.log`：诊断日志；再次运行会由 Runtime 按其日志规则写入。

**判断是否切换成功应以实际 renderer、GL implementation 和硬件加速状态为准，不能只看参数。**
如果 `gpuReportAvailable` 为 false，GPU 内部页面报告未读取成功；WebGL renderer 仍可提供部分信息。

Canvas2D 采样绘制 300 个离线渐变精灵，预热 1 秒后统计约 3 秒的 rAF 间隔。
它不是实际呈现帧率，也不测量点击到技能响应、网络耗时或游戏线程阻塞。
此工具使用 WinForms WebView2，不能复现 Grancypher 的 WinUI 合成、透明材质、插件和页面注入。
因此即使采样没有长帧，也不能宣布实战卡顿已解决；软件回退下的 rAF 间隔同样可能正常。
WebView2 SDK 自动引用 WPF 程序集可能产生 WindowsBase 版本警告，本探针不使用 WPF。

独立临时配置保留在 `%TEMP%\Grancypher-GraphicsProbe-*`，便于核对日志；报告可能包含本机路径和系统信息。
