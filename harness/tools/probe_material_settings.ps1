# Operates only on the isolated test dialog passed by the Python probe.
param([long]$SettingsHwnd, [long]$MainHwnd, [int]$AppPid, [string]$SettingsPath)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class MaterialProbeDwm {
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
if ($combos.Count -ne 2) { throw "Expected appearance color/material combos, got $($combos.Count)" }
$combo = $combos[1]
$expand = $combo.GetCurrentPattern([System.Windows.Automation.ExpandCollapsePattern]::Pattern)
$processCondition = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::ProcessIdProperty, $AppPid)
$results = @()
foreach ($choice in @(@('亚克力','Acrylic',3), @('Mica Alt','MicaAlt',4), @('Skybound','Solid',1), @('Mica','Mica',2))) {
    $expand.Expand()
    Start-Sleep -Milliseconds 200
    $nameCondition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::NameProperty, [string]$choice[0])
    $selected = $false
    $tops = [System.Windows.Automation.AutomationElement]::RootElement.FindAll(
        [System.Windows.Automation.TreeScope]::Children, $processCondition)
    foreach ($top in $tops) {
        foreach ($item in $top.FindAll($scope, $nameCondition)) {
            if ($item.Current.IsOffscreen) { continue }
            $pattern = $null
            if ($item.TryGetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern, [ref]$pattern)) {
                # Qt's list SelectionItem pattern highlights a row but does not
                # commit QComboBox selection. Route a click to this own popup's
                # HWND; never send global mouse/keyboard input to the desktop.
                $bounds = $item.Current.BoundingRectangle
                $popupHwnd = $top.Current.NativeWindowHandle
                if ($popupHwnd -eq 0 -or $top.Current.ProcessId -ne $AppPid) { throw 'Invalid test popup' }
                [MaterialProbeDwm]::Click($popupHwnd, [int]($bounds.X+$bounds.Width/2), [int]($bounds.Y+$bounds.Height/2))
                $selected = $true
                break
            }
        }
        if ($selected) { break }
    }
    if (-not $selected) { throw "Material item unavailable: $($choice[0])" }
    $expand.Collapse()
    $applyCondition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::NameProperty, '应用')
    $apply = $dialog.FindFirst($scope, $applyCondition)
    $apply.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
    $deadline = [DateTime]::UtcNow.AddSeconds(6)
    while ([MaterialProbeDwm]::Read($MainHwnd) -ne [int]$choice[2] -and [DateTime]::UtcNow -lt $deadline) {
        Start-Sleep -Milliseconds 100
    }
    if ([MaterialProbeDwm]::Read($MainHwnd) -ne [int]$choice[2]) { throw "Apply did not update DWM: $($choice[0])" }
    # 统一表面模型：设置窗口自己也必须切到同一材质，不能只有主窗口变。
    if ([MaterialProbeDwm]::Read($SettingsHwnd) -ne [int]$choice[2]) { throw "Settings dialog did not follow material: $($choice[0])" }
    $saved = Get-Content -LiteralPath $SettingsPath -Raw | ConvertFrom-Json
    if ($saved.SurfaceMode -ne [string]$choice[1]) { throw 'Material did not persist' }
    $results += [string]$choice[1]
}
$cancelCondition = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::NameProperty, '取消')
$dialog.FindFirst($scope, $cancelCondition).GetCurrentPattern(
    [System.Windows.Automation.InvokePattern]::Pattern).Invoke()
Write-Output ('Settings UI Apply and persistence passed: ' + ($results -join ', '))
