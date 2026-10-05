# 动画及技能释放迟缓：图形后端调查

调查日期：2026-10-05。反馈线索：此前 Chrome 的 `Choose ANGLE graphics backend` 改为 OpenGL 后变流畅。

## 结论及可信度

**调查时已确认的配置差异**：Grancypher 使用独立 WebView2 Runtime 和用户数据目录，改动前的代码没有指定 ANGLE 后端，正在运行的 0.4.4 实例启动参数也没有 `--use-angle`。Chrome 的 flags 设置不会自动传入此应用。

**最有根据的待验证原因**：反馈机器的默认 ANGLE 图形路径与显卡驱动、图形资源同步或合成存在性能问题；此前 Chrome 改用 OpenGL 绕开了该路径。这个线索提高了图形路径问题的可能性，但没有反馈机器的 GPU 报告和实战性能记录，尚不能确认某个驱动缺陷，也不能完全排除 JS 长任务、插件和网络等待。

**本机的新发现**：WebView2 154.0.4258.53 下强制 `--use-angle=gl` 初始化失败，最终回退为 D3D11 WARP 软件渲染。不能直接将 OpenGL 参数加入正式程序作为已验证修复。

## 代码与运行实例证据

- `src/GranblueBrowser/Services/BrowserEnvironmentService.cs`（改动前）：创建 `CoreWebView2Environment` 时使用独立的 Cookies 目录；`browserExecutableFolder: null` 使用已安装 Runtime。启动参数只有缓存目录、扩展相关参数和代理，没有指定 ANGLE，也没有关闭 GPU。
- `src/GranblueBrowser/Controls/BrowserPane.xaml.cs`：通过该环境创建游戏 WebView2；未发现显式动画限帧或对技能操作加入固定延迟的代码。应用仍有页面布局、光标、缓存、用户脚本与扩展处理，它们的实际开销需要性能记录，不能仅凭静态审查排除。
- 只读查询已运行的 Grancypher 0.4.4 进程及其 WebView2 子进程：使用 Runtime 154.0.4258.53，独立 Grancypher 配置，没有 `--use-angle` 或 `--disable-gpu`。没有对其执行导航或游戏操作。

## 本机隔离实测

工具：`tests/GraphicsBackendProbe`。使用同一 SDK、已安装 Runtime、独立临时配置和离线页面；没有游戏账号、第三方插件或应用缓存。

| 请求后端 | 实际后端 | 实际设备 | Canvas / 合成 / 栅格化 |
| --- | --- | --- | --- |
| 默认 | ANGLE D3D11 | Intel Iris Xe，驱动 31.0.101.5333 | 硬件加速 |
| D3D11 | ANGLE D3D11 | Intel Iris Xe，驱动 31.0.101.5333 | 硬件加速 |
| OpenGL (`gl`) | ANGLE D3D11 WARP | Microsoft Basic Render Driver，软件渲染 | 软件路径，硬件加速不可用 |

本机虽有 NVIDIA RTX 3060 Laptop GPU，但隔离默认环境实际选择 Intel 核显。这个事实不证明核显导致卡顿，也不等于反馈用户或当前游戏实例一定使用同一设备。

OpenGL 诊断日志给出了明确的初始化失败链：

```text
Initialization of all (0) EGL display types failed.
GLDisplayEGL::Initialize failed.
Exiting GPU process due to errors during initialization
```

最终 `edge://gpu` 显示 `(gl=egl-angle,angle=d3d11-warp)`、`Skia Backend: None`、`Canvas: Software only` 和 `Compositing: Software only`。这是请求 OpenGL 失败后软件回退的直接证据；尚未进一步定位为 Runtime 构建裁剪、运行时策略或驱动拒绝。

后续核对该 Runtime GPU 报告所链接的 Chromium 提交 `f89f3a4363808e117c592adedcf9947882ac3b79`：`gl_display.cc` 的错误数字来自候选显示类型列表长度；日志中的 `(0)` 表示候选列表为空，不是已经尝试一个 OpenGL 显示后驱动返回错误。`gl_display_initializer.cc` 只有在 ANGLE 暴露 `EGL_ANGLE_platform_angle_opengl` 且实现被允许时才加入 OpenGL 候选；没有候选会失败并进入软件回退。因此现有证据更指向当前 Runtime 没有暴露或允许 OpenGL 后端，而非已证实的本机显卡 OpenGL 驱动缺陷。尚未取得 Microsoft 此版本的实际构建参数，不能进一步断言具体裁剪项，也不能推广成所有 WebView2 版本都必然软件回退。应用只传入后端选择参数，没有主动要求软件渲染。

源码参考：[显示初始化候选与能力检查](https://raw.githubusercontent.com/chromium/chromium/f89f3a4363808e117c592adedcf9947882ac3b79/ui/gl/init/gl_display_initializer.cc)、[候选数错误日志](https://raw.githubusercontent.com/chromium/chromium/f89f3a4363808e117c592adedcf9947882ac3b79/ui/gl/gl_display.cc)。

离线 Canvas2D 短采样中三种请求均未出现超过 33.34ms 的 rAF 间隔，约为 6ms。**这个数字是回调间隔，不是实际显示帧率，也不验证实战技能释放。** WinForms 宿主也不能复现 WinUI 合成。当前测试确认后端和回退，未复现反馈的实战卡顿。

原始报告保存到 `artifacts/graphics/default/`、`artifacts/graphics/d3d11/` 和 `artifacts/graphics/gl/`；此目录不纳入 Git。

## 原理及后续验证

ANGLE 为 WebGL 等图形工作提供底层实现；D3D11 和 OpenGL 是不同的驱动执行路径。更改后端会改变图形调用和同步过程，也可能影响 Canvas 和页面合成，因此动画表现可以变化。OpenGL 本身并不保证更快。若页面主线程或 GPU 路径被拖慢，动画完成及后续交互反馈可能延后，用户会感到技能释放迟缓；如果技能请求本身响应慢，则仍需检查网络。

在反馈机器上完成最终归因，需要：

1. 记录其 Chrome 和 WebView2 Runtime 版本、显卡驱动及实际 GPU renderer。对比顺畅的 Chrome OpenGL 报告和卡顿的 Grancypher 报告，确认实际路径。
2. 同一战斗场景记录动画帧、主线程长任务和技能请求的发送/响应时序，区分点击处理、服务器等待与动画等待。
3. 在独立启动环境中逐项对比支持的后端，并核对是否仍为硬件渲染；如出现 Microsoft Basic Render Driver / WARP，应视为软件回退，不能称为成功切换 OpenGL。
4. 分别检查插件/用户脚本、图形设备选择和驱动版本。只改变一个变量，避免把多个变更后的改善错误归因到 ANGLE。

初次调查仅新增诊断工具与调查记录。随后按用户要求新增下述实验设置；默认图形路径保持自动。

## 实验性图形后端设置

设置 → 实验性功能 → 图形后端（ANGLE）：自动（默认）、Direct3D 11、OpenGL（兼容性测试）。按账户保存，可应用后立即重启或稍后重启。不指定显卡，也不自动改动 Windows 设置。

自动不添加后端参数，旧配置继续使用默认路径；D3D11 添加 `--use-angle=d3d11`，OpenGL 添加 `--use-angle=gl`。启动后实际使用的后端仍由 Runtime 决定。UI 提示 OpenGL 的软件回退风险及改回自动的恢复方法。未声称能修复所有卡顿。

验证：主程序 x64 Debug 构建通过；配置保存、加载、账户隔离、非法数字恢复默认以及四语言 UI 覆盖检查通过。通过 `SilentDebuggerExtensionProbe --graphics <后端> --graphics-only` 使用正式 `BrowserEnvironmentService` 创建 WinUI WebView2，三种设置均正确传入实际浏览器进程，原缓存和静默调试参数保留。实际 renderer 与初次隔离调查一致：默认及 D3D11 使用 Intel，OpenGL 退回微软软件渲染。未验证真实战斗改善，也未替换正在运行的安装版。

## Windows 中选择独显

如果瓶颈来自核显性能或核显驱动，改用独显有机会改善。独显偏好与 ANGLE 后端是两个独立选择；选择独显不会自动变为 OpenGL，也不保证解决网络或脚本造成的迟缓。

1. 打开 Windows 设置 → 系统 → 显示 → 图形，添加安装目录的 `Grancypher.exe`，将图形偏好设为“高性能”，确认显示的是目标独显。
2. WebView2 的 GPU 工作发生在单独的 `msedgewebview2.exe` 中，仅设置宿主程序可能无效。可从任务管理器中 Grancypher 对应的 WebView2 进程打开文件位置，将该 Runtime 的 `msedgewebview2.exe` 也添加为“高性能”。本次查询的路径为 `C:\Program Files (x86)\Microsoft\EdgeWebView\Application\154.0.4258.53\msedgewebview2.exe`，其他机器和 Runtime 版本需使用其实际路径。
3. 完全退出 Grancypher 后重新打开，通过任务管理器“GPU 引擎”及“性能”中的 GPU 名称核对 WebView2 GPU 子进程是否切换到独显，再在同一战斗场景对比。任务管理器只能帮助核对设备使用，不能代替动画和技能请求的性能记录。

给 Runtime 可执行文件设置偏好可能影响使用同一路径的其它 WebView2 应用；Runtime 更新后路径可能变化。没有在本次开发中修改用户的 Windows 图形偏好。

参考：[Microsoft 的按应用图形偏好步骤](https://support.microsoft.com/en-us/windows/hardware/display-graphics/optimizations-for-windowed-games-in-windows-11)；[WebView2 项目中关于单独 GPU 进程及宿主偏好限制的反馈](https://github.com/MicrosoftEdge/WebView2Feedback/issues/5072)（后者为用户提交的功能请求，不是切换独显必定有效的官方保证）。

## 官方参考

- [ANGLE 调试文档](https://github.com/google/angle/blob/main/doc/DebuggingTips.md)：后端诊断参数，包括 `--use-angle=gl` 和 `--use-angle=d3d11`；可用性以具体 Runtime 实测为准。
- [Microsoft WebView2 browser flags](https://learn.microsoft.com/en-us/microsoft-edge/webview2/concepts/webview-features-flags)：通过环境变量或 `AdditionalBrowserArguments` 进行诊断，并说明浏览器参数可能发生变化。
