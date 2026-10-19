using GranblueBrowser.Services;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private Task _browserSettingsRefreshTask = Task.CompletedTask;
    private bool _browserSettingsRefreshPending;

    private void RequestBrowserSettingsRefresh()
    {
        _browserSettingsRefreshPending = true;
        if (_browserSettingsRefreshTask.IsCompleted)
            _browserSettingsRefreshTask = RefreshBrowserSettingsAsync();
    }

    private async Task RefreshBrowserSettingsAsync()
    {
        // Saving and closing Settings must not depend on a responsive renderer.
        // Keep updates serialized and repeat with the latest settings if another
        // save arrives while an earlier browser operation is still pending.
        while (_browserSettingsRefreshPending && !_extensionHostClosed)
        {
            _browserSettingsRefreshPending = false;
            var failed = false;
            (string Name, Func<Task> Apply)[] updates =
            [
                ("webpage scrollbars", PageScrollbarService.ApplyToAllAsync),
                ("extensions", () => AppServices.Extensions.ApplyExperimentalStateAsync(ActiveBrowser.Profile ?? PrimaryBrowser.Profile)),
                ("primary user scripts", PrimaryBrowser.RefreshUserScriptsAsync),
                ("secondary user scripts", SecondaryBrowser.RefreshUserScriptsAsync),
                ("primary notification audio", () => PrimaryBrowser.CoreWebView is { } core ? TarouNotificationAudio.RegisterAsync(core) : Task.CompletedTask),
                ("secondary notification audio", () => SecondaryBrowser.CoreWebView is { } core ? TarouNotificationAudio.RegisterAsync(core) : Task.CompletedTask),
                ("primary shortcuts", PrimaryBrowser.RefreshShortcutsAsync),
                ("secondary shortcuts", SecondaryBrowser.RefreshShortcutsAsync),
                ("primary interaction", PrimaryBrowser.RefreshInteractionSettingsAsync),
                ("secondary interaction", SecondaryBrowser.RefreshInteractionSettingsAsync)
            ];
            foreach (var update in updates)
            {
                if (_extensionHostClosed) return;
                try { await update.Apply(); }
                catch (Exception ex)
                {
                    failed = true;
                    AppServices.Log($"Settings saved; browser update failed ({update.Name}): {ex}");
                }
            }
            if (_extensionHostClosed) return;
            try
            {
                RefreshExtensionButtons();
                if (failed)
                    StatusText.Text = LocalizationService.Translate("设置已保存；部分浏览器设置未能立即应用，请刷新页面或重启程序。", AppServices.Settings.Current.Language);
            }
            catch (Exception ex) { AppServices.Log($"Browser settings status update failed: {ex}"); }
        }
    }
}
