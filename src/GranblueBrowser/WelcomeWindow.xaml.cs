using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.Graphics;
using Windows.Storage.Pickers;
using WinRT.Interop;

namespace GranblueBrowser;

public sealed partial class WelcomeWindow : Window
{
    private readonly bool _reopenedFromSettings;
    private readonly OverlappedPresenter? _presenter;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor;
    private PointInt32 _dragStartWindow;

    public WelcomeWindow(bool reopenedFromSettings = false)
    {
        InitializeComponent();
        _reopenedFromSettings = reopenedFromSettings;
        Title = LocalizationService.Translate("Grancypher · 欢迎", AppServices.Settings.Current.Language);
        WindowInterop.SetOpacity(WindowNative.GetWindowHandle(this), AppServices.Settings.Current.WindowOpacity);
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(hasBorder: false, hasTitleBar: false);
        if (_presenter is not null)
        {
            _presenter.IsResizable = false;
            _presenter.IsMaximizable = false;
        }
        var area = DisplayArea.GetFromWindowId(AppWindow.Id, DisplayAreaFallback.Primary).WorkArea;
        var scale = WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(this));
        var width = Math.Min((int)Math.Ceiling(1180 * scale), Math.Max(1, area.Width - 30));
        var height = Math.Min((int)Math.Ceiling(850 * scale), Math.Max(1, area.Height - 30));
        AppWindow.Resize(new SizeInt32(width, height));
        AppWindow.Move(new PointInt32(area.X + (area.Width - width) / 2, area.Y + (area.Height - height) / 2));
        var logicalWidth = width / scale;
        var logicalHeight = height / scale;
        if (logicalWidth < 800)
        {
            HeroPanel.Visibility = Visibility.Collapsed;
            HeroColumn.Width = new GridLength(0);
        }
        if (logicalHeight < 650)
        {
            WelcomeContentGrid.Margin = new Thickness(20, 10, 20, 10);
            WelcomeSteps.Margin = new Thickness(0, 8, 0, 8);
            WelcomeSteps.Spacing = 8;
        }
        RootGrid.RequestedTheme = ElementTheme.Light;
        DataDirectoryBox.Text = reopenedFromSettings && !string.IsNullOrWhiteSpace(AppServices.Settings.Current.CookiesDirectory)
            ? AppServices.Settings.Current.CookiesDirectory : AppServices.DefaultCookiesDirectory;
        CacheDirectoryBox.Text = reopenedFromSettings && !string.IsNullOrWhiteSpace(AppServices.Settings.Current.CacheDirectory)
            ? AppServices.Settings.Current.CacheDirectory : AppServices.DefaultCacheDirectory;
        CacheSwitch.IsOn = reopenedFromSettings && AppServices.Settings.Current.LocalCacheEnabled;
        HighDpiSwitch.IsOn = AppServices.Settings.Current.HighDpiOptimizationEnabled;
        LanguageBox.SelectedIndex = (int)AppServices.Settings.Current.Language;
        LocalizationService.Apply(RootGrid, AppServices.Settings.Current.Language);
        if (reopenedFromSettings)
        {
            IntroDescription.Text = "检查程序资料的位置；更改将在重启 Grancypher 后生效。";
            StartButton.Content = "保存设置  →";
            LocalizationService.Apply(RootGrid, AppServices.Settings.Current.Language);
        }
    }

    public event Func<Task>? Completed;

    private void LanguageBox_OnSelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        Title = LocalizationService.Translate("Grancypher · 欢迎", (AppLanguage)Math.Max(0, LanguageBox.SelectedIndex));
        if (RootGrid is not null)
            LocalizationService.Apply(RootGrid, (AppLanguage)Math.Max(0, LanguageBox.SelectedIndex));
    }

    public void SetAlwaysOnTop(bool enabled)
    {
        if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled;
    }

    private async void ChooseDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        var picker = new FolderPicker();
        picker.FileTypeFilter.Add("*");
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        var folder = await picker.PickSingleFolderAsync();
        if (folder is null) return;
        DataDirectoryBox.Text = folder.Path;
    }

    private void UseDefaultButton_OnClick(object sender, RoutedEventArgs e) =>
        DataDirectoryBox.Text = AppServices.DefaultCookiesDirectory;

    private async void ChooseCacheDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        var picker = new FolderPicker();
        picker.FileTypeFilter.Add("*");
        InitializeWithWindow.Initialize(picker, WindowNative.GetWindowHandle(this));
        var folder = await picker.PickSingleFolderAsync();
        if (folder is not null) CacheDirectoryBox.Text = folder.Path;
    }

    private void UseDefaultCacheButton_OnClick(object sender, RoutedEventArgs e) =>
        CacheDirectoryBox.Text = AppServices.DefaultCacheDirectory;

    private async void StartButton_OnClick(object sender, RoutedEventArgs e)
    {
        StartButton.IsEnabled = false;
        try
        {
            var directory = AppServices.ValidateStorageDirectory(DataDirectoryBox.Text.Trim());
            var cacheDirectory = AppServices.ValidateStorageDirectory(CacheDirectoryBox.Text.Trim());
            var cookiesPrefix = directory + Path.DirectorySeparatorChar;
            var cachePrefix = cacheDirectory + Path.DirectorySeparatorChar;
            if (directory.Equals(cacheDirectory, StringComparison.OrdinalIgnoreCase) ||
                directory.StartsWith(cachePrefix, StringComparison.OrdinalIgnoreCase) ||
                cacheDirectory.StartsWith(cookiesPrefix, StringComparison.OrdinalIgnoreCase))
                throw new ArgumentException("Cookies 目录与缓存目录必须彼此独立，不能相同或互相包含。");
            AppServices.Settings.Current.CookiesDirectory = directory.Equals(
                AppServices.DefaultCookiesDirectory, StringComparison.OrdinalIgnoreCase) ? string.Empty : directory;
            AppServices.Settings.Current.CacheDirectory = cacheDirectory.Equals(
                AppServices.DefaultCacheDirectory, StringComparison.OrdinalIgnoreCase) ? string.Empty : cacheDirectory;
            AppServices.Settings.Current.LocalCacheEnabled = CacheSwitch.IsOn;
            AppServices.Settings.Current.HighDpiOptimizationEnabled = HighDpiSwitch.IsOn;
            AppServices.Settings.Current.Language = (AppLanguage)Math.Max(0, LanguageBox.SelectedIndex);
            await AppServices.Settings.SaveAsync();
            if (Completed is { } completed) await completed();
            if (!_reopenedFromSettings) AppServices.MarkWelcomeComplete();
            Close();
        }
        catch (Exception ex)
        {
            StatusText.Text = LocalizationService.Translate(ex.Message, AppServices.Settings.Current.Language);
            AppServices.Log($"Welcome setup failed: {ex}");
            StartButton.IsEnabled = true;
        }
    }

    private void CloseButton_OnClick(object sender, RoutedEventArgs e) => Close();

    private void TitleDragRegion_OnPointerPressed(object sender, PointerRoutedEventArgs e)
    {
        if (_presenter?.State != OverlappedPresenterState.Restored ||
            !e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed ||
            !WindowInterop.TryGetCursorPosition(out var cursor) ||
            !TitleDragRegion.CapturePointer(e.Pointer)) return;
        _dragPointerId = e.Pointer.PointerId;
        _dragStartCursor = cursor;
        _dragStartWindow = AppWindow.Position;
        e.Handled = true;
    }

    private void TitleDragRegion_OnPointerMoved(object sender, PointerRoutedEventArgs e)
    {
        if (_dragPointerId != e.Pointer.PointerId) return;
        if (!e.GetCurrentPoint(TitleDragRegion).Properties.IsLeftButtonPressed)
        {
            StopDragging(e.Pointer);
            return;
        }
        if (!WindowInterop.TryGetCursorPosition(out var cursor)) return;
        AppWindow.Move(new PointInt32(
            _dragStartWindow.X + cursor.X - _dragStartCursor.X,
            _dragStartWindow.Y + cursor.Y - _dragStartCursor.Y));
        e.Handled = true;
    }

    private void TitleDragRegion_OnPointerReleased(object sender, PointerRoutedEventArgs e) => StopDragging(e.Pointer);
    private void TitleDragRegion_OnPointerCanceled(object sender, PointerRoutedEventArgs e) => StopDragging(e.Pointer);
    private void TitleDragRegion_OnPointerCaptureLost(object sender, PointerRoutedEventArgs e) => _dragPointerId = null;

    private void StopDragging(Pointer pointer)
    {
        if (_dragPointerId != pointer.PointerId) return;
        _dragPointerId = null;
        TitleDragRegion.ReleasePointerCapture(pointer);
    }
}
