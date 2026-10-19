using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunSettingsLoadingProbeAsync()
    {
        void Check(bool value, string message)
        {
            if (!value) throw new Exception(message);
            Console.WriteLine("PASS: " + message);
        }
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new GranblueBrowser.Models.AppSettings
        {
            HomeUrl = "https://settings.test/", CheckForUpdatesOnStartup = false,
            CacheDirectory = Path.Combine(Path.GetTempPath(), "Grancypher-Settings-Probe-" + Guid.NewGuid().ToString("N")),
            ChromeExtensionsEnabled = false
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        await Until(() => Task.FromResult(pane.CoreWebView is not null));
        var core = pane.CoreWebView!;
        core.Navigate("about:blank");
        await Until(async () => await core.ExecuteScriptAsync("document.readyState==='complete'") == "true");
        await Task.Delay(500);
        // A debugger pause still allows WebView2's script API to evaluate code.
        // Occupy the isolated fixture renderer for a bounded period instead.
        var blocker = core.CallDevToolsProtocolMethodAsync("Runtime.evaluate", "{\"expression\":\"{const until=Date.now()+12000;while(Date.now()<until){}}\"}").AsTask();
        await Task.Delay(200);
        var blockedScript = core.ExecuteScriptAsync("true").AsTask();
        await Task.Delay(150);
        try
        {
            Check(!blockedScript.IsCompleted, "renderer script execution is actually blocked");
            typeof(MainWindow).GetMethod("SettingsButton_OnClick", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window, [null, new RoutedEventArgs()]);
            var settings = Field<SettingsWindow>(_window, "_settingsWindow");
            await Until(() => Task.FromResult(Field<Grid>(settings, "RootGrid").XamlRoot is not null));
            Field<TextBox>(settings, "HomeUrlBox").Text = "https://settings.test/applied";
            Field<ToggleSwitch>(settings, "ElementDraggingEnabledBox").IsOn = false;
            var applyMethod = typeof(SettingsWindow).GetMethod("ApplySettingsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
            var apply = (Task)applyMethod.Invoke(settings, [false])!;
            Check(await Task.WhenAny(apply, Task.Delay(3000)) == apply, "Apply completes without waiting for the blocked renderer");
            await apply;
            Check(Field<TextBlock>(settings, "ValidationText").Text.Contains("设置已应用"), "Apply reports success while browser synchronization is pending");
            Field<TextBox>(settings, "HomeUrlBox").Text = "https://settings.test/closed";
            Field<ToggleSwitch>(settings, "ElementDraggingEnabledBox").IsOn = true;
            var closed = false;
            settings.Closed += (_, _) => closed = true;
            apply = (Task)applyMethod.Invoke(settings, [true])!;
            Check(await Task.WhenAny(apply, Task.Delay(3000)) == apply, "Apply and close completes without waiting for the blocked renderer");
            await apply;
            Check(closed, "the real Settings window closes");
            var saved = new SettingsService(AppServices.ConfigurationDirectory);
            await saved.LoadAsync();
            Check(saved.Current.HomeUrl == "https://settings.test/closed" && saved.Current.ElementDraggingEnabled,
                "both saves reach disk while the renderer is blocked");
            Check(!Field<Task>(_window, "_browserSettingsRefreshTask").IsCompleted, "browser synchronization remains pending independently of Settings");
        }
        finally
        {
            await blocker.WaitAsync(TimeSpan.FromSeconds(20));
        }
        await blockedScript.WaitAsync(TimeSpan.FromSeconds(10));
        await Field<Task>(_window, "_browserSettingsRefreshTask").WaitAsync(TimeSpan.FromSeconds(15));
        Check(await core.ExecuteScriptAsync("window.__grancypherElementDraggingEnabled===true") == "true",
            "queued browser updates apply the latest saved setting after the renderer resumes");
        _window.Close();
        Environment.Exit(0);
    }
}
