# Grancypher

一个面向《碧蓝幻想》网页版本的原生 Windows 客户端。

使用 **C# / .NET 10 / WinUI 3 / WebView2**。

## 当前

- 游戏页首次绘制前隐藏 Mobage 侧栏，并按实际画布宽度裁剪窗口；右栏按钮可重新适配，双窗分别处理
- 返回、刷新、主页和书签快捷入口
- 导航区顶部的速达按钮：右键保存当前网址，左键或绑定的“速达键”打开；关于入口位于工具区“更多”菜单
- 各配置文件独立记忆窗口位置与速达网址；重新启动恢复位置，显示器断开时自动调整到可见屏幕
- 侧边栏窗口置顶按钮，右键可设定太郎窗口是否跟随置顶
- 可编辑的本地书签数据
- 同一窗口内的双 WebView 模式
- 独立设置窗口，左侧快速导航，按功能分组
- 向导窗口按系统 DPI 和可用屏幕空间自适应；设置中可切换独立窗口的高分辨率尺寸适配
- 系统代理、直连、手动代理三种配置模型
- 浏览器与弹出窗口透明度（设置窗口不受影响）
- 亮色、暗色和跟随系统主题共用强调色，提供清新彩虹七色预设与自定义颜色
- 侧栏宽度可设为 28–68px（默认 34px），聚合书签随侧栏一起缩放；非聚合书签栏大小可设为 75%–200%（默认 100%），图标、文字、间距及面板同步调整
- 两列表格式快捷键管理：键盘、鼠标右键、中键和侧键（Mouse4 / Mouse5）可绑定导航、显示、书签等功能，同一功能支持多组快捷键；原生鼠标监听覆盖 WebView2，已绑定时拦截默认鼠标操作。更多侧键可通过鼠标驱动映射为键盘按键后录入
- 书签栏可聚合到侧边栏、独立悬浮，或置于游戏浏览器顶部/底部；内嵌模式支持图标/完整显示和最多三行滚动
- 顶部/底部书签栏共享侧边栏材质与按钮样式，提供书签总入口和收藏按钮；每行 24px，图标 16px、文字 12px，全部按钮一起换行，后续行从最左侧开始；完整模式按文字宽度排列，超过五个全角字的宽度显示省略号
- 多用户配置：使用 `Grancypher.exe --profile 用户名` 启动独立设置与 Cookies，多个配置可指向同一个缓存目录
- 工具区顶部的账户按钮支持新建配置、用已有配置启动新实例和删除配置；默认配置及正在使用的配置不能删除
- 用户配置默认保存在程序目录的 `Profiles/账户名`。在设置中选择目录时，已有 `settings.json` 会切换到该目录及其 `WebView2` Cookies；空目录可选择迁移当前配置与 Cookies（迁移成功后删除旧目录），或创建不带旧 Cookies 的新配置。用户配置备份不含 Cookies、书签和保存路径，还原始终覆盖当前账户的设置文件并保留原登录资料。缓存可选择是否复制到新目录；复制时显示文件进度，完成后确认重启。删除账户前会检查缓存是否与其他账户共用。
- 应用界面默认使用微软雅黑；设置、向导、账户菜单及操作提示支持简体中文、繁体中文、英语、日语，不改动游戏网页字体
- 程序设置与书签可分别备份、还原，互不混入对方的备份文件
- 太郎插件目录选择与 unpacked Chromium 扩展加载
- 从本地添加、启停、重新读取、删除 `.user.js` 用户脚本；列表保存脚本文件路径、名称和版本；脚本注册的菜单命令显示在右侧“更多 → 用户脚本”中
- JSON 设置持久化和基础日志；工具区“更多”可开启 Debug 模式，跨重启持续记录到当前配置目录的 `Logs/debug.log`，手动关闭后可直接打开日志或所在文件夹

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

太郎窗口会按账户配置记住关闭前的普通窗口大小；吸附时保留太郎窗口自己的高度。
太郎原生“开启侧边栏”和“开启窗口栏”右键菜单在 Grancypher 中隐藏，请使用工具区太郎按钮打开窗口。
Boss 血量、状态、特殊槽、贡献和战斗结束消息通过兼容桥接更新，无需自己操作后才刷新。
桥接当前需要太郎窗口处于打开状态。详见[兼容性检查记录](docs/Tarou-WebView2-Compatibility.md)。

## 目录

```text
src/GranblueBrowser
├─ Controls/       WebView2 宿主
├─ Interop/        透明度、老板键等 Win32 交互操作
├─ Models/         设置和书签模型
├─ Services/       设置、WebView2 环境、扩展和页面定制
├─ App.xaml        应用入口与主题
├─ SettingsWindow.* 独立设置窗口
└─ MainWindow.*    主窗口及双窗口工作区
```

## 后续缓存设计

缓存层应只拦截经过白名单确认、带版本信息的静态资源。禁止缓存登录、战斗、抽卡、结算等动态接口。建议使用 `WebResourceRequested` 提供命中的本地文件，用 `WebResourceResponseReceived` 在后台原子落盘，并单独维护 SQLite 索引、校验信息和容量策略。
