// Copyright 2026 Grancypher. All rights reserved.
//
// K2：更新脚本。与旧版 packaging/ApplyUpdate.ps1 同一套流程，只在两处做了
// 参数化：
//   * 主程序名从 plan.Executable 读（旧版写死 Grancypher.exe）；
//   * 便携包解压根目录从 plan.Payload 读（旧版写死 $PSScriptRoot\payload）。
//
// 脚本在更新目录里运行（plan.json、payload、backup、日志都在同一目录）。
// 流程：写 ready.flag → 等旧进程退出 → 检查没有同路径的其他实例 →
// 安装版静默跑 Setup；便携版逐文件备份后覆盖，失败按备份回滚 →
// 带 --profile 重启新程序。备份目录刻意保留，方便用户手工恢复。
//
// 纯 ASCII：PowerShell 5.1 读无 BOM 的 .ps1 会按 ANSI 解码，写中文会乱码。

#ifndef GRANCYPHER_HOST_UPDATE_APPLY_SCRIPT_H_
#define GRANCYPHER_HOST_UPDATE_APPLY_SCRIPT_H_

namespace grancypher {

inline constexpr char kUpdateApplyScript[] = R"ps($ErrorActionPreference = 'Stop'
$plan = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'plan.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$target = [IO.Path]::GetFullPath($plan.Target).TrimEnd('\')
$backup = Join-Path $PSScriptRoot 'backup'
$changed = [Collections.Generic.List[object]]::new()
Set-Content -LiteralPath (Join-Path $PSScriptRoot 'ready.flag') -Value 'ready'
try {
    $previous = Get-Process -Id $plan.Pid -ErrorAction SilentlyContinue
    if ($previous -and -not $previous.WaitForExit(120000)) { throw 'Timed out waiting for Grancypher to close.' }
    foreach ($name in (@($plan.Executable, $plan.PreviousExecutable, $plan.RunningExecutable) | Select-Object -Unique)) {
        if (-not $name) { continue }
        $processName = [IO.Path]::GetFileNameWithoutExtension($name)
        $executable = Join-Path $target $name
        foreach ($running in @(Get-Process -Name $processName -ErrorAction SilentlyContinue)) {
            if ($running.Path -eq $executable) { throw 'Another Grancypher instance is still running. Close it and retry.' }
        }
    }
    if ($plan.Installer) {
        $arguments = @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', ('/DIR="' + $target + '"'), ('/LOG="' + (Join-Path $PSScriptRoot 'installer.log') + '"'))
        $setup = Start-Process -FilePath $plan.Package -ArgumentList $arguments -Wait -PassThru -WindowStyle Hidden
        if ($setup.ExitCode -ne 0) { throw "Installer failed with exit code $($setup.ExitCode)." }
    } else {
        $payload = [IO.Path]::GetFullPath($plan.Payload).TrimEnd('\')
        $files = @(Get-ChildItem -LiteralPath $payload -File -Recurse)
        # Validate every destination before touching the installation, including junctions.
        foreach ($file in $files) {
            $relative = $file.FullName.Substring($payload.Length + 1)
            $destination = [IO.Path]::GetFullPath((Join-Path $target $relative))
            if (-not $destination.StartsWith($target + '\', [StringComparison]::OrdinalIgnoreCase)) { throw 'Invalid update destination.' }
            $ancestor = $destination
            while ($ancestor) {
                if ((Test-Path -LiteralPath $ancestor) -and ((Get-Item -LiteralPath $ancestor -Force).Attributes -band [IO.FileAttributes]::ReparsePoint)) { throw 'Update destination contains a link or junction.' }
                $ancestor = [IO.Path]::GetDirectoryName($ancestor)
            }
        }
        foreach ($file in $files) {
            $relative = $file.FullName.Substring($payload.Length + 1)
            $destination = Join-Path $target $relative
            $saved = Join-Path $backup $relative
            $existed = Test-Path -LiteralPath $destination
            if ($existed) {
                [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($saved)) | Out-Null
                Copy-Item -LiteralPath $destination -Destination $saved
            }
            $changed.Add([pscustomobject]@{ Destination = $destination; Backup = $saved; Existed = $existed })
            [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination)) | Out-Null
            Copy-Item -LiteralPath $file.FullName -Destination $destination -Force
        }
    }
    # Old executable names (dev builds, disguise links) must follow the new
    # build, or shortcuts and accelerators keep starting the stale file.
    $targetExe = Join-Path $target $plan.Executable
    $aliases = @($plan.PreviousExecutable, $plan.RunningExecutable) | Where-Object { $_ -and $_ -ne $plan.Executable } | Select-Object -Unique
    foreach ($alias in $aliases) {
        $aliasPath = Join-Path $target $alias
        if (-not (Test-Path -LiteralPath $aliasPath)) { continue }
        $same = $false
        try { $same = ((Get-FileHash -LiteralPath $aliasPath).Hash -eq (Get-FileHash -LiteralPath $targetExe).Hash) } catch { }
        if ($same) { continue }
        try {
            Remove-Item -LiteralPath $aliasPath -Force
            New-Item -ItemType HardLink -Path $aliasPath -Target $targetExe -ErrorAction Stop | Out-Null
        } catch {
            try { Copy-Item -LiteralPath $targetExe -Destination $aliasPath -Force }
            catch { Add-Content -LiteralPath (Join-Path $PSScriptRoot 'update-alias.log') -Value ("Alias update failed: $alias - " + $_.Exception.Message) }
        }
    }
} catch {
    $failure = $_.Exception.Message
    $rollbackFailures = [Collections.Generic.List[string]]::new()
    for ($i = $changed.Count - 1; $i -ge 0; $i--) {
        $item = $changed[$i]
        try {
            if ($item.Existed) { Copy-Item -LiteralPath $item.Backup -Destination $item.Destination -Force }
            elseif (Test-Path -LiteralPath $item.Destination) { Remove-Item -LiteralPath $item.Destination -Force }
        } catch { $rollbackFailures.Add($_.Exception.Message) }
    }
    $message = "Update failed: $failure`r`n$($rollbackFailures -join "`r`n")`r`nDetails and backup: $PSScriptRoot"
    Set-Content -LiteralPath (Join-Path $PSScriptRoot 'update-error.log') -Value $message
    Add-Type -AssemblyName System.Windows.Forms
    [Windows.Forms.MessageBox]::Show($message, 'Grancypher Update') | Out-Null
    exit 1
}
# Quote profiles using Windows argument escaping. Profile names are user supplied.
$escapedProfile = [regex]::Replace([string]$plan.Profile, '(\\*)"', '$1$1\"')
$escapedProfile = [regex]::Replace($escapedProfile, '(\\+)$', '$1$1')
$profileArgument = '"' + $escapedProfile + '"'
Start-Process -FilePath (Join-Path $target $plan.Executable) -ArgumentList @('--profile', $profileArgument) -WorkingDirectory $target
# Retain the last backup and installer log for recovery; never delete user data.
)ps";

}  // namespace grancypher

#endif  // GRANCYPHER_HOST_UPDATE_APPLY_SCRIPT_H_
