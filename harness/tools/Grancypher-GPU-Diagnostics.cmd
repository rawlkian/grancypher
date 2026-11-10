@echo off
setlocal DisableDelayedExpansion
set "GRANCYPHER_DIAGNOSTICS_FILE=%~f0"
start "" /min "%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -NonInteractive -Command "$source = [IO.File]::ReadAllText($env:GRANCYPHER_DIAGNOSTICS_FILE); Invoke-Expression ($source.Substring($source.IndexOf([char]10 + '# POWERSHELL') + 1))"
exit /b
# POWERSHELL
$ErrorActionPreference = 'Stop'

function Get-GrancypherProcess {
    Get-Process -Name Grancypher,grancypher_qt -ErrorAction SilentlyContinue
    # Grancypher can relaunch from a chrome.exe alias in its own directory.
    Get-Process -Name chrome -ErrorAction SilentlyContinue | Where-Object {
        if (!$_.Path) { return $false }
        $directory = Split-Path -LiteralPath $_.Path
        (Test-Path -LiteralPath (Join-Path $directory 'libcef.dll') -PathType Leaf) -and
            ((Test-Path -LiteralPath (Join-Path $directory 'Grancypher.exe') -PathType Leaf) -or
             (Test-Path -LiteralPath (Join-Path $directory 'grancypher_qt.exe') -PathType Leaf))
    }
}

function Add-GpuSwitches($label, $commandLine) {
    if (!$commandLine) {
        $lines.Add("  ${label}: command line unavailable.")
        return
    }
    $pattern = '(?:^|[\s"])--(?:disable-gpu|disable-gpu-compositing|disable-software-rasterizer|ignore-gpu-blocklist|disable-gpu-driver-bug-workarounds|in-process-gpu|force-high-performance-gpu|force-low-power-gpu|use-angle|use-gl|use-adapter-luid)(?:=(?:"[a-z0-9_.,:+-]+"|[a-z0-9_.,:+-]+))?(?=[\s"]|$)'
    $switches = @([regex]::Matches($commandLine, $pattern, 'IgnoreCase') | ForEach-Object { $_.Value.TrimStart() })
    if ($switches.Count) {
        $lines.Add("  ${label}: $($switches -join ' ')")
    } else {
        $lines.Add("  ${label}: no allowlisted graphics switches visible.")
    }
}

function Read-CefData($endpoint, $port, $method, $parameters, $timeout) {
    $uri = [uri]$endpoint
    if ($uri.Scheme -ne 'ws' -or $uri.Host -ne '127.0.0.1' -or $uri.Port -ne $port) {
        throw 'Unexpected CEF endpoint.'
    }
    $socket = [Net.WebSockets.ClientWebSocket]::new()
    $deadline = [Threading.CancellationTokenSource]::new($timeout)
    try {
        $socket.Options.Proxy = [Net.GlobalProxySelection]::GetEmptyWebProxy()
        [void]$socket.ConnectAsync($uri, $deadline.Token).GetAwaiter().GetResult()
        $request = @{id=1; method=$method; params=$parameters} | ConvertTo-Json -Compress
        $bytes = [Text.Encoding]::UTF8.GetBytes($request)
        [void]$socket.SendAsync([ArraySegment[byte]]::new($bytes), 'Text', $true, $deadline.Token).GetAwaiter().GetResult()
        $buffer = [byte[]]::new(8192)
        do {
            $message = [IO.MemoryStream]::new()
            try {
                do {
                    $chunk = $socket.ReceiveAsync([ArraySegment[byte]]::new($buffer), $deadline.Token).GetAwaiter().GetResult()
                    if ($chunk.MessageType -eq 'Close' -or $message.Length -gt 1MB) {
                        throw 'CEF response closed or too large.'
                    }
                    $message.Write($buffer, 0, $chunk.Count)
                } until ($chunk.EndOfMessage)
                $response = [Text.Encoding]::UTF8.GetString($message.ToArray()) | ConvertFrom-Json
            } finally {
                $message.Dispose()
            }
        } until ($response.id -eq 1)
        if ($response.error -or $response.result.exceptionDetails) { throw 'CEF query failed.' }
        return $response.result
    } finally {
        $socket.Dispose()
        $deadline.Dispose()
    }
}

$frameProbe = @"
new Promise(resolve => {
  if (document.visibilityState !== 'visible') return resolve({status: 'hidden'});
  const gaps = [];
  let previous;
  let request;
  let hidden = false;
  const onVisibility = () => { if (document.hidden) hidden = true; };
  document.addEventListener('visibilitychange', onVisibility);
  function frame(now) {
    if (previous !== undefined) gaps.push(now - previous);
    previous = now;
    request = requestAnimationFrame(frame);
  }
  request = requestAnimationFrame(frame);
  setTimeout(() => {
    cancelAnimationFrame(request);
    document.removeEventListener('visibilitychange', onVisibility);
    if (hidden || document.hidden) return resolve({status: 'hidden'});
    if (!gaps.length) return resolve({status: 'no frames'});
    const trailing = performance.now() - previous;
    if (trailing > 50) gaps.push(trailing);
    gaps.sort((a, b) => a - b);
    resolve({
      status: 'ok', count: gaps.length,
      median: gaps[Math.floor(gaps.length / 2)],
      p95: gaps[Math.ceil(gaps.length * 0.95) - 1],
      max: gaps[gaps.length - 1],
      over50: gaps.filter(ms => ms > 50).length,
      over100: gaps.filter(ms => ms > 100).length
    });
  }, 10000);
})
"@

$lines = [System.Collections.Generic.List[string]]::new()
$lines.Add('Grancypher GPU and stutter diagnostics')
$lines.Add("Collected: $(Get-Date -Format o)")
$lines.Add('')
$lines.Add('[Windows and display adapters]')
try {
    $os = Get-CimInstance Win32_OperatingSystem -OperationTimeoutSec 5
    $lines.Add("$($os.Caption) | version=$($os.Version) | build=$($os.BuildNumber)")
} catch {
    $lines.Add('Windows version unavailable.')
}
try {
    foreach ($adapter in Get-CimInstance Win32_VideoController -OperationTimeoutSec 5) {
        $pci = [regex]::Match([string]$adapter.PNPDeviceID, 'VEN_[0-9A-F]{4}&DEV_[0-9A-F]{4}', 'IgnoreCase')
        $lines.Add("$($adapter.Name) | driver=$($adapter.DriverVersion) | PCI=$($pci.Value)")
        if ($adapter.CurrentHorizontalResolution -and $adapter.CurrentVerticalResolution) {
            $lines.Add("  $($adapter.CurrentHorizontalResolution)x$($adapter.CurrentVerticalResolution) @ $($adapter.CurrentRefreshRate) Hz")
        }
    }
} catch {
    $lines.Add('Display adapter information unavailable.')
}

$lines.Add('')
$lines.Add('[Live Grancypher / CEF]')
try {
    $apps = @(Get-GrancypherProcess)
    if (!$apps.Count) {
        $scriptDirectory = Split-Path -LiteralPath $env:GRANCYPHER_DIAGNOSTICS_FILE
        $appFile = 'Grancypher.exe', 'grancypher_qt.exe' | ForEach-Object {
            Join-Path $scriptDirectory $_
        } | Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
        if (!$appFile) { throw 'Grancypher is not running, and its executable was not found beside this script.' }
        Start-Process -FilePath $appFile -WorkingDirectory $scriptDirectory
        $lines.Add('Started Grancypher from the script directory.')
        $startupDeadline = (Get-Date).AddSeconds(20)
    } else {
        $startupDeadline = Get-Date
    }
    do {
        $apps = @(Get-GrancypherProcess)
        $listeners = @()
        if ($apps.Count) {
            $listeners = @(Get-NetTCPConnection -State Listen -LocalAddress 127.0.0.1 -OwningProcess $apps.Id -ErrorAction SilentlyContinue |
                Sort-Object LocalPort -Unique)
        }
        if ($listeners.Count -or (Get-Date) -ge $startupDeadline) { break }
        Start-Sleep -Milliseconds 500
    } while ($true)
    if (!$listeners.Count) { throw 'No local CEF diagnostics port found.' }
    $lines.Add("  GRANCYPHER_DISABLE_GPU starts with 1 in diagnostic process: $($env:GRANCYPHER_DISABLE_GPU -like '1*')")
    $lines.Add('  The diagnostic environment can differ from the app launch environment.')
    $instances = 0
    foreach ($listener in $listeners) {
        $port = $listener.LocalPort
        try {
            $baseUrl = "http://127.0.0.1:$port"
            $version = Invoke-RestMethod "$baseUrl/json/version" -TimeoutSec 2
            if (!$version.webSocketDebuggerUrl) { continue }
            $instances++
            $lines.Add("CEF instance $instances | $($version.Browser)")
            try {
                $info = Read-CefData $version.webSocketDebuggerUrl $port 'SystemInfo.getInfo' @{} 4000
                Add-GpuSwitches 'CEF SystemInfo browser command line' $info.commandLine
                $gpu = $info.gpu
                foreach ($feature in 'gpu_compositing','2d_canvas','webgl','rasterization') {
                    $lines.Add("  $feature=$($gpu.featureStatus.$feature)")
                }
                $lines.Add("  Renderer: $($gpu.auxAttributes.glRenderer)")
            } catch {
                $lines.Add('  Live GPU status unavailable.')
            }

            try {
                $owner = [uint32]$listener.OwningProcess
                $processes = @(Get-CimInstance Win32_Process -Filter "ProcessId = $owner OR ParentProcessId = $owner" -OperationTimeoutSec 5)
                $browser = $processes | Where-Object ProcessId -eq $owner
                Add-GpuSwitches 'Windows browser process' $browser.CommandLine
                $gpuProcesses = @($processes | Where-Object { $_.CommandLine -match '(?:^|[\s"])--type=gpu-process(?=[\s"]|$)' })
                foreach ($gpuProcess in $gpuProcesses) {
                    Add-GpuSwitches "GPU subprocess PID $($gpuProcess.ProcessId)" $gpuProcess.CommandLine
                }
                if (!$gpuProcesses.Count) { $lines.Add('  No readable GPU subprocess command line found.') }
                $lines.Add('  Windows process arguments may omit switches added inside CEF.')

                $lines.Add('  CEF graphics log excerpts (may include earlier launches):')
                if (!$browser.ExecutablePath) {
                    $lines.Add('    Executable directory unavailable.')
                } else {
                    $cefLog = Join-Path (Split-Path -LiteralPath $browser.ExecutablePath) 'cef_internal.log'
                    if (Test-Path -LiteralPath $cefLog -PathType Leaf) {
                        $graphicsMessages = @(Get-Content -LiteralPath $cefLog -Encoding UTF8 -Tail 3000 |
                            Where-Object {
                                $_ -match '\b(?:ERROR|WARNING|FATAL):[^\]]*(?:gpu|angle|d3d|dxgi|direct_composition|gl_factory|egl)' -and
                                $_ -match 'fail|error|blocklist|disabled|fallback|warp|crash|exit|unsupported|adapter|initializ|0x[0-9a-f]{8}'
                            } | Select-Object -Last 25)
                        if ($graphicsMessages.Count) {
                            $lines.Add("    Log last updated: $((Get-Item -LiteralPath $cefLog).LastWriteTime.ToString('o'))")
                            foreach ($message in $graphicsMessages) {
                                $lines.Add("    $($message.Substring(0, [Math]::Min(500, $message.Length)))")
                            }
                        } else {
                            $lines.Add('    No matching graphics warnings or errors in the recent log.')
                        }
                    } else {
                        $lines.Add('    cef_internal.log unavailable.')
                    }
                }
            } catch {
                $lines.Add('  Windows process command-line collection unavailable.')
            }

            $targets = @(Invoke-RestMethod "$baseUrl/json/list" -TimeoutSec 2 | ForEach-Object { $_ } |
                Where-Object { $_.type -eq 'page' -and $_.url -match '^https?://(game\.granbluefantasy\.jp|gbf\.game\.mbga\.jp)([:/?#]|$)' })
            if (!$targets.Count) { $lines.Add('  No Granblue Fantasy page found.'); continue }
            foreach ($target in $targets) {
                try {
                    $result = (Read-CefData $target.webSocketDebuggerUrl $port 'Runtime.evaluate' @{
                        expression=$frameProbe; awaitPromise=$true; returnByValue=$true
                    } 15000).result.value
                    if ($result.status -eq 'ok') {
                        $lines.Add(('  10 s browser animation callbacks: n={0}, median={1:F1} ms, p95={2:F1} ms, max={3:F1} ms, >50 ms={4}, >100 ms={5}' -f
                            $result.count,$result.median,$result.p95,$result.max,$result.over50,$result.over100))
                    } else {
                        $lines.Add("  Frame timing skipped: $($result.status).")
                    }
                } catch {
                    $lines.Add('  Frame timing unavailable (page changed or CEF did not respond in time).')
                }
            }
        } catch {
            continue
        }
    }
    if (!$instances) { $lines.Add('No live CEF response found.') }
} catch {
    $lines.Add($_.Exception.Message)
}
$lines.Add('Frame timing measures browser callback gaps on the current page, not game FPS.')

$lines.Add('')
$lines.Add('[Recent CEF scheduling logs, if available]')
try {
    $profileRoot = Join-Path $env:LOCALAPPDATA 'Grancypher\Profiles'
    $log = Get-ChildItem -LiteralPath $profileRoot -Recurse -Filter 'app-*.log' -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    $samples = @()
    if ($log) {
        $samples = @(Get-Content -LiteralPath $log.FullName -Encoding UTF8 -Tail 3000 |
            ForEach-Object {
                if ($_ -match 'work>16ms=\d+ max_work=\d+ms gap>32ms=\d+ max_gap=\d+ms') { $Matches[0] }
            } | Select-Object -Last 20)
    }
    if ($samples.Count) {
        $lines.Add("Historical log last updated: $($log.LastWriteTime.ToString('o'))")
        $lines.AddRange([string[]]$samples)
    } else {
        $lines.Add('No existing scheduling samples found.')
    }
} catch {
    $lines.Add('Could not read existing scheduling logs.')
}

$name = 'Grancypher-GPU-{0:yyyyMMdd-HHmmss-fff}.txt' -f (Get-Date)
try {
    $path = Join-Path ([Environment]::GetFolderPath('DesktopDirectory')) $name
    [IO.File]::WriteAllLines($path, $lines, [Text.UTF8Encoding]::new($true))
} catch {
    $path = Join-Path ([IO.Path]::GetTempPath()) $name
    [IO.File]::WriteAllLines($path, $lines, [Text.UTF8Encoding]::new($true))
}
Start-Process -FilePath notepad.exe -ArgumentList ('"' + $path + '"')
