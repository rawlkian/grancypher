$ErrorActionPreference = 'Stop'
$plan = Get-Content -LiteralPath (Join-Path $PSScriptRoot 'plan.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$target = [IO.Path]::GetFullPath($plan.Target).TrimEnd('\')
$backup = Join-Path $PSScriptRoot 'backup'
$changed = [Collections.Generic.List[object]]::new()
Set-Content -LiteralPath (Join-Path $PSScriptRoot 'ready.flag') -Value 'ready'
try {
    $previous = Get-Process -Id $plan.Pid -ErrorAction SilentlyContinue
    if ($previous -and -not $previous.WaitForExit(120000)) { throw 'Timed out waiting for Grancypher to close.' }
    $executable = Join-Path $target 'Grancypher.exe'
    foreach ($running in @(Get-Process -Name Grancypher -ErrorAction SilentlyContinue)) {
        if ($running.Path -eq $executable) { throw 'Another Grancypher instance is still running. Close it and retry.' }
    }
    if ($plan.Installer) {
        $arguments = @('/VERYSILENT', '/SUPPRESSMSGBOXES', '/NORESTART', '/SP-', ('/DIR="' + $target + '"'), ('/LOG="' + (Join-Path $PSScriptRoot 'installer.log') + '"'))
        $setup = Start-Process -FilePath $plan.Package -ArgumentList $arguments -Wait -PassThru -WindowStyle Hidden
        if ($setup.ExitCode -ne 0) { throw "Installer failed with exit code $($setup.ExitCode)." }
    } else {
        $payload = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot 'payload')).TrimEnd('\')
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
Start-Process -FilePath (Join-Path $target 'Grancypher.exe') -ArgumentList @('--profile', $profileArgument)
# Retain the last backup and installer log for recovery; never delete user data.
