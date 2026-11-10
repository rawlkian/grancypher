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
版本：__VERSION__
构建日期：__BUILD_DATE__

旧版升级说明
本次为 Qt 6 + Chromium（CEF）重写版，无法通过旧版程序内自动更新。
请从 GitHub 下载完整发行包并重新安装，不要只替换主程序。
迁移前请备份配置与书签；旧版登录资料可能需要重新登录。
发行页面：https://github.com/rawlkian/grancypher-release/releases/tag/v__VERSION__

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
- 太郎：支持设置默认启动方式（侧边栏 / 弹出窗口）；弹窗与主窗体融为一体，同时激活、最小化、置顶。
- 太郎：侧边栏可直接左右拖放调节大小，顶部标题栏改为通过太郎图标开启/关闭。
- 太郎：弹窗模式支持 Ctrl + 滚轮缩放页面；新增背景自定义与透明度。
- 自动页面裁切：新增全局开关和适用场景开关。
- 修复游戏界面静音、伪装 Chrome.exe 时的启动与重启循环、书签栏图标清晰度、插件图标置顶和拖拽重置侧栏大小等问题。
- 版本更新后第一次打开会显示更新日志；也可在“关于 Grancypher”中随时查看。

SHA256SUMS.txt 可用于校验程序及运行文件；第三方说明位于 licenses。
'@.Replace('__VERSION__', $version).Replace('__BUILD_DATE__', (Get-Date -Format 'yyyy-MM-dd')) | Set-Content -LiteralPath (Join-Path $destination '使用说明.txt') -Encoding utf8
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
