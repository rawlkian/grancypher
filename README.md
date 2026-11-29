# Grancypher Rewrite

当前主分支为 **C++20 + Qt 6 + CEF 的重写版**。旧版 WinUI 3 + .NET 源码及其提交历史保存在 [`prototype`](https://github.com/rawlkian/grancypher/tree/prototype) 分支。

先运行 `bash grancypher/host/build_qt.sh` 构建最新源码，再打包便携版：`./harness/tools/package_portable.ps1 -BinaryName grancypher_qt.exe`。
安装版复用同一份运行文件：`./harness/tools/package_installer.ps1 -RuntimeDirectory <便携版目录>`，需要 Inno Setup 6。

安装向导沿用首次启动界面的蓝天飞艇插画、品牌图标与蓝色标题，提供中英文文案。
版本号统一读取 `grancypher/core/update_check.h`，两种发行包均附带 SHA-256 校验文件。

当前版本为 **1.0.22**。更新内容见 [发布说明](docs/releases/v1.0.22.md)。

发版时替换程序内更新日志正文，只展示当前版本。历次发布说明保存在 [docs/releases](docs/releases)。

Grancypher 的重写工程：以**预编译 CEF / Chromium** 为内核，重做一个面向《碧蓝幻想》的 Windows 桌面游戏浏览器。

- 旧版：WinUI 3 + WebView2 的原生外壳方案（.NET 10）
- 新版：C++20 + Qt 6 Widgets（ElaSkybound）外壳 + 进程内 CEF 156

## 目录

| 路径 | 说明 |
| --- | --- |
| `docs/00-legacy-analysis.md` | 旧版 Grancypher 的功能全景、代码结构（实测）、与 Chromium 的能力对照 |
| `docs/02-architecture.md` | 新版架构：进程模型、分工线、模块处置清单、里程碑、风险 |
| `docs/03-platform-strategy.md` | 外壳技术栈选型（跨平台 / 异形 / 扩展完整度）、Chromium 版本策略 |
| `docs/01-rewrite-scope.md` | 重写范围、优先级与验收口径 |
| `grancypher/` | 外壳层：Qt 6 Widgets + 进程内 CEF 宿主 |
| `grancypher/core/` | 数据层：设置、书签、配置管理、内核命令行（已有单测） |
| `harness/` | 树外编译验证：无 Chromium 源码也能编译并运行 core 的单测 |
| `chromium/BUILD.md` | 内核构建流程与版本锁定 |

## 原则

1. 旧仓库只读：本工程不修改、不依赖旧仓库的任何文件。
2. 行为对齐优先于代码复用：先复刻"用户感知到的行为"，再谈实现方式。
3. 用户数据可迁移：旧版的 `settings.json` / `bookmarks.json` / 配置目录结构应可导入。

## 状态

**外壳已可用：Qt 6 + 进程内 CEF 156 已跑通；数据层与主要 P1 功能均已落地。**

- 旧版源码：`github.com/rawlkian/grancypher`（私有，v0.5.6，20,511 行 C#）
- 内核路线：预编译 Chromium + 原生外壳
- 外壳技术栈：C++20 + Qt 6 Widgets（ElaSkybound）+ 进程内 CEF
- `grancypher/core/` 数据模块和宿主日志当前源码经 MinGW 重编，单测 **267 条全部通过**
  （`bash harness/build_and_test.sh`，详见 `harness/README.md`）
- 已落地：设置十一页、书签栏/管理器、侧栏（含图标管理 / 更多溢出）、
  快捷键（键盘 + **鼠标 D2** + **绑定列表 D3/D4**）、老板键、用户脚本、
  地址工具栏、扩展 popup/侧边栏（外壳自绘）
- **详细进度、验证方式与踩过的坑见 [`docs/10-rewrite-status.md`](docs/10-rewrite-status.md)**
- 备份还原、扩展角标、更新检查/安装、双视图和环境报告均已落地。
- 后续重点：使用恢复后的 Qt/CEF 工具链复验真实游戏/扩展、更新安装与交互；材质受 CEF 原生子窗口架构限制。
