# 只驱动本探针自己启动的设置对话框：在指定下拉里选一项，然后点「应用」。
param([long]$SettingsHwnd, [long]$MainHwnd, [int]$AppPid, [string]$Choice,
       [int]$ComboIndex = 1)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class OneChoiceProbe {
  [StructLayout(LayoutKind.Sequential)] struct Point { public int X,Y; }
  [DllImport("dwmapi.dll")] static extern int DwmGetWindowAttribute(IntPtr h, uint a, out int v, int n);
  [DllImport("user32.dll")] static extern bool ScreenToClient(IntPtr h, ref Point p);
  [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
  [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  public static int Read(long h) { int value; int hr=DwmGetWindowAttribute(new IntPtr(h),38,out value,4); if(hr!=0) throw new Exception("DWM read failed"); return value; }
  public static void Click(long h, int x, int y) {
    IntPtr old=SetThreadDpiAwarenessContext(new IntPtr(-4));
    try { Point p=new Point {X=x,Y=y}; if(!ScreenToClient(new IntPtr(h),ref p)) throw new Exception("Bad popup coordinates");
      IntPtr packed=new IntPtr((p.X&65535)|((p.Y&65535)<<16));
      SendMessage(new IntPtr(h),0x201,new IntPtr(1),packed);
      SendMessage(new IntPtr(h),0x202,IntPtr.Zero,packed);
    } finally { SetThreadDpiAwarenessContext(old); }
  }
}
'@
$dialog = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]$SettingsHwnd)
if ($dialog.Current.ProcessId -ne $AppPid) { throw 'Wrong dialog process' }
$scope = [System.Windows.Automation.TreeScope]::Descendants
$comboCondition = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
    [System.Windows.Automation.ControlType]::ComboBox)
$combos = @($dialog.FindAll($scope, $comboCondition) | Where-Object { -not $_.Current.IsOffscreen })
if ($combos.Count -le $ComboIndex) { throw "Combo #$ComboIndex missing, got $($combos.Count)" }
$combo = $combos[$ComboIndex]
$expand = $combo.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern)
$processCondition = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $AppPid)
$nameCondition = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::NameProperty, $Choice)
$selected = $false
for ($try = 0; $try -lt 6 -and -not $selected; $try++) {
    $expand.Expand()
    Start-Sleep -Milliseconds 400
    $tops = [System.Windows.Automation.AutomationElement]::RootElement.FindAll(
        [System.Windows.Automation.TreeScope]::Children, $processCondition)
    foreach ($top in $tops) {
        foreach ($item in $top.FindAll($scope, $nameCondition)) {
            if ($item.Current.IsOffscreen) { continue }
            $pattern = $null
            if ($item.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$pattern) -or
                $item.TryGetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern, [ref]$pattern)) {
                $bounds = $item.Current.BoundingRectangle
                $popupHwnd = $top.Current.NativeWindowHandle
                if ($popupHwnd -eq 0 -or $top.Current.ProcessId -ne $AppPid) { throw 'Invalid test popup' }
                if ($pattern -is [System.Windows.Automation.InvokePattern]) {
                    $pattern.Invoke()
                } else {
                    [OneChoiceProbe]::Click($popupHwnd, [int]($bounds.X+$bounds.Width/2), [int]($bounds.Y+$bounds.Height/2))
                }
                $selected = $true
                break
            }
        }
        if ($selected) { break }
    }
    if (-not $selected) { $expand.Collapse(); Start-Sleep -Milliseconds 300 }
}
if (-not $selected) { throw "Choice unavailable: $Choice" }
$expand.Collapse()
$applyCondition = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::NameProperty, '应用')
$apply = $dialog.FindFirst($scope, $applyCondition)
$apply.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
Write-Output "APPLIED combo=$ComboIndex choice=$Choice main=$([OneChoiceProbe]::Read($MainHwnd)) settings=$([OneChoiceProbe]::Read($SettingsHwnd))"
