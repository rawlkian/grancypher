using GranblueBrowser.Services;
using Microsoft.UI.Xaml;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private AppRelease? _availableRelease;
    private async void CheckForUpdatesOnStartup(object sender, RoutedEventArgs e)
    {
        RootGrid.Loaded -= CheckForUpdatesOnStartup;
        if (!AppServices.Settings.Current.CheckForUpdatesOnStartup) return;
        try
        {
            var release = await AppServices.Updates.CheckAsync();
            if (release is null || RootGrid.XamlRoot is null) return;
            _availableRelease = release;
            _aboutWindow?.ShowRelease(release);
            // Keep notifications in the About window; do not interrupt a game with a modal dialog.
            StatusText.Text = string.Format(LocalizationService.Translate("发现新版本 {0}，可在“关于”中更新。", AppServices.Settings.Current.Language), release.Version);
        }
        catch (Exception ex) { AppServices.Log($"Startup update check failed: {ex.Message}"); }
    }
}
