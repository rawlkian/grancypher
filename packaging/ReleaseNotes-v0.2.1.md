# Grancypher v0.2.1

本次小版本新增账户配置管理，并补全界面翻译、统一默认字体。

## 更新内容

- 工具区最上方新增账户按钮，使用指定 SVG 图标，支持新建账户配置、用已有配置打开新实例及删除配置。
- 默认配置和正在使用的配置不能删除；多实例继续可用。
- 设置按账户存放于程序目录的 `Profiles/账户名/settings.json`，新账户 Cookies 存放于同目录的 `WebView2` 子文件夹。
- 旧版 `settings.json` 和 `settings.账户名.json` 在首次打开对应账户时自动迁移，保留原有 Cookies 路径与登录资料。升级前请关闭全部旧版实例。
- 删除账户时，在整体确认后直接删除整个配置文件夹及 Cookies 资料，不再单独询问 Cookies，也不移入 DeletedProfiles。
- 删除前检查缓存是否与其他配置（包括默认配置）共用。共用缓存保留，独占缓存可选择一并删除；额外检查路径和其他账户资料，避免误删。
- 补全账户菜单、配置与备份说明、鼠标快捷键提示及动态状态文字的繁体中文、英语和日语翻译。
- 应用界面默认使用微软雅黑，图标字体及游戏网页字体保持原有用途。

## 下载与依赖

- `Grancypher-v0.2.1-Portable-win-x64.zip`：绿色便携版，解压后运行目录内的 `Grancypher.exe`，保留完整目录。
- `Grancypher-v0.2.1-Setup-win-x64.exe`：当前用户安装版，无需管理员权限。
- `SHA256SUMS.txt`：发行文件的 SHA-256 校验值。

两个包不包含个人设置、Cookies、缓存或调试文件。支持 Windows 10 1809 及以上 x64 环境。

运行时不捆绑：需要 .NET 10 Runtime (x64)、Windows App SDK Runtime 2.5.1 (x64)、Microsoft Visual C++ Redistributable (x64) 和 Microsoft Edge WebView2 Evergreen Runtime。详情见包内 `Prerequisites.txt`。

Release 构建及账户/翻译隔离测试通过；界面交互仍建议实际试用确认。
