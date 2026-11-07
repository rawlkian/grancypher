# 打印本探针自己启动的设置对话框里，文字类元素（下拉框 / 标签 / 按钮）的屏幕矩形。
# 只读，不点任何东西；给像素探针定位用。隐藏的也打出来，方便判断是没建还是没显示。
param([long]$SettingsHwnd, [int]$AppPid)
$ErrorActionPreference = 'Stop'
# 子进程按 UTF-8 解 stdout，不显式设就会拿到 cp936 的字节，中文元素名全变成替换符。
[Console]::OutputEncoding = New-Object System.Text.UTF8Encoding($false)

Add-Type -AssemblyName UIAutomationClient
Add-Type -AssemblyName UIAutomationTypes
$dialog = [System.Windows.Automation.AutomationElement]::FromHandle([IntPtr]$SettingsHwnd)
if ($dialog.Current.ProcessId -ne $AppPid) { throw 'Wrong dialog process' }
$scope = [System.Windows.Automation.TreeScope]::Descendants
$types = @('ComboBox', 'Text', 'Button')
$index = 0
foreach ($type in $types) {
    $condition = [System.Windows.Automation.PropertyCondition]::new(
        [System.Windows.Automation.AutomationElement]::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::$type)
    foreach ($element in $dialog.FindAll($scope, $condition)) {
        $b = $element.Current.BoundingRectangle
        $name = $element.Current.Name -replace '[\r\n]', ' '
        Write-Output ("ELEMENT kind={0} index={1} offscreen={2} rect={3},{4}x{5}x{6} name={7}" -f `
            $type, $index, [int]$element.Current.IsOffscreen, [int]$b.X, [int]$b.Y,
            [int]$b.Width, [int]$b.Height, $name)
        $index++
    }
}
