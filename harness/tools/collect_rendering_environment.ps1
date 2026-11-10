param(
    [string]$OutputPath,
    [string]$AppReportPath,
    [string]$LogPath,
    [string]$AppDirectory
)

$ErrorActionPreference = 'Stop'

if (-not $OutputPath) {
    $directory = [Environment]::GetFolderPath('DesktopDirectory')
    if (-not (Test-Path -LiteralPath $directory -PathType Container)) {
        $directory = (Get-Location).Path
    }
    $OutputPath = Join-Path $directory ("Grancypher-GPU-{0:yyyyMMdd-HHmmss}.txt" -f (Get-Date))
}

$lines = [System.Collections.Generic.List[string]]::new()
$lines.Add('Grancypher rendering environment')
$lines.Add("Collected: $(Get-Date -Format o)")
$lines.Add('')

$lines.Add('[Windows]')
try {
    $os = Get-CimInstance -ClassName Win32_OperatingSystem
    $displayVersion = (Get-ItemProperty -LiteralPath 'HKLM:\SOFTWARE\Microsoft\Windows NT\CurrentVersion').DisplayVersion
    $lines.Add("$($os.Caption) $displayVersion | version=$($os.Version) | build=$($os.BuildNumber) | architecture=$($os.OSArchitecture)")
} catch {
    $lines.Add('Windows version information is unavailable.')
}

$lines.Add('')
$lines.Add('[Display adapters and drivers]')
try {
    $adapters = @(Get-CimInstance -ClassName Win32_VideoController)
    if ($adapters.Count -eq 0) { $lines.Add('No adapters reported.') }
    foreach ($adapter in $adapters) {
        $pciMatch = [regex]::Match([string]$adapter.PNPDeviceID, 'VEN_[0-9A-F]{4}&DEV_[0-9A-F]{4}', 'IgnoreCase')
        $lines.Add("$($adapter.Name) | driver=$($adapter.DriverVersion) | PCI=$($pciMatch.Value)")
        if ($adapter.CurrentHorizontalResolution -and $adapter.CurrentVerticalResolution) {
            $lines.Add("  Display mode: $($adapter.CurrentHorizontalResolution)x$($adapter.CurrentVerticalResolution) | refresh rate=$($adapter.CurrentRefreshRate) Hz")
        }
    }
} catch {
    $lines.Add('Display adapter information is unavailable.')
}

$lines.Add('')
$lines.Add('[Grancypher and actual CEF renderer]')
if (-not $AppReportPath) {
    $reportDirectory = Join-Path ([IO.Path]::GetTempPath()) 'Grancypher-Diagnostics'
    $latestReport = Get-ChildItem -LiteralPath $reportDirectory -Filter 'Grancypher-Diagnostics-*.json' -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($latestReport) { $AppReportPath = $latestReport.FullName }
}

$report = $null
if ($AppReportPath) {
    try {
        $report = Get-Content -LiteralPath $AppReportPath -Raw -Encoding UTF8 | ConvertFrom-Json
        $lines.Add("App report collected: $($report.GeneratedAt)")
        foreach ($check in $report.Checks) {
            if ($check.Name -in @('Grancypher', 'Qt', 'Chromium（CEF）') -or
                $check.Detail -match '^gpu_compositing=') {
                $lines.Add("[$($check.Status)] $($check.Name): $($check.Detail)")
            }
        }
    } catch {
        $lines.Add('Could not read the app report JSON.')
    }
}
if (-not ($report.Checks | Where-Object { $_.Detail -match '^gpu_compositing=' })) {
    $lines.Add('Runtime GPU state unavailable. In Grancypher, open Settings > Diagnostics and generate an environment report while the affected build is running, then rerun this script.')
}

$lines.Add('')
$lines.Add('[Recent CEF scheduling samples]')
if (-not $LogPath -and $AppDirectory) {
    $LogPath = Join-Path $AppDirectory 'grancypher_host.log'
}
if (-not $LogPath) {
    $logDirectory = Join-Path $env:LOCALAPPDATA 'Grancypher\Profiles'
    $latestLog = Get-ChildItem -LiteralPath $logDirectory -Recurse -Filter 'app-*.log' -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($latestLog) { $LogPath = $latestLog.FullName }
}

$samples = @()
if ($LogPath -and (Test-Path -LiteralPath $LogPath -PathType Leaf)) {
    try {
        $samples = @(Get-Content -LiteralPath $LogPath -Encoding UTF8 -Tail 3000 |
            ForEach-Object {
                if ($_ -match '(CEF 调度统计: work>16ms=\d+ max_work=\d+ms gap>32ms=\d+ max_gap=\d+ms)') { $Matches[1] }
            } | Select-Object -Last 20)
    } catch {
        $lines.Add('Could not read the runtime log.')
    }
}
if ($samples.Count) {
    $lines.AddRange([string[]]$samples)
} else {
    $lines.Add('No scheduling samples found. Enable runtime logging in Grancypher and reproduce the slowdown first.')
}

$lines.Add('')
$lines.Add('[Reproduction notes to fill in]')
$lines.Add('Scenario / same window size and game settings:')
$lines.Add('Old WebView2 version and FPS:')
$lines.Add('New CEF version and FPS:')
$lines.Add('Selected graphics backend and rendering GPU:')

$resolvedOutput = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($OutputPath)
[IO.File]::WriteAllLines($resolvedOutput, $lines, [Text.UTF8Encoding]::new($true))
Write-Output "Report saved: $resolvedOutput"
