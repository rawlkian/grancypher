[CmdletBinding()]
param([switch]$Live)
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot)
$compilerDir = 'C:/Qt/Tools/mingw1310_64/bin'
$qt = 'C:/Qt/6.8.3/mingw_64'
$env:PATH = "$compilerDir;" + $env:PATH
Push-Location $repo
try {
    & "$compilerDir/g++.exe" -std=c++20 -DQT_NO_DEBUG -I. "-I$qt/include" `
        "-I$qt/include/QtCore" "-I$qt/include/QtNetwork" `
        grancypher/host/network_diagnostics.cc harness/tools/network_diagnostics_probe.cc `
        "-L$qt/lib" -lQt6Network -lQt6Core -o harness/out/network_diagnostics_probe.exe
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    if ($Live) { & ./harness/out/network_diagnostics_probe.exe --live }
    else { & ./harness/out/network_diagnostics_probe.exe }
    $result = $LASTEXITCODE
} finally { Pop-Location }
exit $result
