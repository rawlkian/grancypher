# legacy · 已废弃的实现（不参与构建）

这个目录里的代码**不编译、不链接**，只是留档。里面每一样都是被后来
的结论推翻过的方案，删掉会让「为什么现在不是这么做的」失去证据。

| 路径 | 曾经是 | 为什么废弃 |
| --- | --- | --- |
| `views/` | CEF Views 宿主（`CefWindow` + `CefBrowserView`） | CEF 公开的 Views API 没有绘制回调（`CefView` 47 个方法、`CefViewDelegate` 11 个，无 `OnPaint`），也没有自定义 `CefView` 子类的工厂。走 Views 就没法用 Direct2D 画贴图边框/标题栏。见 `docs/06` 事实 1。 |
| `BUILD.gn` | 进 Chromium 源码树编译（`grancypher/core` + `views`） | 不需要自编译内核。约 70 条功能里必须改内核的 **0 条**，官方预编译 CEF 就够。 |
| `INTEGRATION.md` | 进树集成步骤（`chrome/browser/ui/webui/chrome_web_ui_configs.cc` 等） | 同上。 |
| `host/kernel_process.*` | 拉起外部 `chrome.exe --app` 子进程并管理生命周期 | 内核改成进程内 `libcef.dll`，没有独立内核进程要管。 |
| `host/window_embed.*` | `SetParent` 收养外部内核的顶层窗口 | CEF 用 `SetAsChild` 直接建子窗口，不需要收养。 |
| `host/kernel_content_inset.*` | 运行时测量内核窗口里网页内容区的 inset（顶出去 + 容器裁剪） | CEF 建的子窗口 **inset = 0**，没有 Chrome 自绘的标题栏，这套测量完全不需要。 |

现行架构见 `docs/06-cef-runtime-choice.md`。

注意 `grancypher/webui/` **不在这里**——它是界面原型，后面做设置/书签管理等
面板时要用，仍然有效。
