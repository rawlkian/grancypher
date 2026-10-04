using GranblueBrowser.Interop;
using GranblueBrowser.Services;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Input;
using Microsoft.UI.Xaml.Controls;
using System.Runtime.InteropServices;
using Windows.Graphics;
using WinRT.Interop;

namespace GranblueBrowser;

public sealed partial class AboutWindow : Window
{
    private AppRelease? _release;
    private CancellationTokenSource? _updateCancellation;
    private string? _downloadedPackage;
    private bool _closed;
    private readonly OverlappedPresenter? _presenter;
    private uint? _dragPointerId;
    private PointInt32 _dragStartCursor;
    private PointInt32 _dragStartWindow;

    public AboutWindow(AppWindow owner)
    {
        InitializeComponent();
        Title = "Grancypher · 关于";
        AppWindow.SetIcon(Path.Combine(AppContext.BaseDirectory, "Assets", "GranblueLogo.ico"));
        _presenter = AppWindow.Presenter as OverlappedPresenter;
        _presenter?.SetBorderAndTitleBar(hasBorder: true, hasTitleBar: false);
        if (_presenter is not null)
        {
            _presenter.IsResizable = false;
            _presenter.IsMaximizable = false;
        }

        var area = DisplayArea.GetFromWindowId(owner.Id, DisplayAreaFallback.Primary).WorkArea;
        var scale = WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(this));
        var width = Math.Min((int)Math.Ceiling(480 * scale), area.Width);
        var height = Math.Min((int)Math.Ceiling(570 * scale), area.Height);
        AppWindow.Resize(new SizeInt32(width, height));
        AppWindow.Move(new PointInt32(
            Math.Clamp(owner.Position.X + (owner.Size.Width - width) / 2, area.X, area.X + area.Width - width),
            Math.Clamp(owner.Position.Y + (owner.Size.Height - height) / 2, area.Y, area.Y + area.Height - height)));

        var version = typeof(App).Assembly.GetName().Version;
        VersionText.Text = $"版本 {version?.ToString(3) ?? "0.1.0"} · Windows {RuntimeInformation.ProcessArchitecture}";
        StartupUpdateCheck.IsChecked = AppServices.Settings.Current.CheckForUpdatesOnStartup;
        Closed += (_, _) => { _closed = true; _updateCancellation?.Cancel(); };
        RefreshAppearance();
    }

    private string T(string source) => LocalizationService.Translate(source, AppServices.Settings.Current.Language);

    public void ShowRelease(AppRelease release)
    {
        if (_updateCancellation is not null || _closed) return;
        _release = release;
        _downloadedPackage = null;
        UpdateStatus.Text = string.Format(T("发现新版本 {0}"), release.Version);
        ReleaseLink.NavigateUri = new Uri(release.PageUrl);
        ReleaseLink.Visibility = Visibility.Visible;
        InstallUpdateButton.Visibility = release.Asset is null ? Visibility.Collapsed : Visibility.Visible;
        if (release.Asset is null) UpdateStatus.Text += "\n" + T("未找到适配当前架构且可校验的更新包，请前往 Release 手动下载。");
    }

    private async void StartupUpdateCheck_OnClick(object sender, RoutedEventArgs e)
    {
        try
        {
            AppServices.Settings.Current.CheckForUpdatesOnStartup = StartupUpdateCheck.IsChecked == true;
            await AppServices.Settings.SaveAsync();
        }
        catch (Exception ex) { UpdateStatus.Text = T("保存失败：") + ex.Message; }
    }

    private async void CheckUpdateButton_OnClick(object sender, RoutedEventArgs e)
    {
        CheckUpdateButton.IsEnabled = InstallUpdateButton.IsEnabled = false;
        _updateCancellation = new();
        UpdateStatus.Text = T("正在检查更新…");
        try
        {
            var release = await AppServices.Updates.CheckAsync(_updateCancellation.Token);
            if (_closed) return;
            if (release is not null)
            {
                _updateCancellation.Dispose();
                _updateCancellation = null;
                ShowRelease(release);
            }
            else
            {
                _release = null;
                InstallUpdateButton.Visibility = ReleaseLink.Visibility = Visibility.Collapsed;
                UpdateStatus.Text = T("当前已是最新版本。");
            }
        }
        catch (Exception ex) { if (!_closed) UpdateStatus.Text = T("检查更新失败：") + ex.Message; }
        finally
        {
            _updateCancellation?.Dispose(); _updateCancellation = null;
            if (!_closed) CheckUpdateButton.IsEnabled = InstallUpdateButton.IsEnabled = true;
        }
    }

    private void CancelUpdateButton_OnClick(object sender, RoutedEventArgs e) => _updateCancellation?.Cancel();

    private async void InstallUpdateButton_OnClick(object sender, RoutedEventArgs e) => await DownloadAndInstallUpdateAsync();

    public async Task DownloadAndInstallUpdateAsync()
    {
        if (_release?.Asset is not { } asset || _closed || _updateCancellation is not null) return;
        CheckUpdateButton.IsEnabled = InstallUpdateButton.IsEnabled = false;
        _updateCancellation = new();
        try
        {
            while (RootGrid.XamlRoot is null && !_closed)
                await Task.Delay(50, _updateCancellation.Token);
            if (_closed) return;
            if (_downloadedPackage is null)
            {
                UpdateProgress.Value = 0;
                UpdateProgress.Visibility = CancelUpdateButton.Visibility = Visibility.Visible;
                UpdateStatus.Text = T("正在下载更新…");
                var progress = new Progress<double>(value => { if (!_closed) UpdateProgress.Value = value; });
                _downloadedPackage = await AppServices.Updates.DownloadAsync(asset, progress, _updateCancellation.Token);
            }
            if (_closed || _updateCancellation.IsCancellationRequested) return;
            CancelUpdateButton.Visibility = Visibility.Collapsed;
            UpdateStatus.Text = T("更新包已校验，等待安装。");
            var dialog = new ContentDialog
            {
                XamlRoot = RootGrid.XamlRoot, Title = T("安装更新"),
                Content = T("更新包已校验。安装将关闭当前程序，完成后重新打开当前账户。请先关闭其他账户窗口。"),
                PrimaryButtonText = T("关闭并更新"), CloseButtonText = T("稍后"), DefaultButton = ContentDialogButton.Close
            };
            if (await dialog.ShowAsync() != ContentDialogResult.Primary || _closed) return;
            await AppServices.Settings.SaveAsync();
            await AppServices.ResourceCache.FlushAsync();
            await AppServices.Updates.StartApplyAsync(_downloadedPackage, asset.Installer, AppServices.ProfileName);
            // Close the main window so window position and browser resources are saved normally.
            ((App)Application.Current).CloseForUpdate();
        }
        catch (OperationCanceledException) { if (!_closed) UpdateStatus.Text = T("更新已取消。"); }
        catch (Exception ex) { if (!_closed) UpdateStatus.Text = T("更新失败：") + ex.Message; AppServices.Log($"Update failed: {ex}"); }
        finally
        {
            _updateCancellation.Dispose(); _updateCancellation = null;
            if (!_closed)
            {
                CheckUpdateButton.IsEnabled = InstallUpdateButton.IsEnabled = true;
                CancelUpdateButton.Visibility = UpdateProgress.Visibility = Visibility.Collapsed;
            }
        }
    }

    public void RefreshAppearance()
    {
        var settings = AppServices.Settings.Current;
        Title = LocalizationService.Translate("Grancypher · 关于", settings.Language);
        AppearanceService.Apply(settings, RootGrid);
        LocalizationService.Apply(RootGrid, settings.Language);
        AppearanceService.ApplyBackdrop(this, settings);
        WindowInterop.SetOpacity(WindowNative.GetWindowHandle(this), settings.WindowOpacity);
    }

    public void SetAlwaysOnTop(bool enabled)
    {
        if (_presenter is not null) _presenter.IsAlwaysOnTop = enabled;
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
