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
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunPageScrollbarsProbeAsync()
    {
        void Check(bool value, string message)
        {
            if (!value) throw new Exception(message);
            Console.WriteLine("PASS: " + message);
        }
        Check(!new AppSettings().HidePageScrollbars, "webpage scrollbar hiding defaults off");
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "https://scrollbars.test/", CheckForUpdatesOnStartup = false,
            CacheDirectory = Path.Combine(Path.GetTempPath(), "Grancypher-Scrollbars-Probe-" + Guid.NewGuid().ToString("N")),
            ChromeExtensionsEnabled = false, StartInSplitView = true
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.Activate();
        var primary = Field<BrowserPane>(_window, "PrimaryBrowser");
        var secondary = Field<BrowserPane>(_window, "SecondaryBrowser");
        await primary.InitializeAsync();
        await secondary.InitializeAsync();
        var cores = new[] { primary.CoreWebView!, secondary.CoreWebView! };
        const string html = "<html><style>html{overflow:scroll}body{margin:0;background:white}::-webkit-scrollbar{width:24px;height:24px;background:rgb(255,0,0)}::-webkit-scrollbar-thumb{background:rgb(255,0,0)}</style><div style='width:2400px;height:6000px'>Scrollable fixture</div><script>window.fixtureReady=true</script></html>";
        foreach (var core in cores)
        {
            core.AddWebResourceRequestedFilter("https://scrollbars.test/*", CoreWebView2WebResourceContext.All);
            core.WebResourceRequested += (_, args) => args.Response = core.Environment.CreateWebResourceResponse(
                new MemoryStream(Encoding.UTF8.GetBytes(html)).AsRandomAccessStream(), 200, "OK", "Content-Type: text/html");
            core.Navigate("https://scrollbars.test/fixture");
            await Until(async () => await core.ExecuteScriptAsync("window.fixtureReady===true") == "true");
        }
        var output = Path.GetFullPath("artifacts/page-scrollbars-probe");
        Directory.CreateDirectory(output);
        async Task Capture(string name, bool expectHidden)
        {
            await Task.Delay(150);
            using var screenshot = JsonDocument.Parse(await cores[0].CallDevToolsProtocolMethodAsync("Page.captureScreenshot", "{\"format\":\"png\"}"));
            var file = Path.Combine(output, name + ".png");
            File.WriteAllBytes(file, Convert.FromBase64String(screenshot.RootElement.GetProperty("data").GetString()!));
            using var image = File.OpenRead(file).AsRandomAccessStream();
            var decoder = await Windows.Graphics.Imaging.BitmapDecoder.CreateAsync(image);
            var pixels = (await decoder.GetPixelDataAsync(Windows.Graphics.Imaging.BitmapPixelFormat.Rgba8,
                Windows.Graphics.Imaging.BitmapAlphaMode.Ignore, new Windows.Graphics.Imaging.BitmapTransform(),
                Windows.Graphics.Imaging.ExifOrientationMode.IgnoreExifOrientation,
                Windows.Graphics.Imaging.ColorManagementMode.DoNotColorManage)).DetachPixelData();
            var red = 0;
            for (var i = 0; i < pixels.Length; i += 4)
                if (pixels[i] > 230 && pixels[i + 1] < 30 && pixels[i + 2] < 30) red++;
            Check(expectHidden ? red == 0 : red > 500, $"actual scrollbar painting: {name}; red pixels={red}");
        }
        async Task Reload(CoreWebView2 core)
        {
            var reloaded = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
            void Completed(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs args) => reloaded.TrySetResult();
            core.NavigationCompleted += Completed;
            try { core.Reload(); await reloaded.Task.WaitAsync(TimeSpan.FromSeconds(10)); }
            finally { core.NavigationCompleted -= Completed; }
        }
        async Task SetHidden(bool hidden)
        {
            typeof(MainWindow).GetMethod("SettingsButton_OnClick", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window, [null, new RoutedEventArgs()]);
            var settings = Field<SettingsWindow>(_window, "_settingsWindow");
            await Until(() => Task.FromResult(Field<Grid>(settings, "RootGrid").XamlRoot is not null));
            var toggle = Field<ToggleSwitch>(settings, "HidePageScrollbarsBox");
            Check(toggle.IsOn == AppServices.Settings.Current.HidePageScrollbars, "appearance toggle loads the saved value");
            toggle.IsOn = hidden;
            await (Task)typeof(SettingsWindow).GetMethod("ApplySettingsAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(settings, [true])!;
            await Field<Task>(_window, "_browserSettingsRefreshTask").WaitAsync(TimeSpan.FromSeconds(15));
            var saved = new SettingsService(AppServices.ConfigurationDirectory);
            await saved.LoadAsync();
            Check(saved.Current.HidePageScrollbars == hidden, "appearance toggle persists per profile");
        }
        await Capture("visible", false);
        await SetHidden(true);
        foreach (var core in cores) await Reload(core);
        await Capture("hidden-before-scrolling", true);
        foreach (var core in cores)
        {
            Check(await core.ExecuteScriptAsync("document.documentElement.scrollHeight>innerHeight") == "true", "page remains vertically scrollable in either pane");
            await core.CallDevToolsProtocolMethodAsync("Input.dispatchMouseEvent", "{\"type\":\"mouseWheel\",\"x\":100,\"y\":100,\"deltaX\":0,\"deltaY\":500}");
            await Until(async () => double.Parse(await core.ExecuteScriptAsync("scrollY"), System.Globalization.CultureInfo.InvariantCulture) > 0);
        }
        Check(true, "native wheel input still scrolls both panes");
        await Capture("hidden-while-scrolling", true);
        await Reload(cores[0]);
        await Capture("hidden-after-reload", true);
        await SetHidden(false);
        foreach (var core in cores) await Reload(core);
        await Capture("restored", false);
        Console.WriteLine("Screenshots: " + output);
        _window.Close();
        Environment.Exit(0);
    }
}
