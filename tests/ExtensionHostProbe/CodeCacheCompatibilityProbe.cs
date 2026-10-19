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
        var args = Environment.GetCommandLineArgs();
        var jsEnabled = args.Contains("--background-js-enabled");
        var resourcesEnabled = !args.Contains("--background-resources-disabled") && !args.Contains("--compatibility-enabled");
        var toggleResources = args.Contains("--toggle-resource-optimization");
        void Check(bool value, string message)
        {
            if (!value) throw new Exception(message);
            Console.WriteLine("PASS: " + message);
        }
        Check(!new AppSettings().BackgroundJsCacheOptimizationEnabled && new AppSettings().BackgroundResourceLoadingOptimizationEnabled, "defaults: background JS off, resource loading on");
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false,
            CacheDirectory = Path.Combine(Path.GetTempPath(), "Grancypher-CodeCache-Probe-" + Guid.NewGuid().ToString("N")),
            LocalCacheEnabled = true, MemoryCacheEnabled = true,
            BackgroundJsCacheOptimizationEnabled = jsEnabled,
            BackgroundResourceLoadingOptimizationEnabled = resourcesEnabled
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
            Check(line.Contains("ConsumeCodeCacheOffThread") == !jsEnabled && line.Contains("BackgroundResourceFetch") == !resourcesEnabled,
                "actual browser flags independently match both saved optimization settings");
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
        var jsToggle = Field<ToggleSwitch>(window, "BackgroundJsCacheOptimizationBox");
        var resourceToggle = Field<ToggleSwitch>(window, "BackgroundResourceLoadingOptimizationBox");
        Check(jsToggle.IsOn == jsEnabled && resourceToggle.IsOn == resourcesEnabled, "settings UI loads both independent options");
        var toggle = toggleResources ? resourceToggle : jsToggle;
        if (args.Contains("--capture-compatibility-ui"))
        {
            Field<Border>(window, "BlackScreenCompatibilityGroup").StartBringIntoView(new BringIntoViewOptions { VerticalAlignmentRatio = 0 });
            await Task.Delay(500);
            var bitmap = new Microsoft.UI.Xaml.Media.Imaging.RenderTargetBitmap();
            await bitmap.RenderAsync(root);
            var pixels = await bitmap.GetPixelsAsync();
            var path = Path.GetFullPath("artifacts/split-optimizations-validation/settings.png");
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            using var stream = File.Create(path).AsRandomAccessStream();
            var encoder = await Windows.Graphics.Imaging.BitmapEncoder.CreateAsync(Windows.Graphics.Imaging.BitmapEncoder.PngEncoderId, stream);
            encoder.SetPixelData(Windows.Graphics.Imaging.BitmapPixelFormat.Bgra8, Windows.Graphics.Imaging.BitmapAlphaMode.Premultiplied,
                (uint)bitmap.PixelWidth, (uint)bitmap.PixelHeight, 96, 96, pixels.ToArray());
            await encoder.FlushAsync();
        }
        // Exercise the real save path and decline immediate restart.
        Field<TextBox>(window, "HomeUrlBox").Text = "https://compatibility.test/fixture";
        bool? restart = null;
        window.SettingsSaved += async required => { restart = required; await AppServices.Settings.SaveAsync(); };
        toggle.IsOn = !toggle.IsOn;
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
        Check(saved.Current.BackgroundJsCacheOptimizationEnabled == (toggleResources ? jsEnabled : !jsEnabled) &&
              saved.Current.BackgroundResourceLoadingOptimizationEnabled == (toggleResources ? !resourcesEnabled : resourcesEnabled),
            "changing one optimization persists without changing the other");
        Check(saved.Current.LocalCacheEnabled && saved.Current.MemoryCacheEnabled, "saving compatibility preserves cache settings");
        Check(ReferenceEquals(await AppServices.BrowserEnvironment.GetAsync(), originalEnvironment), "pending setting reuses current browser until restart");
        Check(failed is null, "renderer remains alive");
        window.Close();
        Console.WriteLine($"PASS: background JS={jsEnabled}; resources={resourcesEnabled}; toggledResources={toggleResources}");
        _window.Close();
        Environment.Exit(0);
    }
}
