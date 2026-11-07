# Package runtime files only; exclude developer logs, test profiles and fixtures.
[CmdletBinding()]
param([string]$BinaryName = 'grancypher_qt.exe', [switch]$MaterialProbe)
$ErrorActionPreference = 'Stop'
$repo = Split-Path (Split-Path $PSScriptRoot)
$source = Join-Path $repo 'harness/out'
$stamp = [TimeZoneInfo]::ConvertTimeBySystemTimeZoneId([DateTime]::UtcNow, 'China Standard Time').ToString('yyyyMMdd-HHmmss')
$destination = Join-Path $repo "dist/Grancypher-Preview-$stamp"
New-Item -ItemType Directory -Path $destination | Out-Null
Copy-Item -LiteralPath (Join-Path $source $BinaryName) -Destination (Join-Path $destination 'grancypher_qt.exe')
Copy-Item -LiteralPath (Join-Path $source 'crash_reporter.cfg') -Destination $destination
foreach ($name in @('bootstrap.exe', 'bootstrapc.exe')) {
    $file = Join-Path $source $name
    if (Test-Path -LiteralPath $file) { Copy-Item -LiteralPath $file -Destination $destination }
}
Get-ChildItem -LiteralPath $source -File | Where-Object {
    $_.Extension -in @('.dll', '.pak', '.bin', '.dat') -or $_.Name -eq 'vk_swiftshader_icd.json'
} | Copy-Item -Destination $destination
foreach ($name in @('locales', 'platforms', 'styles', 'imageformats', 'tls', 'translations')) {
    Copy-Item -LiteralPath (Join-Path $source $name) -Destination $destination -Recurse
}
New-Item -ItemType Directory -Path (Join-Path $destination 'assets') | Out-Null
Copy-Item -LiteralPath (Join-Path $source 'assets/granblue_logo.png') -Destination (Join-Path $destination 'assets')
Copy-Item -LiteralPath (Join-Path $source 'assets/grancypher_icon.png') -Destination (Join-Path $destination 'assets')
@'
@echo off
set "GRANCYPHER_BACKDROP_PROBE="
set "LOCALAPPDATA=%~dp0Data"
set "BREAKPAD_DUMP_LOCATION=%~dp0Data\Grancypher\CrashReports"
set "CEF_CRASH_REPORTER_SERVER_URL="
cd /d "%~dp0"
start "" "%~dp0grancypher_qt.exe" --profile Preview
'@ | Set-Content -LiteralPath (Join-Path $destination 'launch-preview.cmd') -Encoding ascii
@'
Grancypher C++ / Qt / CEF development preview

Run launch-preview.cmd. This uses the Data directory inside this package,
separate from existing Grancypher profiles. The initial page is the real game.

This is a development snapshot, not full feature parity with v0.5.6.
Known gaps include complete system-backdrop parity, real extension acceptance
and old login-data migration verification.
GPU subprocess failures/fallback were recorded on the build machine;
real game rendering and hardware acceleration require further validation.

Page scrollbars use native floating thumbs without a layout gutter or painted
track. General > Hide page scrollbars applies immediately and preserves wheel
scrolling; Cancel restores the last saved state.

System materials (Mica / Mica Alt / Desktop Acrylic) cover the shell windows and
apply the moment you press Apply, including a material or light/dark switch while
the app is running. Window opacity must stay at 100%: below that Qt turns the
window into a layered window and the system refuses the backdrop. Keeping the
material while a window is inactive is not implemented - the public DWM attribute
path has no switch for it. Floating controls and cross-platform materials are not
adapted yet.

A startup heap-corruption crash has been reported and remains under diagnosis.
Local crash capture is enabled. If it happens again, preserve the .dmp files
under Data/Grancypher/CrashReports and grancypher_host.log in this package.
No crash upload server is configured.

To remove the preview, close it and remove this package directory.
'@ | Set-Content -LiteralPath (Join-Path $destination 'README.txt') -Encoding utf8
if ($MaterialProbe) {
    foreach ($mode in @('Mica', 'MicaAlt', 'Acrylic', 'Solid')) {
        $launcher = @(
            '@echo off',
            ('set "GRANCYPHER_BACKDROP_PROBE=' + $mode + '"'),
            'set "LOCALAPPDATA=%~dp0Data"',
            'set "BREAKPAD_DUMP_LOCATION=%~dp0Data\Grancypher\CrashReports"',
            'set "CEF_CRASH_REPORTER_SERVER_URL="',
            'cd /d "%~dp0"',
            ('start "" "%~dp0grancypher_qt.exe" --profile Material' + $mode)
        )
        $launcher | Set-Content -LiteralPath (Join-Path $destination "launch-$mode.cmd") -Encoding ascii
    }
    @'

Windows 11 material coexistence prototype:
Run launch-Mica.cmd / launch-MicaAlt.cmd / launch-Acrylic.cmd.
launch-Solid.cmd exercises the experimental composition path with a solid fill.
launch-preview.cmd restores the material saved in its Preview profile.

Each launcher uses an isolated profile inside Data. Window opacity should stay
at 100% for this experiment. These launchers choose the initial material;
Appearance > Material > Apply updates the main title bar, outer gutter and rail.
Material strength and keep-when-inactive are not connected yet.
Other windows, floating controls, macOS and Linux are not adapted yet.

Verified locally: native material selection, non-layered window, visible CEF,
CDP input, navigation, resizing, minimize/restore and clean exit. Actual active
Acrylic background blur still requires visual acceptance; an inactive window
can show the system's solid fallback. This is not full legacy material parity.
'@ | Add-Content -LiteralPath (Join-Path $destination 'README.txt') -Encoding utf8
}
New-Item -ItemType Directory -Path (Join-Path $destination 'licenses') | Out-Null
Copy-Item -LiteralPath (Join-Path $repo 'third_party/ElaSkybound/LICENSE') -Destination (Join-Path $destination 'licenses/ElaSkybound.txt')
Copy-Item -LiteralPath (Join-Path $repo 'third_party/ElaSkybound/vendor/ELA_LICENSE') -Destination (Join-Path $destination 'licenses/ElaWidgetTools.txt')
$sdk = 'D:/GrancypherToolchain/cef_binary_156.0.14+g4fa4ab5+chromium-156.0.8078.48_windows64_minimal'
Copy-Item -LiteralPath (Join-Path $sdk 'LICENSE.txt') -Destination (Join-Path $destination 'licenses/CEF.txt')
Copy-Item -LiteralPath (Join-Path $sdk 'CREDITS.html') -Destination (Join-Path $destination 'licenses/Chromium-Credits.html')
Write-Output $destination
