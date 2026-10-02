using GranblueBrowser.Interop;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using System.Diagnostics;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Input;
using Windows.Graphics;
using Microsoft.Windows.Storage.Pickers;
using WinRT.Interop;

namespace GranblueBrowser;

public sealed partial class WelcomeWindow : Window
{
    private readonly bool _reopenedFromSettings;
    private readonly OverlappedPresenter? _presenter;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor;
    private PointInt32 _dragStartWindow;
    private ProfileRelocationMode _profileMode = ProfileRelocationMode.Move;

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
        DataDirectoryBox.Text = AppServices.ConfigurationDirectory;
        CacheDirectoryBox.Text = reopenedFromSettings && !string.IsNullOrWhiteSpace(AppServices.Settings.Current.CacheDirectory)
            ? AppServices.Settings.Current.CacheDirectory : AppServices.DefaultCacheDirectory;
        CacheSwitch.IsOn = AppServices.Settings.Current.LocalCacheEnabled;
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

    private string T(string text) => LocalizationService.Translate(text,
        (AppLanguage)Math.Max(0, LanguageBox.SelectedIndex));

    private async void ChooseProfileDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        try
        {
            var picker = new FolderPicker(AppWindow.Id);
            var folder = await picker.PickSingleFolderAsync();
            if (folder is null) return;
            if (folder.Path.Equals(AppServices.ConfigurationDirectory, StringComparison.OrdinalIgnoreCase))
            {
                UseDefaultProfileButton_OnClick(sender, e);
                return;
            }
            var mode = ProfileRelocationMode.Move;
            AppSettings? existing = null;
            if (File.Exists(Path.Combine(folder.Path, "settings.json")))
            {
                existing = ProfileService.ValidateExistingConfiguration(folder.Path);
                mode = ProfileRelocationMode.Existing;
            }
            else if (_reopenedFromSettings)
            {
                var choice = new ContentDialog
                {
                    XamlRoot = RootGrid.XamlRoot,
                    Title = T("所选目录没有用户配置文件"),
                    Content = T("是否将当前用户配置和 Cookies 迁移到所选目录？选择新建则创建空白配置，不带入现有 Cookies。"),
                    PrimaryButtonText = T("迁移当前配置"),
                    SecondaryButtonText = T("新建配置"),
                    CloseButtonText = T("取消")
                };
                var result = await choice.ShowAsync();
                if (result == ContentDialogResult.None) return;
                mode = result == ContentDialogResult.Primary ? ProfileRelocationMode.Move : ProfileRelocationMode.New;
            }
            DataDirectoryBox.Text = folder.Path;
            _profileMode = mode;
            SetExistingProfilePreview(existing);
            StatusText.Text = string.Empty;
        }
        catch (Exception ex) { StatusText.Text = T(ex.Message); }
    }

    private void UseDefaultProfileButton_OnClick(object sender, RoutedEventArgs e)
    {
        DataDirectoryBox.Text = AppServices.ConfigurationDirectory;
        _profileMode = ProfileRelocationMode.Move;
        SetExistingProfilePreview(null);
        StatusText.Text = string.Empty;
    }

    private void SetExistingProfilePreview(AppSettings? existing)
    {
        var settings = existing ?? AppServices.Settings.Current;
        CacheDirectoryBox.Text = string.IsNullOrWhiteSpace(settings.CacheDirectory)
            ? AppServices.DefaultCacheDirectory : settings.CacheDirectory;
        CacheSwitch.IsOn = settings.LocalCacheEnabled;
        HighDpiSwitch.IsOn = settings.HighDpiOptimizationEnabled;
        LanguageBox.SelectedIndex = (int)settings.Language;
        LanguageBox.IsEnabled = CacheSwitch.IsEnabled = HighDpiSwitch.IsEnabled =
            ChooseCacheDirectoryButton.IsEnabled = UseDefaultCacheButton.IsEnabled = existing is null;
        LocalizationService.SetText(ProfileDirectoryHint, existing is null
            ? "选择存放 settings.json 的文件夹，Cookies 自动保存在该文件夹下的 WebView2 子目录。"
            : "所选目录已有有效用户配置，将加载其中的设置和 Cookies，不覆盖已有配置。", settings.Language);
    }

    private async void ChooseCacheDirectoryButton_OnClick(object sender, RoutedEventArgs e)
    {
        var picker = new FolderPicker(AppWindow.Id);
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
                throw new ArgumentException("用户配置目录与缓存目录必须彼此独立，不能相同或互相包含。");
            var profileChanged = !directory.Equals(AppServices.ConfigurationDirectory, StringComparison.OrdinalIgnoreCase);
            if (profileChanged)
                AppServices.Profiles.ScheduleRelocation(AppServices.ProfileName, directory, _profileMode);
            if (_profileMode != ProfileRelocationMode.Existing)
            {
                AppServices.Settings.Current.CookiesDirectory = AppServices.DefaultCookiesDirectory;
                AppServices.Settings.Current.CacheDirectory = cacheDirectory.Equals(
                    AppServices.DefaultCacheDirectory, StringComparison.OrdinalIgnoreCase) ? string.Empty : cacheDirectory;
                AppServices.Settings.Current.LocalCacheEnabled = CacheSwitch.IsOn;
                AppServices.Settings.Current.HighDpiOptimizationEnabled = HighDpiSwitch.IsOn;
                AppServices.Settings.Current.Language = (AppLanguage)Math.Max(0, LanguageBox.SelectedIndex);
                await AppServices.Settings.SaveAsync();
            }
            if (profileChanged)
            {
                var launch = new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "Grancypher.exe")) { UseShellExecute = true };
                launch.ArgumentList.Add("--profile");
                launch.ArgumentList.Add(AppServices.ProfileName);
                launch.ArgumentList.Add("--migrate-data");
                launch.ArgumentList.Add("--wait-for-pid");
                launch.ArgumentList.Add(Environment.ProcessId.ToString());
                Process.Start(launch);
                if (!_reopenedFromSettings) AppServices.MarkWelcomeComplete();
                Application.Current.Exit();
                return;
            }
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
