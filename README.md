# Grancypher

一个面向《碧蓝幻想》网页版本的原生 Windows 客户端基础框架。

当前实现使用 **C# / .NET 10 / WinUI 3 / WebView2**。应用本身是原生 Windows 窗口，网页渲染使用系统 Microsoft Edge WebView2 Runtime，不使用 Electron 或 Tauri。

## 当前已有

- 蓝色系 Compact 标题栏、格兰塞法图标、右侧窗口控制按钮和紧凑右侧菜单
- 按住标题栏直接拖动窗口，关闭后恢复上次窗口尺寸及最大化状态
- WebView2 原生亮色悬浮滚动条，不为滚动槽预留独立宽度
- 调整窗口大小时拦截游戏页面脚本触发的同网址重载
- WebView2 游戏宿主及持久 User Data Folder
- 游戏页首次绘制前隐藏 Mobage 侧栏，并按实际画布宽度裁剪窗口；右栏按钮可重新适配，双窗分别处理
- 使用同一浏览器会话的独立登录弹窗，支持网页主动关闭并返回原游戏页
- 返回、刷新、主页和书签快捷入口
- 侧边栏窗口置顶按钮，右键可设定太郎窗口是否跟随置顶
- 可编辑的本地书签数据
- 同一窗口内的双 WebView 模式
- 独立设置窗口，左侧快速导航，按功能分组
- 向导窗口按系统 DPI 和可用屏幕空间自适应；设置中可切换独立窗口的高分辨率尺寸适配
- 系统代理、直连、手动代理三种配置模型
- 浏览器与弹出窗口透明度（设置窗口不受影响）
- 列表式快捷键管理：固定导航与老板键可清空，自定义书签快捷键可新增、删除
- 太郎插件目录选择与 unpacked Chromium 扩展加载
- 从本地添加、启停、重新读取、删除 `.user.js` 用户脚本；列表保存脚本文件路径、名称和版本；脚本注册的菜单命令显示在右侧“更多 → 用户脚本”中
- JSON 设置持久化和基础日志

为保留已有登录状态和设置，用户数据目录继续使用原路径：

```text
%LOCALAPPDATA%\GranblueBrowser
```

## 尚未实现

- ACGPower 级别的受控静态资源缓存
- 缓存体检、版本轮转和容量统计
- 完整的 Tampermonkey `GM_*` API 兼容
- 代理无重启切换
- 自动更新和崩溃恢复

游戏裁剪规则仅作用于 `game.granbluefantasy.jp`。若网站 DOM 改版，规则可能需要更新。

在 Greasy Fork 下载 `.user.js` 到本机后，通过设置 → 用户脚本 → 添加选择文件；应用不会自行从 Greasy Fork 下载主脚本。脚本地址记录为本地文件路径，启动和重新注册时会读取该文件。支持 `@match`、`@include`、`@exclude`、`@exclude-match`、`@run-at`、`@noframes`；`@require` 依声明顺序执行，`@resource` 可经 `GM_getResourceText` / `GM_getResourceURL` 读取。对 jQuery `@require`，加载后会还原页面原有的 `$` / `jQuery`，并把脚本所需的 jQuery 作为局部变量传入，避免覆盖游戏自己的版本。`GM_registerMenuCommand` 注册的命令由用户在右侧“更多 → 用户脚本”手动触发。依赖可位于脚本同目录，或通过 HTTPS 在添加时获取并缓存；声明了哈希的依赖会校验完整性。其余部分特权 `GM_*` 接口仍不兼容，`GM_getValue` 等存储目前基于网页域名的本地存储，不等同于 Tampermonkey 的跨站隔离存储。仅添加可信脚本，因为脚本可以读取和修改匹配网页的内容。

## 开发环境

需要：

- Windows 10 1809 或更高版本
- Visual Studio 2022/2026，安装“Windows 应用开发”工作负载；或安装 .NET 10 SDK
- Microsoft Edge WebView2 Runtime

命令行构建：

```powershell
dotnet restore .\src\GranblueBrowser\GranblueBrowser.csproj -r win-x64 -p:Platform=x64
dotnet build .\src\GranblueBrowser\GranblueBrowser.csproj -c Debug -r win-x64 -p:Platform=x64 --no-restore
```

发布 x64 免安装版：

```powershell
dotnet publish .\src\GranblueBrowser\GranblueBrowser.csproj -c Release -r win-x64 -p:Platform=x64 -o .\artifacts\release\Grancypher-portable
```

发布目录不包含 .NET、Windows App SDK 和 WebView2 运行时。目标电脑需先安装 .NET 10 Runtime (x64)、Windows App SDK Runtime 2.5.1 (x64)、Microsoft Visual C++ Redistributable (x64) 和 Microsoft Edge WebView2 Evergreen Runtime。安装程序由 `packaging/Grancypher.iss` 使用 Inno Setup 6 编译。免安装版和安装版共用已配置的用户数据目录，卸载程序不会删除登录数据或设置。发布包不包含个人设置、登录资料、历史记录、缓存或 Cookies。

打包前可运行 `packaging/Trim-ReleaseLanguages.ps1`，仅精简发布目录中不使用的 WinUI `.mui` 翻译目录，保留中、英、日文资源；源文件和用户数据不受影响。

运行：

```powershell
dotnet run --project .\src\GranblueBrowser\GranblueBrowser.csproj -c Debug -r win-x64 -p:Platform=x64
```

## 加载太郎扩展

1. 准备扩展的解压目录，顶层必须存在 `manifest.json`。
2. 打开设置 → 太郎，选择该文件夹并启用。
3. 如加载未立即生效，重启应用。
4. 查看 `%LOCALAPPDATA%\GranblueBrowser\Logs` 判断扩展是否加载成功。

WebView2 可以加载 unpacked 扩展，但并非所有 Chrome API 都受支持，因此仍需针对具体扩展做兼容性验证。

## 目录

```text
src/GranblueBrowser
├─ Controls/       WebView2 宿主
├─ Interop/        透明度、老板键等 Win32 互操作
├─ Models/         设置和书签模型
├─ Services/       设置、WebView2 环境、扩展和页面定制
├─ App.xaml        应用入口与主题
├─ SettingsWindow.* 独立设置窗口
└─ MainWindow.*    主窗口及双窗口工作区
```

## 后续缓存设计

缓存层应只拦截经过白名单确认、带版本信息的静态资源。禁止缓存登录、战斗、抽卡、结算等动态接口。建议使用 `WebResourceRequested` 提供命中的本地文件，用 `WebResourceResponseReceived` 在后台原子落盘，并单独维护 SQLite 索引、校验信息和容量策略。
