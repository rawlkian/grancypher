[CmdletBinding()]
param([Parameter(Mandatory)][string]$RuntimeDirectory,
      [string]$Iscc = "$env:LOCALAPPDATA/Programs/Inno Setup 6/ISCC.exe")
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot)
$runtime = (Resolve-Path -LiteralPath $RuntimeDirectory).Path
if (-not (Test-Path -LiteralPath "$runtime/Grancypher.exe")) { throw 'Runtime executable missing.' }
$stamp = [TimeZoneInfo]::ConvertTimeBySystemTimeZoneId([DateTime]::UtcNow, 'China Standard Time').ToString('yyyyMMdd-HHmmss')
$versionHeader = Get-Content -LiteralPath (Join-Path $repo 'grancypher/core/update_check.h') -Raw
if ($versionHeader -notmatch 'kAppVersion\[\]\s*=\s*"([0-9.]+)"') { throw 'App version missing.' }
$name = "Grancypher-v$($Matches[1])-Setup-win-x64-$stamp"
& $Iscc "/DPublishDirectory=$runtime" "/DInstallerBaseFilename=$name" "/DAppReleaseVersion=$($Matches[1])" (Join-Path $repo 'packaging/Grancypher.iss')
if ($LASTEXITCODE -ne 0) { throw 'Installer compilation failed.' }
$installer = Join-Path $repo "dist/$name.exe"
$digest = (Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash.ToLowerInvariant()
"$digest  $name.exe" | Set-Content -LiteralPath "$installer.sha256" -Encoding ascii
Write-Output $installer
