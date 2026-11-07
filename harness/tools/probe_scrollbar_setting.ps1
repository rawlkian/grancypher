param([long]$SettingsHwnd, [int]$AppPid, [ValidateSet('toggle','apply','cancel')][string]$Action)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
Add-Type @'
using System; using System.Runtime.InteropServices;
public static class ScrollbarProbeClick {
  [StructLayout(LayoutKind.Sequential)] struct Point { public int X,Y; }
  [DllImport("user32.dll")] static extern bool ScreenToClient(IntPtr h, ref Point p);
  [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr c);
  [DllImport("user32.dll")] static extern IntPtr SendMessage(IntPtr h,uint m,IntPtr w,IntPtr l);
  public static void Click(long h,int x,int y) {
    IntPtr old=SetThreadDpiAwarenessContext(new IntPtr(-4));
    try { Point p=new Point{X=x,Y=y}; if(!ScreenToClient(new IntPtr(h),ref p)) throw new Exception("Bad coordinates");
      IntPtr pos=new IntPtr((p.X&65535)|((p.Y&65535)<<16));
      SendMessage(new IntPtr(h),0x201,new IntPtr(1),pos); SendMessage(new IntPtr(h),0x202,IntPtr.Zero,pos);
    } finally {SetThreadDpiAwarenessContext(old);}
  }
}
'@
$root = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]$SettingsHwnd)
if ($root.Current.ProcessId -ne $AppPid) { throw 'Wrong settings process' }
$name = switch ($Action) { 'toggle' {'隐藏页面滚动条'} 'apply' {'应用'} 'cancel' {'取消'} }
$condition = [System.Windows.Automation.PropertyCondition]::new(
    [System.Windows.Automation.AutomationElement]::NameProperty, $name)
$items = $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $condition)
foreach ($item in $items) {
    if ($item.Current.IsOffscreen) { continue }
    if ($Action -eq 'toggle') {
        $bounds = $item.Current.BoundingRectangle
        if ($bounds.Width -gt 100 -or $bounds.Height -gt 60) { continue }
        [ScrollbarProbeClick]::Click($SettingsHwnd, [int]($bounds.X+$bounds.Width/2), [int]($bounds.Y+$bounds.Height/2))
    } else {
        $item.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
    }
    Write-Output "Own settings action: $Action"
    exit 0
}
throw "Setting control unavailable: $name"
