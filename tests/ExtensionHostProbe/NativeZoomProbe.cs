using System.Text;
using System.Text.Json;
using GranblueBrowser.Services;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunNativeZoomProbeAsync()
    {
        var root = Path.Combine(Path.GetTempPath(), "Grancypher-native-zoom-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(root);
        Console.WriteLine("NATIVE ZOOM PROFILE: " + root);
        var window = new Window();
        var grid = new Grid();
        var primary = new WebView2();
        var helper = new WebView2 { Width = 1, Height = 1, Opacity = 0, HorizontalAlignment = HorizontalAlignment.Right };
        grid.Children.Add(primary);
        grid.Children.Add(helper);
        window.Content = grid;
        window.Activate();
        window.AppWindow.Resize(new Windows.Graphics.SizeInt32(900, 700));
        try
        {
            var environment = await CoreWebView2Environment.CreateWithOptionsAsync(null, Path.Combine(root, "WebView2"),
                new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true, AdditionalBrowserArguments = "--no-proxy-server" });
            await primary.EnsureCoreWebView2Async(environment);
            var core = primary.CoreWebView2;
            core.ProcessFailed += (_, e) => throw new Exception("Renderer failed: " + e.ProcessFailedKind);
            core.AddWebResourceRequestedFilter("https://game.granbluefantasy.jp/native-zoom-probe*", CoreWebView2WebResourceContext.All);
            core.WebResourceRequested += (_, e) => e.Response = environment.CreateWebResourceResponse(
                new MemoryStream(Encoding.UTF8.GetBytes("""
                    <!doctype html><style>body{margin:0}#mobage-game-container{width:320px}canvas{display:block;width:320px;height:220px;background:steelblue}</style>
                    <div id="mobage-game-container"><canvas id="map" width="640" height="440"></canvas></div>
                    <script>window.fixtureReady=true;</script>
                    """)).AsRandomAccessStream(), 200, "OK", "Content-Type: text/html\r\nCache-Control: no-store");
            core.Navigate("https://game.granbluefantasy.jp/native-zoom-probe");
            await Until(async () => await core.ExecuteScriptAsync("window.fixtureReady===true") == "true");
            var folder = ExtensionCaptureBroker.Prepare(root);
            var extension = await core.Profile.AddBrowserExtensionAsync(folder);
            await helper.EnsureCoreWebView2Async(environment);
            helper.CoreWebView2.Navigate($"chrome-extension://{extension.Id}/controller.html");
            await Until(async () => await helper.CoreWebView2.ExecuteScriptAsync("typeof captureTabId==='function'") == "true");
            async Task<JsonElement> Evaluate(string expression)
            {
                var key = "probe" + Guid.NewGuid().ToString("N");
                await helper.CoreWebView2.ExecuteScriptAsync($"(async()=>{{try{{globalThis['{key}']=JSON.stringify({{value:await ({expression})}});}}catch(e){{globalThis['{key}']=JSON.stringify({{error:e.message}});}}}})()");
                for (var attempt = 0; attempt < 100; attempt++)
                {
                    var result = await helper.CoreWebView2.ExecuteScriptAsync($"globalThis['{key}']??null");
                    if (result != "null")
                    {
                        using var json = JsonDocument.Parse(JsonSerializer.Deserialize<string>(result)!);
                        if (json.RootElement.TryGetProperty("error", out var error)) throw new InvalidOperationException(error.GetString());
                        return json.RootElement.GetProperty("value").Clone();
                    }
                    await Task.Delay(50);
                }
                throw new TimeoutException("Extension API evaluation timed out");
            }
            using var target = JsonDocument.Parse(await core.CallDevToolsProtocolMethodAsync("Target.getTargetInfo", "{}"));
            var tab = await Evaluate("captureTabId(" + JsonSerializer.Serialize(target.RootElement.GetProperty("targetInfo").GetProperty("targetId").GetString()) + ")");
            var tabId = tab.GetInt32();
            Console.WriteLine($"Runtime={environment.BrowserVersionString}; tab={tabId}; XamlDpi={primary.XamlRoot.RasterizationScale}");
            Console.WriteLine("BASELINE: " + await core.ExecuteScriptAsync("({dpr:devicePixelRatio,width:innerWidth,zoom:getComputedStyle(document.documentElement).zoom,rect:map.getBoundingClientRect().width})"));
            Console.WriteLine("APIS: " + await Evaluate("({setZoom:typeof chrome.tabs.setZoom,getZoom:typeof chrome.tabs.getZoom,setZoomSettings:typeof chrome.tabs.setZoomSettings})"));
            Console.WriteLine("SET: " + await Evaluate($"(async()=>{{await chrome.tabs.setZoomSettings({tabId},{{mode:'automatic',scope:'per-tab'}});await chrome.tabs.setZoom({tabId},1.3);return {{factor:await chrome.tabs.getZoom({tabId}),settings:await chrome.tabs.getZoomSettings({tabId})}};}})()"));
            await Task.Delay(500);
            Console.WriteLine("AFTER: " + await core.ExecuteScriptAsync("({dpr:devicePixelRatio,width:innerWidth,zoom:getComputedStyle(document.documentElement).zoom,rect:map.getBoundingClientRect().width})"));
            if (await core.ExecuteScriptAsync($"Math.abs(devicePixelRatio/{primary.XamlRoot.RasterizationScale.ToString(System.Globalization.CultureInfo.InvariantCulture)}-1.3)<.01&&getComputedStyle(document.documentElement).zoom==='1'") != "true")
                throw new Exception("Native API did not scale Chromium independently of CSS zoom");
            Console.WriteLine("PASS: Chromium automatic per-tab zoom in actual WinUI control");
        }
        finally { primary.Close(); helper.Close(); window.Close(); }
    }

    private async Task RunCssHostZoomProbeAsync()
    {
        if (Environment.GetEnvironmentVariable("GRANCYPHER_NATIVE_ZOOM") is not null)
            throw new Exception("Default-launch regression must run without the former native zoom trial override");
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        var settingsPath = Path.Combine(AppServices.ConfigurationDirectory, "settings.json");
        var silentDebugger = !Environment.GetCommandLineArgs().Contains("--silent-debugger-disabled");
        var restore = Environment.GetCommandLineArgs().Contains("--restore-css-zoom");
        if (restore && !File.Exists(settingsPath)) throw new Exception("Run the initial host probe before restore verification");
        if (!restore) File.WriteAllText(settingsPath, JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false, LocalCacheEnabled = true,
            CacheDirectory = Path.Combine(AppServices.ConfigurationDirectory, "Cache"),
            ChromeExtensionsEnabled = false, PrimaryBrowserZoom = 1.3, SecondaryBrowserZoom = 1.1,
            SilentDebuggerExtensionApiEnabled = silentDebugger,
            AutoCropGameContentOnPageLoad = false, WindowWidth = 1200, WindowHeight = 700
        }));
        else if (Environment.GetCommandLineArgs().Contains("--silent-debugger-disabled") || Environment.GetCommandLineArgs().Contains("--silent-debugger-enabled"))
        {
            var stored = System.Text.Json.Nodes.JsonNode.Parse(File.ReadAllText(settingsPath))!.AsObject();
            stored["SilentDebuggerExtensionApiEnabled"] = silentDebugger;
            File.WriteAllText(settingsPath, stored.ToJsonString());
        }
        await AppServices.InitializeAsync();
        Console.WriteLine($"HOST OPTIONS: silentDebugger={AppServices.Settings.Current.SilentDebuggerExtensionApiEnabled}; restore={restore}; thirdPartyExtensions={AppServices.Settings.Current.ChromeExtensionsEnabled}");
        _window = new MainWindow();
        _window.Activate();
        var primary = Field<BrowserPane>(_window, "PrimaryBrowser");
        var secondary = Field<BrowserPane>(_window, "SecondaryBrowser");
        secondary.Visibility = Visibility.Visible;
        Field<ColumnDefinition>(_window, "PrimaryColumn").Width = new GridLength(1, GridUnitType.Star);
        Field<ColumnDefinition>(_window, "SecondaryColumn").Width = new GridLength(1, GridUnitType.Star);
        await secondary.InitializeAsync();
        await Until(() => Task.FromResult(Field<bool>(primary, "_initialized") && Field<bool>(secondary, "_initialized")));
        var optionsProbe = new System.Diagnostics.ProcessStartInfo("powershell.exe")
        { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true };
        optionsProbe.ArgumentList.Add("-NoProfile");
        optionsProbe.ArgumentList.Add("-Command");
        optionsProbe.ArgumentList.Add($"(Get-CimInstance Win32_Process -Filter \"ProcessId = {primary.CoreWebView!.BrowserProcessId}\").CommandLine");
        using (var process = System.Diagnostics.Process.Start(optionsProbe)!)
        {
            var arguments = await process.StandardOutput.ReadToEndAsync();
            await process.WaitForExitAsync();
            if (process.ExitCode != 0 || !arguments.Contains("msedgewebview2", StringComparison.OrdinalIgnoreCase) ||
                arguments.Contains("--silent-debugger-extension-api") != AppServices.Settings.Current.SilentDebuggerExtensionApiEnabled)
                throw new Exception("Actual browser silent-debugger flag does not match saved state");
            Console.WriteLine($"PASS: actual browser silent-debugger flag matches saved state ({AppServices.Settings.Current.SilentDebuggerExtensionApiEnabled})");
        }
        const string address = "https://game.granbluefantasy.jp/native-host-zoom-fixture";
        const string otherOrigin = "https://native-zoom.example.test/native-host-zoom-fixture";
        foreach (var pane in new[] { primary, secondary })
        {
            var core = pane.CoreWebView!;
            core.AddWebResourceRequestedFilter(address + "*", CoreWebView2WebResourceContext.All);
            core.AddWebResourceRequestedFilter(otherOrigin, CoreWebView2WebResourceContext.All);
            core.WebResourceRequested += (_, e) => e.Response = core.Environment.CreateWebResourceResponse(
                new MemoryStream(Encoding.UTF8.GetBytes("""
                    <!doctype html><style>body{margin:0}#mobage-game-container,#wrapper{width:320px}</style>
                    <div id="mobage-game-container"><div id="wrapper"><canvas width="640" height="440" style="width:320px;height:220px"></canvas></div></div>
                    <script>window.fixtureReady=true;</script>
                    """)).AsRandomAccessStream(), 200, "OK", "Content-Type: text/html\r\nCache-Control: no-store");
            pane.Navigate(address);
        }
        async Task Check(BrowserPane pane, double factor)
        {
            var core = pane.CoreWebView!;
            var view = (WebView2)pane.FindName("GameView");
            var expectedDpr = view.XamlRoot.RasterizationScale.ToString(System.Globalization.CultureInfo.InvariantCulture);
            await Until(async () => await core.ExecuteScriptAsync($"window.fixtureReady===true&&Math.abs(devicePixelRatio-{expectedDpr})<.02&&Math.abs(parseFloat(getComputedStyle(document.documentElement).zoom)-{factor.ToString(System.Globalization.CultureInfo.InvariantCulture)})<.001&&!window.__grancypherNativeZoom&&!!window.__grancypherZoom") == "true");
            if (!GameInputBoundaryService.IsRegistered(core)) throw new Exception("CSS zoom requires map response boundary correction");
            if (await core.ExecuteScriptAsync("Object.hasOwn(window,'__grancypherInputBoundary')") != "false") throw new Exception("AMD input patch is present");
            if (!AppServices.ResourceCache.IsRegistered) throw new Exception("Resource cache was disabled");
            if (core.Source.StartsWith(address) && (!await pane.ReapplyGameCropAsync() || pane.LastGameContentWidth is not > 300)) throw new Exception("Crop measurement failed");
        }
        await Check(primary, 1.3);
        await Check(secondary, 1.1);
        if (restore) Console.WriteLine("PASS: saved primary/secondary CSS zoom restored in a new process");
        Console.WriteLine("PASS: primary 130%, secondary 110%, same origin; CSS zoom; response boundary correction active; no global AMD hook; resource cache retained");
        async Task NavigateAndWait(Action navigate)
        {
            var ready = new TaskCompletionSource<bool>();
            void Completed(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs e) => ready.TrySetResult(e.IsSuccess);
            primary.CoreWebView!.NavigationCompleted += Completed;
            try { navigate(); if (!await ready.Task.WaitAsync(TimeSpan.FromSeconds(15))) throw new Exception("Navigation failed"); }
            finally { primary.CoreWebView.NavigationCompleted -= Completed; }
        }
        await NavigateAndWait(() => primary.CoreWebView!.Reload());
        await Check(primary, 1.3);
        await NavigateAndWait(() => primary.Navigate(otherOrigin));
        await Check(primary, 1.3);
        await Check(secondary, 1.1);
        await NavigateAndWait(() => primary.Navigate(address + "/return"));
        await Check(primary, 1.3);
        await Check(secondary, 1.1);
        await NavigateAndWait(() => primary.Navigate(address + "/next"));
        await Until(() => Task.FromResult(primary.CoreWebView!.Source.EndsWith("/next")));
        await Check(primary, 1.3);
        await primary.CoreWebView!.ExecuteScriptAsync("window.dispatchEvent(new WheelEvent('wheel',{ctrlKey:true,deltaY:-100,cancelable:true}))");
        await Until(() => Task.FromResult(Math.Abs(AppServices.Settings.Current.PrimaryBrowserZoom - 1.4) < .001));
        await Check(primary, 1.4);
        await Check(secondary, 1.1);
        await primary.CoreWebView.ExecuteScriptAsync(BrowserZoomScript.Create(1.4));
        await primary.CoreWebView.ExecuteScriptAsync("window.dispatchEvent(new WheelEvent('wheel',{ctrlKey:true,deltaY:100,cancelable:true}))");
        await Until(() => Task.FromResult(Math.Abs(AppServices.Settings.Current.PrimaryBrowserZoom - 1.3) < .001));
        await Check(primary, 1.3);
        await Until(async () =>
        {
            using var settings = JsonDocument.Parse(await File.ReadAllTextAsync(Path.Combine(AppServices.ConfigurationDirectory, "settings.json")));
            return Math.Abs(settings.RootElement.GetProperty("PrimaryBrowserZoom").GetDouble() - 1.3) < .001;
        });
        await primary.CoreWebView.ExecuteScriptAsync("document.open();document.write('<style>body{margin:0}</style><div id=mobage-game-container style=width:320px><div id=wrapper style=width:320px></div></div><script>window.fixtureReady=true;</script>');document.close()");
        await primary.CoreWebView.ExecuteScriptAsync(BrowserZoomScript.Create(1.3));
        await Check(primary, 1.3);
        Console.WriteLine("PASS: reload, same/cross-origin navigation, Ctrl+wheel, saved settings, document replacement, independent secondary pane and crop measurements");
    }
}
