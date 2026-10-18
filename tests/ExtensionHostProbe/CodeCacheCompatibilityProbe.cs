using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices.WindowsRuntime;
using System.Text;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunCodeCacheCompatibilityProbeAsync()
    {
        var enabled = Environment.GetCommandLineArgs().Contains("--compatibility-enabled");
        void Check(bool value, string message)
        {
            if (!value) throw new Exception(message);
            Console.WriteLine("PASS: " + message);
        }
        Check(!new AppSettings().BackgroundCodeCacheCompatibilityEnabled, "existing profiles default to compatibility off");
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false,
            CacheDirectory = Path.Combine(Path.GetTempPath(), "Grancypher-CodeCache-Probe-" + Guid.NewGuid().ToString("N")),
            LocalCacheEnabled = true, MemoryCacheEnabled = true,
            BackgroundCodeCacheCompatibilityEnabled = enabled
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        var originalEnvironment = await AppServices.BrowserEnvironment.GetAsync();
        string? failed = null;
        core.ProcessFailed += (_, e) => failed = e.ProcessFailedKind.ToString();
        var shell = new ProcessStartInfo("powershell.exe") { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true };
        shell.ArgumentList.Add("-NoProfile");
        shell.ArgumentList.Add("-Command");
        shell.ArgumentList.Add($"(Get-CimInstance Win32_Process -Filter \"ProcessId = {core.BrowserProcessId}\").CommandLine");
        using (var process = Process.Start(shell)!)
        {
            var line = await process.StandardOutput.ReadToEndAsync();
            await process.WaitForExitAsync();
            Check(process.ExitCode == 0 && line.Contains("msedgewebview2", StringComparison.OrdinalIgnoreCase), "read isolated browser process arguments");
            Check(line.Contains("ConsumeCodeCacheOffThread") == enabled && line.Contains("BackgroundResourceFetch") == enabled,
                "actual browser flags match saved compatibility setting");
        }
        await Until(() => Task.FromResult(AppServices.ResourceCache.IsRegistered));
        Check(AppServices.Settings.Current.LocalCacheEnabled && AppServices.Settings.Current.MemoryCacheEnabled,
            "disk and RAM resource cache settings stay enabled");
        core.AddWebResourceRequestedFilter("https://compatibility.test/*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, e) => e.Response = core.Environment.CreateWebResourceResponse(
            new MemoryStream(Encoding.UTF8.GetBytes("<html><script>document.cookie='fixture=kept;path=/';localStorage.setItem('fixture','kept');window.fixtureReady=true;</script></html>")).AsRandomAccessStream(),
            200, "OK", "Content-Type: text/html");
        core.Navigate("https://compatibility.test/fixture");
        await Until(async () => await core.ExecuteScriptAsync("window.fixtureReady===true") == "true");
        Check(await core.ExecuteScriptAsync("document.cookie.includes('fixture=kept')&&localStorage.getItem('fixture')==='kept'") == "true",
            "JavaScript, cookies and local storage work");

        var window = new SettingsWindow(AppServices.Settings.Current, _window.AppWindow,
            _ => Task.CompletedTask, () => Task.CompletedTask, () => core.Profile);
        window.Activate();
        var root = Field<Grid>(window, "RootGrid");
        await Until(() => Task.FromResult(root.XamlRoot is not null));
        var toggle = Field<ToggleSwitch>(window, "BackgroundCodeCacheCompatibilityBox");
        Check(toggle.IsOn == enabled, "settings UI loads the saved state");
        // Exercise the real save path and decline immediate restart.
        Field<TextBox>(window, "HomeUrlBox").Text = "https://compatibility.test/fixture";
        bool? restart = null;
        window.SettingsSaved += async required => { restart = required; await AppServices.Settings.SaveAsync(); };
        toggle.IsOn = !enabled;
        var applying = (Task)typeof(SettingsWindow).GetMethod("ApplySettingsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(window, [false])!;
        IEnumerable<DependencyObject> Nodes(DependencyObject node)
        {
            yield return node;
            for (var i = 0; i < VisualTreeHelper.GetChildrenCount(node); i++)
                foreach (var child in Nodes(VisualTreeHelper.GetChild(node, i))) yield return child;
        }
        ContentDialog? Dialog() => VisualTreeHelper.GetOpenPopupsForXamlRoot(root.XamlRoot)
            .SelectMany(p => Nodes(p.Child)).OfType<ContentDialog>().FirstOrDefault();
        await Until(() => Task.FromResult(Dialog() is not null || applying.IsCompleted));
        var dialog = Dialog();
        Check(dialog is not null && restart == true, "changing compatibility requests restart; validation=" + Field<TextBlock>(window, "ValidationText").Text);
        dialog!.Hide();
        await applying;
        var saved = new SettingsService(AppServices.ConfigurationDirectory);
        await saved.LoadAsync();
        Check(saved.Current.BackgroundCodeCacheCompatibilityEnabled == !enabled, "toggle persists to the account settings");
        Check(saved.Current.LocalCacheEnabled && saved.Current.MemoryCacheEnabled, "saving compatibility preserves cache settings");
        Check(ReferenceEquals(await AppServices.BrowserEnvironment.GetAsync(), originalEnvironment), "pending setting reuses current browser until restart");
        Check(failed is null, "renderer remains alive");
        window.Close();
        Console.WriteLine("PASS: code cache compatibility mode " + enabled);
        _window.Close();
        Environment.Exit(0);
    }
}
