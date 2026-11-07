# Native Windows entry point; the Bash script remains the source of build flags.
[CmdletBinding()]
param([string]$Zig, [string]$Bash)
$ErrorActionPreference = 'Stop'
if ($Zig) { $env:ZIG = (Resolve-Path -LiteralPath $Zig).Path }
if (-not $Bash) {
    $command = Get-Command bash.exe -ErrorAction SilentlyContinue
    if ($command) { $Bash = $command.Source }
    else {
        $git = Get-Command git.exe -ErrorAction Stop
        $gitRoot = Split-Path (Split-Path $git.Source)
        $candidates = @(
            "$gitRoot/bin/bash.exe",
            "$env:USERPROFILE/scoop/apps/git/current/bin/bash.exe",
            "$env:ProgramFiles/Git/bin/bash.exe"
        )
        $Bash = $candidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    }
}
if (-not $Bash) { throw 'Git Bash not found. Supply -Bash with the path to bash.exe.' }
Push-Location (Split-Path $PSScriptRoot)
try {
    & $Bash 'harness/build_and_test.sh'
    $result = $LASTEXITCODE
} finally { Pop-Location }
exit $result
