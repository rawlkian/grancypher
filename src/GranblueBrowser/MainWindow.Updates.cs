using GranblueBrowser.Services;
using GranblueBrowser.Controls;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private AppRelease? _availableRelease;
    private readonly CancellationTokenSource _startupUpdateCancellation = new();
    private ContentDialog? _startupUpdateDialog;
    private bool _startupUpdateNotified;
    private static bool IsSkippedStartupRelease(Version release)
    {
        static Version Normalize(Version version) => new(version.Major, version.Minor, Math.Max(version.Build, 0), Math.Max(version.Revision, 0));
        return Version.TryParse(AppServices.Settings.Current.SkippedStartupUpdateVersion, out var skipped) &&
            Normalize(skipped) == Normalize(release);
    }
    private async void CheckForUpdatesOnStartup(object sender, RoutedEventArgs e)
    {
        RootGrid.Loaded -= CheckForUpdatesOnStartup;
        if (!AppServices.Settings.Current.CheckForUpdatesOnStartup) return;
        try
        {
            var release = await AppServices.Updates.CheckAsync(_startupUpdateCancellation.Token);
            await NotifyStartupUpdateAsync(release);
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) { AppServices.Log($"Startup update check failed: {ex.Message}"); }
    }

    private async Task NotifyStartupUpdateAsync(AppRelease? release)
    {
        if (release is null || _extensionHostClosed || RootGrid.XamlRoot is null ||
            !AppServices.Settings.Current.CheckForUpdatesOnStartup) return;
        _availableRelease = release;
        _aboutWindow?.ShowRelease(release);
        if (_startupUpdateNotified || IsSkippedStartupRelease(release.Version)) return;
        var token = _startupUpdateCancellation.Token;
        // Wait for an existing dialog instead of losing the startup reminder.
        bool ContainsDialog(DependencyObject node)
        {
            if (node is ContentDialog) return true;
            for (var index = 0; index < VisualTreeHelper.GetChildrenCount(node); index++)
                if (ContainsDialog(VisualTreeHelper.GetChild(node, index))) return true;
            return false;
        }
        while (VisualTreeHelper.GetOpenPopupsForXamlRoot(RootGrid.XamlRoot).Any(popup => popup.Child is { } child && ContainsDialog(child)))
            await Task.Delay(150, token);
        if (_extensionHostClosed || !AppServices.Settings.Current.CheckForUpdatesOnStartup || IsSkippedStartupRelease(release.Version)) return;
        var language = AppServices.Settings.Current.Language;
        var dialog = new ContentDialog
        {
            XamlRoot = RootGrid.XamlRoot, RequestedTheme = RootGrid.ActualTheme,
            Content = new StartupUpdatePanel(release, language, RootGrid.ActualHeight, RootGrid.ActualWidth),
            PrimaryButtonText = release.Asset is null ? "查看发布说明" : "更新",
            SecondaryButtonText = "跳过此版本", CloseButtonText = "我知道了", DefaultButton = ContentDialogButton.Close
        };
        // Keep all three actions readable in narrow windows and longer UI translations.
        var actionTemplate = (DataTemplate)Microsoft.UI.Xaml.Markup.XamlReader.Load("<DataTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'><TextBlock Text='{Binding}' TextWrapping='Wrap' TextAlignment='Center'/></DataTemplate>");
        void FormatActions(DependencyObject node)
        {
            if (node is Button button && button.Name is "PrimaryButton" or "SecondaryButton" or "CloseButton")
            {
                button.Padding = new Thickness(6, 8, 6, 8);
                button.FontSize = 12;
                button.ContentTemplate = actionTemplate;
            }
            for (var index = 0; index < VisualTreeHelper.GetChildrenCount(node); index++)
                FormatActions(VisualTreeHelper.GetChild(node, index));
        }
        dialog.Loaded += (_, _) => FormatActions(dialog);
        LocalizationService.Apply(dialog, language);
        dialog.SecondaryButtonClick += async (_, args) =>
        {
            var deferral = args.GetDeferral();
            var settings = AppServices.Settings.Current;
            var previous = settings.SkippedStartupUpdateVersion;
            try
            {
                settings.SkippedStartupUpdateVersion = release.Version.ToString();
                await AppServices.Settings.SaveAsync();
            }
            catch (Exception ex)
            {
                settings.SkippedStartupUpdateVersion = previous;
                args.Cancel = true;
                ((StartupUpdatePanel)dialog.Content).ShowSaveError(LocalizationService.Translate("保存失败：", language) + ex.Message);
                AppServices.Log($"Could not save skipped update version: {ex}");
            }
            finally { deferral.Complete(); }
        };
        _startupUpdateNotified = true;
        _startupUpdateDialog = dialog;
        ContentDialogResult result;
        try { result = await ShowBrowserDialogAsync(dialog); }
        finally { _startupUpdateDialog = null; }
        if (result != ContentDialogResult.Primary || _extensionHostClosed) return;
        if (release.Asset is null)
        {
            await Windows.System.Launcher.LaunchUriAsync(new Uri(release.PageUrl));
            return;
        }
        AboutButton_OnClick(this, new RoutedEventArgs());
        if (_aboutWindow is { } about)
        {
            about.ShowRelease(release);
            await about.DownloadAndInstallUpdateAsync();
        }
    }
}
