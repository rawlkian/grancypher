# Clean runtime-only portable distribution. No profiles, logs or test fixtures.
[CmdletBinding()]
param([string]$BinaryName = 'grancypher_qt.exe', [switch]$StageOnly)
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot)
$source = Join-Path $repo 'harness/out'
$stamp = [TimeZoneInfo]::ConvertTimeBySystemTimeZoneId([DateTime]::UtcNow, 'China Standard Time').ToString('yyyyMMdd-HHmmss')
$versionHeader = Get-Content -LiteralPath (Join-Path $repo 'grancypher/core/update_check.h') -Raw
if ($versionHeader -notmatch 'kAppVersion\[\]\s*=\s*"([0-9.]+)"') { throw 'App version missing.' }
$version = $Matches[1]
$name = "Grancypher-v$version-Portable-win-x64-$stamp"
$destination = Join-Path $repo "dist/$name"
New-Item -ItemType Directory -Path $destination | Out-Null
Copy-Item -LiteralPath (Join-Path $source $BinaryName) -Destination (Join-Path $destination 'Grancypher.exe')
$runtime = @('crash_reporter.cfg',
    'libcef.dll', 'chrome_elf.dll', 'icudtl.dat', 'resources.pak',
    'chrome_100_percent.pak', 'chrome_200_percent.pak', 'v8_context_snapshot.bin',
    'd3dcompiler_47.dll', 'dxcompiler.dll', 'vk_swiftshader.dll', 'vulkan-1.dll',
    'vk_swiftshader_icd.json', 'Qt6Core.dll', 'Qt6Gui.dll', 'Qt6Widgets.dll',
    'Qt6Network.dll', 'libstdc++-6.dll', 'libgcc_s_seh-1.dll', 'libwinpthread-1.dll')
foreach ($file in $runtime) {
    Copy-Item -LiteralPath (Join-Path $source $file) -Destination $destination
}
foreach ($folder in @('platforms', 'styles', 'imageformats', 'tls', 'translations')) {
    Copy-Item -LiteralPath (Join-Path $source $folder) -Destination $destination -Recurse
}
$localeDirectory = Join-Path $destination 'locales'
New-Item -ItemType Directory -Path $localeDirectory | Out-Null
# CEF must have English fallback plus all four application UI languages.
# Retain each locale's grammatical-gender packs as well as its main pack.
foreach ($locale in @('en-US', 'zh-CN', 'zh-TW', 'ja')) {
    foreach ($pack in Get-ChildItem -LiteralPath (Join-Path $source 'locales') -Filter "$locale*.pak" -File) {
        Copy-Item -LiteralPath $pack.FullName -Destination $localeDirectory
    }
    if (-not (Test-Path -LiteralPath (Join-Path $localeDirectory "$locale.pak"))) {
        throw "Missing required CEF locale: $locale"
    }
}
$assets = Join-Path $destination 'assets'
New-Item -ItemType Directory -Path $assets | Out-Null
foreach ($file in @('granblue_logo.png', 'grancypher_icon.png', 'welcome_sidebar.png')) {
    Copy-Item -LiteralPath (Join-Path $source "assets/$file") -Destination $assets
}
'Grancypher portable data mode' | Set-Content -LiteralPath (Join-Path $destination 'portable.flag') -Encoding ascii
@'
[Paths]
Prefix=.
Plugins=.
Translations=translations
'@ | Set-Content -LiteralPath (Join-Path $destination 'qt.conf') -Encoding ascii
@'
Grancypher 绿色便携版（Windows x64）
版本状态：1.0.0 内测版
构建日期：__BUILD_DATE__

旧版升级说明
本次为 Qt 6 + Chromium（CEF）重写版，无法通过旧版程序内自动更新。
请从 GitHub 下载完整发行包并重新安装，不要只替换主程序。
迁移前请备份配置与书签；旧版登录资料可能需要重新登录。
发行页面：https://github.com/rawlkian/grancypher-release/releases/tag/v1.0.0

使用方法
1. 将整个压缩包解压到一个可写文件夹，不要直接在压缩包内运行。
2. 双击 Grancypher.exe，无需安装，也不需要额外安装 Qt 或 CEF。
3. 配置、书签、缓存和崩溃报告保存在同目录 Data 文件夹内。
4. 移动或备份时，请先完全退出程序，再复制整个文件夹（包含 Data）。

同目录的 portable.flag 用于启用便携模式，请保留。
本包不包含已有账户、登录状态、书签或测试数据。

悬浮书签紧凑模式
设置 → 书签 → 书签栏形态选择“悬浮窗”，显示方式选择“紧凑（悬停展开）”。
平时仅显示图标，鼠标移入后横向展开，移出后收起；菜单打开时保持展开。

本次更新
- 按钮、菜单和列表选中高亮改为边缘渐淡的柔和光晕。
- 主页地址新增“官服”和“Steam服”预设按钮。
- 新增具体显卡下拉选择，支持指定核显或独显，并报告实际 GPU 渲染状态。
- 减少页面尺寸检测、扩展配置解析、角标更新、界面重绘和实例激活的重复开销。
- 修复双视图握柄居中及新窗口图标大小。
- 修复关闭其他主窗口后，太郎侧栏转窗口导致程序崩溃的问题。
- 修复侧栏分区无法继续压缩收纳图标，以及弹窗初始化尺寸被覆盖的问题。
- 侧栏图标按包含外边框的可见区域居中，统一书签、工具和插件图标中心线。
- 修复窗口大小与位置记忆，避免重开时边框换算造成缩小和偏移。
- 重排账户配置管理与图标管理布局；配置提供独立勾选框、批量选择及删除保护。
- 按照界面标注精简游戏设置说明，优化启动时窗口布局及游戏加载前的闪白。
- 修复 Mica、Acrylic、Mica Alt 激活时标题栏变成系统强调色的问题。
- 网页旁改为旧版式细边线；强调色新增彩虹色卡及自定义颜色选择。
- 自定义颜色选择器沿用主程序的背景材质、主题、输入框与按钮样式。
- 移除独立的扩展侧边栏按钮，更新插件管理及未置顶状态图标。
- 精简未使用的启动器和其他语言资源，保留程序支持的中、英、日语言。
- 恢复独立账户配置图标、账户菜单和管理窗口，新建后立即启动。
- 修正默认启动项、配置重命名及多选删除保护。
- 拖动或重新适配窗口不再触发游戏的自动重载，保留手动刷新。
- 系统统一处理外边框与外圆角，采用细边线并平滑网页底角。
- 对齐旧版悬浮书签的紧凑模式、吸附拖动、拖放排序与拖入固定。
- 修正展开位置、自动换边、屏幕约束、容量更新和缩放宽度写回。
- 修正文件夹图标、侧栏及分窗握柄对齐，优化书签编辑与右键菜单。
- 包含本轮其他缓存清理、Mobage 跳转和窗口边缘修复。

SHA256SUMS.txt 可用于校验程序及运行文件；第三方说明位于 licenses。
'@.Replace('__BUILD_DATE__', (Get-Date -Format 'yyyy-MM-dd')) | Set-Content -LiteralPath (Join-Path $destination '使用说明.txt') -Encoding utf8
$licenses = Join-Path $destination 'licenses'
New-Item -ItemType Directory -Path $licenses | Out-Null
Copy-Item -LiteralPath (Join-Path $repo 'third_party/ElaSkybound/LICENSE') -Destination (Join-Path $licenses 'ElaSkybound.txt')
Copy-Item -LiteralPath (Join-Path $repo 'third_party/ElaSkybound/vendor/ELA_LICENSE') -Destination (Join-Path $licenses 'ElaWidgetTools.txt')
$sdk = 'D:/GrancypherToolchain/cef_binary_156.0.14+g4fa4ab5+chromium-156.0.8078.48_windows64_minimal'
Copy-Item -LiteralPath (Join-Path $sdk 'LICENSE.txt') -Destination (Join-Path $licenses 'CEF.txt')
Copy-Item -LiteralPath (Join-Path $sdk 'CREDITS.html') -Destination (Join-Path $licenses 'Chromium-Credits.html')
$qt = 'D:/Qt/6.8.3/mingw_64'
foreach ($file in @('qtbase-6.8.3.spdx.json', 'qttranslations-6.8.3.spdx.json')) {
    Copy-Item -LiteralPath (Join-Path $qt "sbom/$file") -Destination $licenses
}
$mingw = 'D:/Qt/Tools/mingw1310_64/licenses'
Copy-Item -LiteralPath (Join-Path $mingw 'gcc/COPYING3.LIB') -Destination (Join-Path $licenses 'LGPL-3.0.txt')
Copy-Item -LiteralPath (Join-Path $mingw 'gcc/COPYING3') -Destination (Join-Path $licenses 'GPL-3.0.txt')
Copy-Item -LiteralPath (Join-Path $mingw 'gcc/COPYING.RUNTIME') -Destination (Join-Path $licenses 'GCC-Runtime-Exception.txt')
Copy-Item -LiteralPath (Join-Path $mingw 'winpthreads/COPYING') -Destination (Join-Path $licenses 'winpthreads.txt')
$hashes = Get-ChildItem -LiteralPath $destination -File -Recurse | Sort-Object FullName | ForEach-Object {
    $relative = $_.FullName.Substring($destination.Length + 1).Replace([char]92, [char]47)
    '{0}  {1}' -f (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLowerInvariant(), $relative
}
$hashes | Set-Content -LiteralPath (Join-Path $destination 'SHA256SUMS.txt') -Encoding utf8
if (-not $StageOnly) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = Join-Path (Split-Path $destination) "$name.zip"
    [IO.Compression.ZipFile]::CreateFromDirectory($destination, $archive, [IO.Compression.CompressionLevel]::Optimal, $true)
    $digest = (Get-FileHash -LiteralPath $archive -Algorithm SHA256).Hash.ToLowerInvariant()
    "$digest  $name.zip" | Set-Content -LiteralPath "$archive.sha256" -Encoding ascii
    Write-Output $archive
}
Write-Output $destination
