#requires -Version 5.1
<#
.SYNOPSIS
Checks Grancypher runtime prerequisites and network connectivity without changing settings.
.EXAMPLE
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\Test-GrancypherEnvironment.ps1
.EXAMPLE
.\Test-GrancypherEnvironment.ps1 -AppDirectory 'D:\Apps\Grancypher' -ProxyUri http://127.0.0.1:7890
#>
[CmdletBinding()]
param(
    [string]$AppDirectory = '',
    [ValidateSet('Auto', 'x64', 'arm64')][string]$Architecture = 'Auto',
    [ValidateSet('System', 'Direct', 'Manual')][string]$ProxyMode = 'System',
    [uri]$ProxyUri,
    [ValidateRange(1, 60)][int]$TimeoutSeconds = 8,
    [switch]$SkipNetwork,
    [string]$OutputDirectory = (Join-Path $env:TEMP 'Grancypher-Diagnostics')
)

$ErrorActionPreference = 'Stop'
$checks = New-Object 'System.Collections.Generic.List[object]'
$utf8 = New-Object System.Text.UTF8Encoding($true)
function Add-Check {
    param([string]$Category, [string]$Name, [string]$Status, [string]$Detail, [string]$Advice = '')
    $checks.Add([pscustomobject]@{ Category = $Category; Name = $Name; Status = $Status; Detail = $Detail; Advice = $Advice })
    Write-Host ('[{0}] {1}: {2}' -f $Status, $Name, $Detail)
}
function Read-Registry {
    param([Microsoft.Win32.RegistryHive]$Hive, [Microsoft.Win32.RegistryView]$View, [string]$Path)
    $base = $null; $key = $null
    try {
        $base = [Microsoft.Win32.RegistryKey]::OpenBaseKey($Hive, $View)
        $key = $base.OpenSubKey($Path)
        if ($null -eq $key) { return }
        $values = @{}
        foreach ($name in $key.GetValueNames()) { $values[$name] = $key.GetValue($name) }
        return $values
    } finally {
        if ($key) { $key.Dispose() }; if ($base) { $base.Dispose() }
    }
}
function Get-PeArchitecture {
    param([string]$Path)
    $reader = New-Object IO.BinaryReader([IO.File]::OpenRead($Path))
    try {
        if ($reader.ReadUInt16() -ne 0x5A4D) { throw '不是有效的 PE 文件' }
        $reader.BaseStream.Position = 0x3C
        $offset = $reader.ReadInt32()
        $reader.BaseStream.Position = $offset
        if ($reader.ReadUInt32() -ne 0x4550) { throw 'PE 签名无效' }
        switch ($reader.ReadUInt16()) {
            0x8664 { return 'x64' }
            0xAA64 { return 'arm64' }
            0x014C { return 'x86' }
            default { throw '无法识别 PE 架构' }
        }
    } finally { $reader.Dispose() }
}

if ($env:OS -ne 'Windows_NT') { throw '本脚本仅支持 Windows。' }
if ($ProxyUri) {
    if ($ProxyUri.Scheme -ne 'http' -or $ProxyUri.UserInfo -or $ProxyUri.AbsolutePath -ne '/' -or $ProxyUri.Query -or $ProxyUri.Fragment) {
        throw 'ProxyUri 请使用不带用户名、密码或路径的 HTTP 代理地址，例如 http://127.0.0.1:7890。SOCKS/PAC 请在 Grancypher 内单独测试。'
    }
    $ProxyMode = 'Manual'
}
if ($ProxyMode -eq 'Manual' -and -not $ProxyUri) { throw 'Manual 模式需要指定 -ProxyUri。' }
if (-not $AppDirectory) { $AppDirectory = $PSScriptRoot }
$AppDirectory = [IO.Path]::GetFullPath($AppDirectory)
$exe = Join-Path $AppDirectory 'Grancypher.exe'
$appArch = $null
Write-Host 'Grancypher 运行环境检查（PASS=通过，FAIL=不满足，WARN=需关注，INFO=信息）'
if (Test-Path -LiteralPath $exe -PathType Leaf) {
    try {
        $appArch = Get-PeArchitecture $exe
        $version = [Diagnostics.FileVersionInfo]::GetVersionInfo($exe).ProductVersion
        Add-Check '程序' 'Grancypher' 'PASS' ("版本 $version；架构 $appArch")
    } catch { Add-Check '程序' 'Grancypher' 'WARN' $_.Exception.Message }
} else { Add-Check '程序' 'Grancypher' 'INFO' '未发现程序文件，仅检查系统；可用 -AppDirectory 指定程序目录。' }
if ($Architecture -eq 'Auto') {
    $Architecture = 'x64'
    if ($appArch -in @('x64', 'arm64')) { $Architecture = $appArch }
}
if ($appArch -and $appArch -ne $Architecture) {
    Add-Check '程序' '检测架构' 'FAIL' "程序为 $appArch，但选择了 $Architecture。" '请使用 Auto 或指定程序对应架构。'
}
Add-Check '系统' '检测目标' 'INFO' "$Architecture；PowerShell $($PSVersionTable.PSVersion)；进程 $([IntPtr]::Size * 8) 位"
try {
    $os = Get-CimInstance Win32_OperatingSystem
    $current = Read-Registry LocalMachine Registry64 'SOFTWARE\Microsoft\Windows NT\CurrentVersion'
    $build = [int]$os.BuildNumber
    $nativeArch = [string]$env:PROCESSOR_ARCHITEW6432
    if (-not $nativeArch) { $nativeArch = [string]$env:PROCESSOR_ARCHITECTURE }
    $status = 'PASS'; if ($build -lt 17763) { $status = 'FAIL' }
    Add-Check '系统' 'Windows 版本' $status ("$($os.Caption)；$($current['DisplayVersion'])；$($os.Version).$($current['UBR'])；$nativeArch") '最低 Windows 10 1809 / build 17763。'
    $compatible = ($Architecture -eq 'arm64' -and $nativeArch -eq 'ARM64') -or
        ($Architecture -eq 'x64' -and ($nativeArch -eq 'AMD64' -or ($nativeArch -eq 'ARM64' -and $build -ge 22000)))
    $status = 'PASS'; if (-not $compatible) { $status = 'FAIL' }
    Add-Check '系统' '系统架构兼容性' $status "系统 $nativeArch；程序 $Architecture" 'ARM64 程序需要 ARM64 Windows；ARM64 上运行 x64 程序需要 Windows 11 的模拟支持。'
} catch { Add-Check '系统' 'Windows 版本/架构' 'WARN' $_.Exception.Message }

# Respect the published app's minimum patch instead of accepting any .NET 10 patch.
$dotnetMinimum = [version]'10.0.0'
$needsDotnet = $true
$config = Join-Path $AppDirectory 'Grancypher.runtimeconfig.json'
try {
    if (Test-Path -LiteralPath $config) {
        $options = (Get-Content -LiteralPath $config -Raw | ConvertFrom-Json).runtimeOptions
        $frameworks = @($options.framework) + @($options.frameworks)
        $framework = @($frameworks | Where-Object { $_ -and $_.name -eq 'Microsoft.NETCore.App' })
        if ($framework.Count) { $dotnetMinimum = [version]$framework[0].version }
        elseif (@($options.includedFrameworks | Where-Object { $_.name -eq 'Microsoft.NETCore.App' }).Count) {
            $included = @($options.includedFrameworks | Where-Object { $_.name -eq 'Microsoft.NETCore.App' })
            $dotnetMinimum = [version]$included[0].version
            $needsDotnet = $false
        } else { throw 'runtimeconfig 中未找到 .NETCore.App 运行时信息。' }
    } elseif (Test-Path -LiteralPath $exe) {
        Add-Check '程序' '.NET 配置文件' 'WARN' '程序目录缺少 Grancypher.runtimeconfig.json，无法确认实际运行要求。' '请重新完整解压发行包。'
    }
} catch { Add-Check '依赖' '.NET 配置' 'WARN' $_.Exception.Message }
try {
    $versions = @()
    $roots = @()
    foreach ($view in @('Registry64', 'Registry32')) {
        $installed = Read-Registry LocalMachine $view "SOFTWARE\dotnet\Setup\InstalledVersions\$Architecture"
        if ($installed -and $installed['InstallLocation']) { $roots += [string]$installed['InstallLocation'] }
    }
    $programFiles = $env:ProgramW6432
    if (-not $programFiles) { $programFiles = $env:ProgramFiles }
    $standardRoot = Join-Path $programFiles 'dotnet'
    if ($nativeArch -eq 'ARM64' -and $Architecture -eq 'x64') { $standardRoot = Join-Path $standardRoot 'x64' }
    $roots += $standardRoot
    foreach ($root in @($roots | Select-Object -Unique)) {
        $hostExe = Join-Path $root 'dotnet.exe'
        if (-not (Test-Path -LiteralPath $hostExe)) { continue }
        if ((Get-PeArchitecture $hostExe) -ne $Architecture) { continue }
        $shared = Join-Path $root 'shared\Microsoft.NETCore.App'
        if (Test-Path -LiteralPath $shared) {
            foreach ($folder in Get-ChildItem -LiteralPath $shared -Directory) {
                $parsed = $null
                if ([version]::TryParse($folder.Name, [ref]$parsed) -and
                    (Test-Path -LiteralPath (Join-Path $folder.FullName 'coreclr.dll'))) { $versions += $parsed }
            }
        }
    }
    $versions = @($versions | Sort-Object -Unique)
    $suitable = @($versions | Where-Object { $_.Major -eq $dotnetMinimum.Major -and $_.Minor -eq $dotnetMinimum.Minor -and $_ -ge $dotnetMinimum })
    $status = 'FAIL'; if ($suitable.Count -or -not $needsDotnet) { $status = 'PASS' }
    $detail = "已安装 $Architecture 版本：$($versions -join ', ')；要求 $dotnetMinimum 同系列或更新补丁。"
    if (-not $needsDotnet) {
        $detail = "此程序自包含 .NET $dotnetMinimum，无需另装系统 .NET；系统 $Architecture 版本：$($versions -join ', ')。"
        foreach ($file in @('coreclr.dll', 'hostfxr.dll', 'hostpolicy.dll')) {
            if (-not (Test-Path -LiteralPath (Join-Path $AppDirectory $file))) {
                $status = 'FAIL'; $detail += " 缺少自包含运行库文件 $file。"
            }
        }
    }
    Add-Check '依赖' '.NET Runtime' $status $detail 'https://dotnet.microsoft.com/download/dotnet/10.0 （安装匹配架构的 Runtime；无需 SDK）'
} catch { Add-Check '依赖' '.NET Runtime' 'WARN' $_.Exception.Message }

# The 2.5.1 NuGet package identifies Microsoft.WindowsAppRuntime.2, version 2.5.1.0.
# Only packages registered for the current user can satisfy this user's launch.
try {
    $packages = @(Get-AppxPackage -Name 'Microsoft.WindowsAppRuntime*' -ErrorAction Stop)
    $listed = @($packages | ForEach-Object { "$($_.Name) $($_.Version) [$($_.Architecture)]" })
    $matching = @($packages | Where-Object {
        $_.Name -eq 'Microsoft.WindowsAppRuntime.2' -and
        $_.PublisherId -eq '8wekyb3d8bbwe' -and
        [string]$_.Architecture -eq $Architecture -and [version]$_.Version -ge [version]'2.5.1.0' -and
        [string]$_.Status -eq 'Ok'
    })
    $status = 'FAIL'; if ($matching.Count) { $status = 'PASS' }
    Add-Check '依赖' 'Windows App SDK Runtime' $status ("要求 2.5.1.0+ / $Architecture；当前用户已注册：$($listed -join '; ')") 'https://learn.microsoft.com/windows/apps/windows-app-sdk/downloads （安装 Runtime 2.5.1 或同系列更新版）'
} catch { Add-Check '依赖' 'Windows App SDK Runtime' 'WARN' $_.Exception.Message '请使用 Windows PowerShell 5.1 重试，或手动核对运行库。' }
try {
    $vc = @()
    foreach ($view in @('Registry64', 'Registry32')) {
        $entry = Read-Registry LocalMachine $view "SOFTWARE\Microsoft\VisualStudio\14.0\VC\Runtimes\$Architecture"
        if ($entry -and $entry['Installed'] -eq 1 -and $entry['Version']) { $vc += [string]$entry['Version'] }
    }
    $vc = @($vc | Select-Object -Unique)
    $status = 'FAIL'; if ($vc.Count) { $status = 'PASS' }
    Add-Check '依赖' 'Visual C++ Redistributable' $status ("$Architecture；已安装：$($vc -join ', ')（安装记录检查，建议保持最新受支持版本）") "https://aka.ms/vc14/vc_redist.$Architecture.exe"
} catch { Add-Check '依赖' 'Visual C++ Redistributable' 'WARN' $_.Exception.Message }
try {
    $webview = @()
    $clientId = '{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
    foreach ($hive in @('CurrentUser', 'LocalMachine')) {
        foreach ($view in @('Registry64', 'Registry32')) {
            $entry = Read-Registry $hive $view "SOFTWARE\Microsoft\EdgeUpdate\Clients\$clientId"
            $parsed = $null
            if ($entry -and [version]::TryParse([string]$entry['pv'], [ref]$parsed) -and $parsed -gt [version]'0.0') {
                $webview += "$parsed ($hive/$view)"
            }
        }
    }
    $status = 'FAIL'; if ($webview.Count) { $status = 'PASS' }
    Add-Check '依赖' 'WebView2 Evergreen Runtime' $status ("已安装：$($webview -join '; ')；注册表安装记录检查。") 'https://developer.microsoft.com/microsoft-edge/webview2/ （Edge 浏览器本身不能代替 Evergreen Runtime）'
    foreach ($variable in @('WEBVIEW2_BROWSER_EXECUTABLE_FOLDER', 'WEBVIEW2_RELEASE_CHANNEL_PREFERENCE', 'WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS', 'DOTNET_ROOT', 'DOTNET_ROOT_X64', 'DOTNET_ROOT_ARM64')) {
        if ([Environment]::GetEnvironmentVariable($variable)) {
            Add-Check '依赖' '运行时环境覆盖' 'WARN' "$variable 已设置（不输出内容）；可能改变运行库选择或代理行为。"
        }
    }
} catch { Add-Check '依赖' 'WebView2 Evergreen Runtime' 'WARN' $_.Exception.Message }

if ($SkipNetwork) { Add-Check '网络' '网络检查' 'INFO' '按 -SkipNetwork 跳过。' }
else {
    Add-Check '网络' 'HTTPS 代理模式' 'INFO' "$ProxyMode；DNS/TCP 测试始终直连，HTTPS 使用选定代理。" '脚本不读取账户设置；PAC、SOCKS 及 WebView2 的代理行为需在应用内验证。'
    $proxy = $null
    if ($ProxyMode -eq 'System') { $proxy = [Net.WebRequest]::GetSystemWebProxy() }
    elseif ($ProxyMode -eq 'Manual') { $proxy = New-Object Net.WebProxy($ProxyUri) }
    try {
        $adapters = @(Get-NetAdapter -ErrorAction Stop | Where-Object Status -eq 'Up')
        Add-Check '网络' '活动网卡' 'INFO' (($adapters | ForEach-Object { "$($_.InterfaceDescription) / $($_.LinkSpeed)" }) -join '; ')
        $dnsServers = @(Get-DnsClientServerAddress -ErrorAction Stop | Where-Object { $_.ServerAddresses.Count } | ForEach-Object { $_.ServerAddresses } | Select-Object -Unique)
        Add-Check '网络' 'DNS 服务器' 'INFO' ($dnsServers -join ', ')
    } catch { Add-Check '网络' '网卡/DNS 配置' 'WARN' $_.Exception.Message }
    $targets = @(
        @{ Name = '游戏主页'; Url = 'https://game.granbluefantasy.jp/' },
        @{ Name = '游戏静态资源 CDN'; Url = 'https://prd-game-a-granbluefantasy.akamaized.net/' },
        @{ Name = 'GitHub 更新 API'; Url = 'https://api.github.com/repos/rawlkian/grancypher-release/releases/latest' },
        @{ Name = 'GitHub 发布页面'; Url = 'https://github.com/rawlkian/grancypher-release/releases' }
    )
    $oldTls = [Net.ServicePointManager]::SecurityProtocol
    try {
        [Net.ServicePointManager]::SecurityProtocol = $oldTls -bor [Net.SecurityProtocolType]::Tls12
        foreach ($target in $targets) {
            $uri = [uri]$target.Url
            $watch = [Diagnostics.Stopwatch]::StartNew()
            try {
                $dnsTask = [Net.Dns]::GetHostAddressesAsync($uri.DnsSafeHost)
                if (-not $dnsTask.Wait($TimeoutSeconds * 1000)) { throw 'DNS 查询超时' }
                $addresses = @($dnsTask.Result)
                if (-not $addresses.Count) { throw 'DNS 无地址返回' }
                Add-Check '网络' "$($target.Name) DNS" 'PASS' ("$($uri.Host)：$($addresses -join ', ')；$($watch.ElapsedMilliseconds) ms")
            } catch { Add-Check '网络' "$($target.Name) DNS" 'WARN' $_.Exception.GetBaseException().Message }
            # Connecting to a resolved IP keeps this TCP timeout independent of DNS delays.
            if ($addresses -and $dnsTask.IsCompleted -and -not $dnsTask.IsFaulted) {
                $tcp = New-Object Net.Sockets.TcpClient($addresses[0].AddressFamily)
                $watch.Restart()
                try {
                    $connect = $tcp.ConnectAsync($addresses[0], 443)
                    if (-not $connect.Wait($TimeoutSeconds * 1000)) { throw '直连 TCP 443 超时' }
                    Add-Check '网络' "$($target.Name) TCP" 'PASS' "直连 $($addresses[0]):443；$($watch.ElapsedMilliseconds) ms"
                } catch { Add-Check '网络' "$($target.Name) TCP" 'WARN' $_.Exception.GetBaseException().Message '若 HTTPS 代理测试通过，直连失败不表示应用无法联网；这里只测试 DNS 返回的首个 IP。' }
                finally { $tcp.Dispose() }
            }
            $addresses = $null
            $response = $null; $request = $null
            $watch.Restart()
            try {
                $request = [Net.HttpWebRequest]::Create($uri)
                $request.Method = 'HEAD'
                $request.UserAgent = 'Grancypher-EnvironmentCheck/1.0'
                $request.Accept = '*/*'
                $request.AllowAutoRedirect = $false
                $request.Timeout = $TimeoutSeconds * 1000
                $request.ReadWriteTimeout = $TimeoutSeconds * 1000
                $request.Proxy = $proxy
                try { $response = $request.GetResponse() }
                catch [Net.WebException] {
                    if ($_.Exception.Response) { $response = $_.Exception.Response } else { throw }
                }
                $code = [int]$response.StatusCode
                $status = 'PASS'; if ($code -ge 400) { $status = 'WARN' }
                Add-Check '网络' "$($target.Name) HTTPS" $status ("HTTP $code；$($watch.ElapsedMilliseconds) ms；$ProxyMode 模式；TLS 证书验证开启。") '3xx 表示起始站点可达，未检查重定向目标；4xx/5xx 表示已收到 HTTP 响应，可能是 HEAD 限制、CDN 根路径无内容、限流或服务异常。'
            } catch { Add-Check '网络' "$($target.Name) HTTPS" 'WARN' $_.Exception.GetBaseException().Message '检查代理、防火墙、系统时间及证书；本检查不验证登录、游戏 API、所有资源或更新文件下载。' }
            finally {
                if ($response) { $response.Close() }
                if ($request) { $request.Abort() }
            }
        }
    } finally { [Net.ServicePointManager]::SecurityProtocol = $oldTls }
}

$failed = @($checks | Where-Object Status -eq 'FAIL').Count
$warnings = @($checks | Where-Object Status -eq 'WARN').Count
$exitCode = 0
if ($failed) { $exitCode = 1 } elseif ($warnings) { $exitCode = 2 }
$summary = "检查结束：$failed 项不满足，$warnings 项需关注。退出码 $exitCode（0=检查通过；1=依赖/系统不满足；2=需关注或无法确认）。"
Write-Host $summary
$report = [pscustomobject]@{
    GeneratedAt = [DateTimeOffset]::Now.ToString('o')
    Architecture = $Architecture
    ProxyMode = $ProxyMode
    NetworkSkipped = [bool]$SkipNetwork
    ExitCode = $exitCode
    Summary = $summary
    Limitations = '安装记录不等于程序实际启动成功；不读取账户设置、Cookies、代理密码，不修改设置或安装组件。网络仅为本次检测的快照。'
    Checks = @($checks.ToArray())
}
try {
    $OutputDirectory = [IO.Path]::GetFullPath($OutputDirectory)
    [IO.Directory]::CreateDirectory($OutputDirectory) | Out-Null
    $baseName = 'Grancypher-Diagnostics-' + (Get-Date -Format 'yyyyMMdd-HHmmss-fff')
    $textPath = Join-Path $OutputDirectory ($baseName + '.txt')
    $jsonPath = Join-Path $OutputDirectory ($baseName + '.json')
    $lines = @('Grancypher 运行环境检查', "时间：$($report.GeneratedAt)", $summary, $report.Limitations, '')
    foreach ($check in $checks) {
        $lines += "[$($check.Status)] $($check.Category) / $($check.Name): $($check.Detail)"
        if ($check.Advice) { $lines += "  说明/建议：$($check.Advice)" }
    }
    [IO.File]::WriteAllLines($textPath, [string[]]$lines, $utf8)
    [IO.File]::WriteAllText($jsonPath, ($report | ConvertTo-Json -Depth 6), $utf8)
    Write-Host "文本报告：$textPath"
    Write-Host "JSON 报告：$jsonPath"
} catch {
    Write-Warning "报告保存失败：$($_.Exception.Message)"
    if ($exitCode -eq 0) { $exitCode = 2 }
}
exit $exitCode
