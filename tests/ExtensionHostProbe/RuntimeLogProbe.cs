using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunRuntimeLogProbeAsync()
    {
        void Check(bool value, string message)
        {
            if (!value) throw new Exception(message);
            Console.WriteLine("PASS: " + message);
        }
        var enabled = Environment.GetCommandLineArgs().Contains("--logging-enabled");
        var path = RuntimeLogService.FilePath(AppServices.ConfigurationDirectory);
        Check(AppServices.Settings.Current.RuntimeLogEnabled == enabled, "saved logging preference is available before application initialization");
        if (enabled)
            Check(File.ReadAllText(path).Contains("App constructor entered."), "logging enabled at startup captures the App constructor");
        else
            Check(!Directory.Exists(Path.GetDirectoryName(path)), "logging off at startup creates no Logs directory");
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            RuntimeLogEnabled = enabled, HomeUrl = "https://runtime-log.test/", CheckForUpdatesOnStartup = false,
            CacheDirectory = Path.Combine(Path.GetTempPath(), "Grancypher-RuntimeLog-Probe-" + Guid.NewGuid().ToString("N")),
            ChromeExtensionsEnabled = false
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        await Until(() => Task.FromResult(pane.CoreWebView is not null));
        pane.CoreWebView!.Navigate("about:blank");
        async Task SetLogging(bool value)
        {
            typeof(MainWindow).GetMethod("SettingsButton_OnClick", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window, [null, new RoutedEventArgs()]);
            var settings = Field<SettingsWindow>(_window, "_settingsWindow");
            await Until(() => Task.FromResult(Field<Grid>(settings, "RootGrid").XamlRoot is not null));
            var toggle = Field<ToggleSwitch>(settings, "RuntimeLogEnabledBox");
            Check(toggle.IsOn == AppServices.Settings.Current.RuntimeLogEnabled, "experimental toggle loads the saved state");
            toggle.IsOn = value;
            await (Task)typeof(SettingsWindow).GetMethod("ApplySettingsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(settings, [true])!;
            await Field<Task>(_window, "_browserSettingsRefreshTask").WaitAsync(TimeSpan.FromSeconds(15));
            var saved = new SettingsService(AppServices.ConfigurationDirectory);
            await saved.LoadAsync();
            Check(saved.Current.RuntimeLogEnabled == value, "logging preference persists without restart");
        }
        await SetLogging(true);
        AppServices.Log("runtime-log-probe: enabled");
        Check(File.ReadAllText(path).Contains("runtime-log-probe: enabled"), "enabling through Settings immediately permits application log entries");
        await SetLogging(false);
        var original = File.ReadAllBytes(path);
        AppServices.Log("runtime-log-probe: disabled");
        _window.Close();
        Check(File.ReadAllBytes(path).SequenceEqual(original), "disabling stops entries including window-close logging and preserves the old file");
        Environment.Exit(0);
    }
}
