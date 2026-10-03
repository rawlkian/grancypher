$ErrorActionPreference = 'Stop'
$testRoot = Join-Path ([IO.Path]::GetTempPath()) ('GrancypherApplyProbe-' + [guid]::NewGuid().ToString('N'))
$source = Join-Path $PSScriptRoot 'bin\Debug\net10.0'
$scriptSource = Join-Path $PSScriptRoot '..\..\packaging\ApplyUpdate.ps1'
$powershell = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$helper = $null
function Prepare-Test($name) {
    $stage = Join-Path $testRoot $name
    $target = Join-Path $stage 'app'
    $payload = Join-Path $stage 'payload'
    [IO.Directory]::CreateDirectory($target) | Out-Null
    [IO.Directory]::CreateDirectory($payload) | Out-Null
    Copy-Item -Path (Join-Path $source '*') -Destination $target -Recurse
    Copy-Item -LiteralPath (Join-Path $target 'UpdateProbe.exe') -Destination (Join-Path $target 'Grancypher.exe')
    Copy-Item -LiteralPath $scriptSource -Destination (Join-Path $stage 'ApplyUpdate.ps1')
    Set-Content -LiteralPath (Join-Path $target 'settings.json') -Value 'preserve settings'
    Set-Content -LiteralPath (Join-Path $target 'version.txt') -Value 'old'
    Set-Content -LiteralPath (Join-Path $payload 'version.txt') -Value 'new'
    @{ Pid = 2147483647; Target = $target; Package = (Join-Path $stage 'test.zip'); Installer = $false; Profile = '账户 测试' } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $stage 'plan.json') -Encoding UTF8
    return $stage
}
try {
    $stage = Prepare-Test 'success'
    $helper = Start-Process -FilePath $powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + (Join-Path $stage 'ApplyUpdate.ps1') + '"')) -WindowStyle Hidden -PassThru
    if (-not $helper.WaitForExit(15000)) { throw 'Success helper timed out' }
    if ($helper.ExitCode -ne 0) { throw 'Success helper failed' }
    $target = Join-Path $stage 'app'
    for ($i = 0; $i -lt 100 -and -not (Test-Path -LiteralPath (Join-Path $target 'restarted.txt')); $i++) { Start-Sleep -Milliseconds 100 }
    if ((Get-Content -LiteralPath (Join-Path $target 'version.txt') -Raw).Trim() -ne 'new') { throw 'Payload not applied' }
    if ((Get-Content -LiteralPath (Join-Path $target 'settings.json') -Raw).Trim() -ne 'preserve settings') { throw 'Settings changed' }
    if ((Get-Content -LiteralPath (Join-Path $target 'restarted.txt') -Raw) -ne '账户 测试') { throw 'Profile restart failed' }
    if ((Get-Content -LiteralPath (Join-Path $stage 'backup\version.txt') -Raw).Trim() -ne 'old') { throw 'Backup missing' }
    Write-Output 'Apply probe: replaced files, preserved settings, backed up old file, restarted Unicode profile.'
    $stage = Prepare-Test 'rollback'
    $target = Join-Path $stage 'app'
    Set-Content -LiteralPath (Join-Path $target 'zlocked.dll') -Value 'old locked content'
    Set-Content -LiteralPath (Join-Path $stage 'payload\zlocked.dll') -Value 'new locked content'
    $locked = [IO.File]::Open((Join-Path $target 'zlocked.dll'), [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::Read)
    try {
        $helper = Start-Process -FilePath $powershell -ArgumentList @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + (Join-Path $stage 'ApplyUpdate.ps1') + '"')) -WindowStyle Hidden -PassThru
        for ($i = 0; $i -lt 150 -and -not (Test-Path -LiteralPath (Join-Path $stage 'update-error.log')); $i++) { Start-Sleep -Milliseconds 100 }
        if (-not (Test-Path -LiteralPath (Join-Path $stage 'update-error.log'))) { throw 'Failure was not logged' }
        if ((Get-Content -LiteralPath (Join-Path $target 'version.txt') -Raw).Trim() -ne 'old') { throw 'Partial update not rolled back' }
        if (Test-Path -LiteralPath (Join-Path $target 'restarted.txt')) { throw 'Failed update restarted app' }
        Write-Output 'Rollback probe: locked file failure logged, previously replaced file restored, app not restarted.'
    } finally { $locked.Dispose() }
} finally {
    if ($helper -and -not $helper.HasExited) { $helper.Kill(); $helper.WaitForExit() }
    $resolved = [IO.Path]::GetFullPath($testRoot)
    $temporaryRoot = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if (-not $resolved.StartsWith($temporaryRoot, [StringComparison]::OrdinalIgnoreCase) -or [IO.Path]::GetFileName($resolved) -notlike 'GrancypherApplyProbe-*') { throw 'Unsafe test cleanup path' }
    Remove-Item -LiteralPath $resolved -Recurse -Force
}
