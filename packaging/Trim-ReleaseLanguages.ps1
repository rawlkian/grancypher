param(
    [string]$PublishDirectory = 'Grancypher-portable'
)

$ErrorActionPreference = 'Stop'

$workspace = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$releaseRoot = (Resolve-Path (Join-Path $workspace 'artifacts\release')).Path
$expected = if ([IO.Path]::IsPathRooted($PublishDirectory)) {
    [IO.Path]::GetFullPath($PublishDirectory)
} else {
    [IO.Path]::GetFullPath((Join-Path $releaseRoot $PublishDirectory))
}
$publishDirectory = (Resolve-Path -LiteralPath $expected).Path
if (-not $publishDirectory.StartsWith($releaseRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase) -or
    -not (Split-Path -Leaf $publishDirectory).StartsWith('Grancypher-portable', [StringComparison]::OrdinalIgnoreCase)) {
    throw "Unexpected publish directory: $publishDirectory"
}

# Keep the UI languages relevant to this app. Web page language is handled by WebView2.
$keep = @('en-us', 'zh-CN', 'zh-TW', 'ja-JP')
$removed = 0
foreach ($directory in Get-ChildItem -LiteralPath $publishDirectory -Directory) {
    if ($directory.Name -in $keep) { continue }
    $files = @(Get-ChildItem -LiteralPath $directory.FullName -Recurse -File)
    $subdirectories = @(Get-ChildItem -LiteralPath $directory.FullName -Recurse -Directory)
    if ($subdirectories.Count -ne 0 -or $files.Count -eq 0 -or
        @($files | Where-Object { $_.Extension -ne '.mui' }).Count -ne 0) { continue }

    $resolved = (Resolve-Path -LiteralPath $directory.FullName).Path
    if (-not $resolved.StartsWith($publishDirectory + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to remove directory outside publish output: $resolved"
    }
    Remove-Item -LiteralPath $resolved -Recurse -Force
    $removed++
}

Write-Output "Removed $removed unused WinUI language directories from $publishDirectory"
