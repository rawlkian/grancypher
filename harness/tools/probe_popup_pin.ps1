param([long]$PopupHwnd, [int]$AppPid)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$window = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]$PopupHwnd)
if ($window.Current.ProcessId -ne $AppPid) { throw 'Wrong popup process' }
$name = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::NameProperty, '置顶此窗口')
$button = $window.FindFirst([System.Windows.Automation.TreeScope]::Descendants, $name)
if (-not $button) { throw 'Popup pin button missing' }
$pattern = $null
if ($button.TryGetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern, [ref]$pattern)) {
    $pattern.Toggle()
} else {
    $button.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
}
