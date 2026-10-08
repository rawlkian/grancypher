using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private MemoWindow? _memoWindow;
    private readonly Button _memoButton = new();
    private bool _memoToolInitialized;

    private void InitializeMemoTool()
    {
        if (_memoToolInitialized) return;
        _memoToolInitialized = true;
        _memoButton.Style = (Style)Application.Current.Resources["SidebarButtonStyle"];
        _memoButton.Content = ColorfulIcons.Create(SidebarIconKind.Memo);
        ToolTipService.SetToolTip(_memoButton, LocalizationService.Translate("备忘录", AppServices.Settings.Current.Language));
        Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(_memoButton, "备忘录");
        _memoButton.Click += (_, _) => OpenMemo();
        ScaleSidebarButton(_memoButton);
    }

    private void OpenMemo()
    {
        if (_memoWindow is null)
        {
            _memoWindow = new MemoWindow(AppWindow);
            _memoWindow.Closed += (_, _) => _memoWindow = null;
        }
        _memoWindow.Activate();
    }
}
