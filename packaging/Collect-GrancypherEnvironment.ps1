#requires -Version 5.1
[CmdletBinding()]
param(
    [string]$AppDirectory = $PSScriptRoot,
    [string]$OutputDirectory = (Join-Path $PSScriptRoot 'EnvironmentReports')
)

$ErrorActionPreference = 'Stop'
$sections = [ordered]@{}
$issues = New-Object 'System.Collections.Generic.List[string]'
function Collect-Section([string]$Name, [scriptblock]$Read) {
    Write-Host "正在检查：$Name"
    try { $sections[$Name] = & $Read }
    catch {
        $sections[$Name] = '无法读取'
        $issues.Add($Name + ': ' + $_.Exception.GetType().Name)
    }
}
function File-Version([string]$Path) {
    if (Test-Path -LiteralPath $Path -PathType Leaf) {
        $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($Path)
        [pscustomobject]@{ File = [IO.Path]::GetFileName($Path); FileVersion = $info.FileVersion; ProductVersion = $info.ProductVersion }
    }
}
function Registry-Values([string]$Path, [string]$View = 'Registry64') {
    $base = $null; $key = $null
    try {
        $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey('LocalMachine', $View)
        $key = $base.OpenSubKey($Path)
        if ($key) {
            $result = @{}
            foreach ($name in $key.GetValueNames()) { $result[$name] = $key.GetValue($name) }
            return $result
        }
    } finally {
        if ($key) { $key.Dispose() }
        if ($base) { $base.Dispose() }
    }
}

Write-Host 'Grancypher 环境信息收集（无需管理员权限，不联网、不修改设置）'
Collect-Section '系统' {
    $os = Get-CimInstance Win32_OperatingSystem
    $reg = Registry-Values 'SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    [pscustomobject]@{
        Name = $os.Caption; DisplayVersion = $reg['DisplayVersion']
        FullBuild = "$($os.Version).$($reg['UBR'])"; Architecture = $os.OSArchitecture
        NativeArchitecture = $(if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE })
        PowerShell = $PSVersionTable.PSVersion.ToString(); CollectorProcessBits = [IntPtr]::Size * 8
        TimeZone = [TimeZoneInfo]::Local.Id
    }
}
Collect-Section 'CPU和内存' {
    $computer = Get-CimInstance Win32_ComputerSystem
    [pscustomobject]@{
        CPUs = @(Get-CimInstance Win32_Processor | Select-Object Name, NumberOfCores, NumberOfLogicalProcessors)
        PhysicalMemoryGiB = [math]::Round($computer.TotalPhysicalMemory / 1GB, 2)
    }
}
Collect-Section '显卡和显示驱动' {
    @(Get-CimInstance Win32_VideoController | ForEach-Object {
        [pscustomobject]@{
            Name = $_.Name; DriverVersion = $_.DriverVersion
            DriverDate = $(if ($_.DriverDate) { $_.DriverDate.ToString('yyyy-MM-dd') } else { $null })
            Status = $_.Status
        }
    })
}
Collect-Section '.NET安装清单' {
    $roots = @{}
    foreach ($arch in @('x64', 'x86', 'arm64')) {
        foreach ($view in @('Registry64', 'Registry32')) {
            $record = Registry-Values "SOFTWARE\dotnet\Setup\InstalledVersions\$arch" $view
            if ($record -and $record['InstallLocation']) { $roots[$arch + '|' + $record['InstallLocation']] = [string]$record['InstallLocation'] }
        }
    }
    $pf = $env:ProgramW6432
    if (-not $pf) { $pf = $env:ProgramFiles }
    if ($pf) {
        $native = $(if ($env:PROCESSOR_ARCHITEW6432) { $env:PROCESSOR_ARCHITEW6432 } else { $env:PROCESSOR_ARCHITECTURE })
        $nativeName = $(if ($native -eq 'ARM64') { 'arm64' } elseif ($native -eq 'x86') { 'x86' } else { 'x64' })
        $roots[$nativeName + '|' + (Join-Path $pf 'dotnet')] = Join-Path $pf 'dotnet'
        if ($native -eq 'ARM64') { $roots['x64|' + (Join-Path $pf 'dotnet\x64')] = Join-Path $pf 'dotnet\x64' }
    }
    if (${env:ProgramFiles(x86)}) { $roots['x86|' + (Join-Path ${env:ProgramFiles(x86)} 'dotnet')] = Join-Path ${env:ProgramFiles(x86)} 'dotnet' }
    $rows = @(
        foreach ($entry in $roots.GetEnumerator()) {
            $arch = $entry.Key.Split('|')[0]
            foreach ($family in @('sdk', 'shared\Microsoft.NETCore.App', 'shared\Microsoft.WindowsDesktop.App', 'shared\Microsoft.AspNetCore.App')) {
                $location = Join-Path $entry.Value $family
                if (Test-Path -LiteralPath $location) {
                    Get-ChildItem -LiteralPath $location -Directory | ForEach-Object {
                        [pscustomobject]@{ Architecture = $arch; Component = $family.Replace('shared\', ''); Version = $_.Name }
                    }
                }
            }
        }
    )
    @($rows | Sort-Object Architecture, Component, Version -Unique)
}
Collect-Section 'Windows App Runtime安装清单' {
    @(Get-AppxPackage -Name '*WindowsAppRuntime*' | ForEach-Object {
        [pscustomobject]@{ Name = $_.Name; Version = [string]$_.Version; Architecture = [string]$_.Architecture }
    })
}
Collect-Section 'Visual C++运行库' {
    @(
        foreach ($arch in @('x64', 'x86', 'arm64')) {
            foreach ($view in @('Registry64', 'Registry32')) {
                $record = Registry-Values "SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\$arch" $view
                if ($record) { [pscustomobject]@{ Architecture = $arch; RegistryView = $view; Version = $record['Version']; Installed = $record['Installed'] } }
            }
        }
    )
}
Collect-Section 'WebView2安装清单' {
    $locations = @()
    foreach ($pf in @(${env:ProgramFiles(x86)}, $env:ProgramW6432, $env:ProgramFiles)) {
        if ($pf) { $locations += Join-Path $pf 'Microsoft\EdgeWebView\Application' }
    }
    if ($env:LOCALAPPDATA) { $locations += Join-Path $env:LOCALAPPDATA 'Microsoft\EdgeWebView\Application' }
    @(
        foreach ($location in @($locations | Select-Object -Unique)) {
            if (Test-Path -LiteralPath $location) {
                foreach ($folder in Get-ChildItem -LiteralPath $location -Directory) {
                    File-Version (Join-Path $folder.FullName 'msedgewebview2.exe')
                }
            }
        }
    )
}
Collect-Section '程序和随包组件' {
    $found = Test-Path -LiteralPath (Join-Path $AppDirectory 'Grancypher.exe')
    $files = @('Grancypher.exe', 'Grancypher.dll', 'Microsoft.Web.WebView2.Core.dll', 'WebView2Loader.dll', 'Microsoft.WinUI.dll', 'Microsoft.WindowsAppRuntime.Bootstrap.dll', 'Microsoft.Data.Sqlite.dll', 'e_sqlite3.dll', 'WinRT.Runtime.dll')
    $config = Join-Path $AppDirectory 'Grancypher.runtimeconfig.json'
    $deps = Join-Path $AppDirectory 'Grancypher.deps.json'
    $framework = $null; $packages = @()
    if (Test-Path -LiteralPath $config) { $framework = (Get-Content -LiteralPath $config -Raw | ConvertFrom-Json).runtimeOptions }
    if (Test-Path -LiteralPath $deps) {
        $libraries = (Get-Content -LiteralPath $deps -Raw | ConvertFrom-Json).libraries
        $packages = @($libraries.PSObject.Properties | ForEach-Object { [pscustomobject]@{ Package = $_.Name; Type = $_.Value.type } })
    }
    [pscustomobject]@{
        AppFoundBesideScript = [bool]$found
        Files = @($files | ForEach-Object { File-Version (Join-Path $AppDirectory $_) })
        RuntimeConfig = $framework; DependencyPackages = $packages
    }
}
Collect-Section 'WebView2环境覆盖摘要' {
    @(
        foreach ($scope in @('Process', 'User', 'Machine')) {
            $argsValue = [Environment]::GetEnvironmentVariable('WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS', $scope)
            $folderValue = [Environment]::GetEnvironmentVariable('WEBVIEW2_BROWSER_EXECUTABLE_FOLDER', $scope)
            [pscustomobject]@{
                Scope = $scope; AdditionalArgumentsPresent = [bool]$argsValue
                BrowserFolderOverridePresent = [bool]$folderValue
                CodeCacheDisableFlagPresent = [bool]($argsValue -match '(?i)--disable-features=\S*\bConsumeCodeCacheOffThread\b')
                BackgroundFetchDisableFlagPresent = [bool]($argsValue -match '(?i)--disable-features=\S*\bBackgroundResourceFetch\b')
            }
        }
    )
}
Collect-Section '正在运行的程序和WebView2摘要' {
    @(Get-CimInstance Win32_Process -Filter "Name = 'Grancypher.exe' OR Name = 'msedgewebview2.exe'" | ForEach-Object {
        $line = $_.CommandLine
        [pscustomobject]@{
            Name = $_.Name; PID = $_.ProcessId; ParentPID = $_.ParentProcessId
            Version = $(if ($_.ExecutablePath) { ([Diagnostics.FileVersionInfo]::GetVersionInfo($_.ExecutablePath)).ProductVersion } else { $null })
            CommandLineReadable = [bool]$line
            CodeCacheDisableFlagPresent = [bool]($line -match '(?i)--disable-features=\S*\bConsumeCodeCacheOffThread\b')
            BackgroundFetchDisableFlagPresent = [bool]($line -match '(?i)--disable-features=\S*\bBackgroundResourceFetch\b')
        }
    })
}

$report = [ordered]@{
    ReportVersion = 1; GeneratedAt = [DateTimeOffset]::Now.ToString('o')
    Scope = '安装清单及运行进程摘要；不等于应用实际加载全部依赖的证明。'
    Privacy = '不收集用户名、计算机名、序列号、IP、完整路径/命令行、账号、Cookies或浏览记录；不联网、不上传、不修改配置。进程摘要可能包含其他应用的WebView2进程。'
    Sections = $sections; ReadIssues = @($issues.ToArray())
}
$utf8 = New-Object Text.UTF8Encoding($true)
try { [IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null }
catch {
    $OutputDirectory = Join-Path $env:TEMP 'Grancypher-EnvironmentReports'
    [IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
}
$baseName = 'Grancypher-Environment-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')
$jsonPath = Join-Path $OutputDirectory ($baseName + '.json')
$textPath = Join-Path $OutputDirectory ($baseName + '.txt')
$zipPath = Join-Path $OutputDirectory ($baseName + '.zip')
[IO.File]::WriteAllText($jsonPath, ($report | ConvertTo-Json -Depth 12), $utf8)
$lines = @('Grancypher 环境信息报告', "时间：$($report.GeneratedAt)", $report.Scope, $report.Privacy, '')
foreach ($entry in $sections.GetEnumerator()) {
    $lines += ('===== ' + $entry.Key + ' =====')
    $lines += ConvertTo-Json -InputObject $entry.Value -Depth 10
    $lines += ''
}
$lines += '读取问题：'
$lines += $issues.ToArray()
[IO.File]::WriteAllLines($textPath, [string[]]$lines, $utf8)
try {
    Compress-Archive -LiteralPath @($textPath, $jsonPath) -DestinationPath $zipPath
    Write-Host "检查完成。请把这个报告压缩包发给开发者：`n$zipPath" -ForegroundColor Green
} catch {
    Write-Host "报告已生成，压缩失败。请发送以下两个文件：`n$textPath`n$jsonPath" -ForegroundColor Yellow
}
Write-Host '部分信息无法读取时会记录在报告末尾，不需要为了补齐信息以管理员身份重跑。'
