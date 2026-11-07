# Drives one rail menu item of the shell window this probe launched.
# The script stays ASCII: the Chinese labels arrive as parameters
# (PowerShell 5.1 reads a non-BOM file as ANSI and mangles literal CJK).
#
# The rail is icon-only and Qt gives an ElaIconButton its accessible Name
# from the button text, which is the ElaIconType enum value: the menu button
# is ElaIconType::Bars = 0xE8E9, so that single private-use char is what we
# match. Tooltips are not exposed through UIA, so searching for the Chinese
# label finds nothing (measured).
#
# InvokePattern is used instead of injected input: the foreground window
# usually belongs to whatever the user is working in, and SetCursorPos +
# mouse_event would click inside *that* app.
param([long]$MainHwnd, [long]$AppPid, [string]$ButtonChar, [string]$ItemName)
$ErrorActionPreference = 'Stop'
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes

$wantButton = [string][char]([Convert]::ToInt32($ButtonChar, 16))
$scope = [System.Windows.Automation.TreeScope]::Descendants
$ae = [System.Windows.Automation.AutomationElement]
$invokePattern = [System.Windows.Automation.InvokePattern]

function Invoke-Element($element, $what) {
    $pattern = $element.GetCurrentPattern($invokePattern::Pattern)
    if ($null -eq $pattern) { throw "No InvokePattern on $what" }
    $pattern.Invoke()
}

$main = $ae::FromHandle([IntPtr]$MainHwnd)
if ($main.Current.ProcessId -ne $AppPid) { throw 'Main window belongs to another process' }

$buttonCondition = New-Object System.Windows.Automation.PropertyCondition(
    $ae::ControlTypeProperty, [System.Windows.Automation.ControlType]::Button)
$hit = $null
$seen = @()
foreach ($found in $main.FindAll($scope, $buttonCondition)) {
    if ($found.Current.IsOffscreen) { continue }
    $label = if ($found.Current.Name.Length) {
        'U+{0:X4}' -f [int][char]$found.Current.Name[0]
    } else { '(empty)' }
    $seen += $label
    if ($found.Current.Name -eq $wantButton) {
        $hit = $found
        break
    }
}
if ($null -eq $hit) {
    throw "Rail button not found: want U+$ButtonChar (seen: $($seen -join ' '))"
}
Invoke-Element $hit "rail button U+$ButtonChar"
Write-Output "OPENED menu via rail button U+$ButtonChar"
Start-Sleep -Milliseconds 800

$processCondition = New-Object System.Windows.Automation.PropertyCondition(
    $ae::ProcessIdProperty, [int]$AppPid)
$nameCondition = New-Object System.Windows.Automation.PropertyCondition(
    $ae::NameProperty, $ItemName)
$itemType = [System.Windows.Automation.ControlType]::MenuItem
$popup = $null
for ($try = 0; $try -lt 10 -and $null -eq $popup; $try++) {
    foreach ($top in $ae::RootElement.FindAll(
            [System.Windows.Automation.TreeScope]::Children, $processCondition)) {
        foreach ($found in $top.FindAll($scope, $nameCondition)) {
            if ($found.Current.ControlType -eq $itemType -and
                -not $found.Current.IsOffscreen) {
                $popup = $found
                break
            }
        }
        if ($null -ne $popup) { break }
    }
    if ($null -eq $popup) { Start-Sleep -Milliseconds 350 }
}
if ($null -eq $popup) { throw "Menu item not found: $ItemName" }
Invoke-Element $popup "menu item '$ItemName'"
Write-Output "CLICKED item '$ItemName' (bounds=$($popup.Current.BoundingRectangle))"
