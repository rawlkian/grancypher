using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using System.Text.Json;

namespace GranblueBrowser;

public partial class App
{
    // Opt-in diagnostic: requests a public static library in a synthetic iframe only.
    // No game page, account API, UI automation, clicks, or gameplay actions are involved.
    private async Task RunCacheSmokeTestAsync()
    {
        if (!AppServices.ProfileName.StartsWith("CacheSmoke", StringComparison.Ordinal))
            throw new InvalidOperationException("Cache smoke tests require a separate CacheSmoke profile.");
        var window = new Window { Title = "Grancypher · 静态缓存实机检查" };
        _mainWindow = window;
        var view = new WebView2();
        window.Content = view;
        window.Activate();
        SettingsWindow? settings = null;
        var reportPath = Path.Combine(AppServices.ConfigurationDirectory, "cache-smoke-report.json");
        try
        {
            await view.EnsureCoreWebView2Async(await AppServices.BrowserEnvironment.GetAsync());
            AppServices.ResourceCache.Register(view.CoreWebView2);
            const string asset = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1790670663/js/vendor/require.js";
            var html = "<iframe srcdoc=\"<script src='" + asset + "'></script>\"></iframe>";
            view.CoreWebView2.NavigateToString(html);
            for (var i = 0; i < 150 && AppServices.ResourceCache.GetStatistics().Writes == 0; i++)
                await Task.Delay(200);
            var first = AppServices.ResourceCache.GetStatistics();
            if (first.Writes == 0) throw new IOException("First static asset was not stored.");
            view.CoreWebView2.NavigateToString(html);
            for (var i = 0; i < 100 && AppServices.ResourceCache.GetStatistics().Hits == 0; i++)
                await Task.Delay(200);
            if (AppServices.ResourceCache.GetStatistics().Hits == 0)
                throw new IOException("Repeated static asset was not served from the managed cache.");
            if (AppServices.Settings.Current.MemoryCacheEnabled)
            {
                var hits = AppServices.ResourceCache.GetStatistics().Hits;
                view.CoreWebView2.NavigateToString(html);
                for (var i = 0; i < 100 && AppServices.ResourceCache.GetStatistics().Hits <= hits; i++) await Task.Delay(100);
                if (AppServices.ResourceCache.GetMemoryCacheStatistics().Hits == 0)
                    throw new IOException("Optional RAM cache did not serve the warmed static asset.");
            }
            settings = new SettingsWindow(AppServices.Settings.Current, window.AppWindow,
                _ => Task.CompletedTask, () => Task.CompletedTask, () => view.CoreWebView2.Profile);
            settings.Activate();
            await Task.Delay(1500);
            var display = await settings.ReadCacheSmokeTestDisplayAsync();
            var localizedDisplays = new Dictionary<string, object>();
            var originalLanguage = AppServices.Settings.Current.Language;
            try
            {
                foreach (var language in Enum.GetValues<GranblueBrowser.Models.AppLanguage>())
                {
                    settings.Close();
                    AppServices.Settings.Current.Language = language;
                    settings = new SettingsWindow(AppServices.Settings.Current, window.AppWindow,
                        _ => Task.CompletedTask, () => Task.CompletedTask, () => view.CoreWebView2.Profile);
                    settings.Activate();
                    await Task.Delay(200);
                    localizedDisplays[language.ToString()] = await settings.ReadCacheSmokeTestDisplayAsync();
                }
            }
            finally { AppServices.Settings.Current.Language = originalLanguage; }
            var backdropChecks = new Dictionary<string, BackdropDiagnostic>();
            foreach (var mode in new[] { GranblueBrowser.Models.SurfaceMode.Mica, GranblueBrowser.Models.SurfaceMode.MicaAlt, GranblueBrowser.Models.SurfaceMode.Acrylic })
            {
                foreach (var keep in new[] { false, true })
                {
                    AppearanceService.ApplyBackdrop(window, new GranblueBrowser.Models.AppSettings
                    { SurfaceMode = mode, KeepBackdropWhenInactive = keep, MaterialStrength = 0.8 });
                    window.Activate();
                    await Task.Delay(100);
                    settings.Activate();
                    await Task.Delay(200);
                    var check = AppearanceService.ReadBackdropDiagnostic(window);
                    if (check.Supported && (check.HasFocus || check.IsInputActive != keep))
                        throw new IOException("Inactive backdrop policy failed: " + mode + "/" + keep);
                    backdropChecks[mode + "/keep=" + keep] = check;
                }
            }
            var dashboard = await AppServices.ResourceCache.GetDashboardAsync(true);
            await File.WriteAllTextAsync(reportPath, JsonSerializer.Serialize(new
            {
                Passed = dashboard.FileCount > 0 && dashboard.Session.Hits > 0,
                First = first, Dashboard = dashboard, Display = display,
                LocalizedDisplays = localizedDisplays,
                BackdropChecks = backdropChecks,
                Memory = AppServices.ResourceCache.GetMemoryCacheStatistics(),
                Downloads = AppServices.ResourceCache.GetDownloadStatistics(),
                Prefetch = AppServices.ResourceCache.GetPrefetchStatistics(),
                Dependency = AppServices.ResourceCache.GetDependencyPrefetchStatistics(),
                Executable = Environment.ProcessPath
            }, new JsonSerializerOptions { WriteIndented = true }));
        }
        catch (Exception ex)
        {
            await File.WriteAllTextAsync(reportPath, JsonSerializer.Serialize(new { Passed = false, Error = ex.ToString() }));
        }
        finally
        {
            await AppServices.ResourceCache.FlushAsync();
            settings?.Close();
            view.Close();
            window.Close();
            Exit();
        }
    }
}
