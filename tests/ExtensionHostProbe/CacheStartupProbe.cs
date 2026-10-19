using System.Runtime.InteropServices.WindowsRuntime;
using System.Text;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace ExtensionHostProbe;

public partial class App
{
    // Reuse one isolated profile across separate invocations to exercise cold
    // then warm disk-cache startup. All requests are answered locally.
    private async Task RunCacheStartupProbeAsync()
    {
        var arguments = Environment.GetCommandLineArgs();
        string ReadArgument(string name)
        {
            var index = Array.IndexOf(arguments, name);
            if (index < 0) throw new Exception("Missing " + name);
            return File.ReadAllText(arguments[index + 1]);
        }
        var jquery = ReadArgument("--jquery-path");
        var jqueryEnd = jquery.IndexOf("\ndefine(\"underscore\"", StringComparison.Ordinal);
        if (jqueryEnd >= 0) jquery = jquery[..jqueryEnd];
        var touch = ReadArgument("--touch-module-path");
        var start = touch.IndexOf("define('util/touch'", StringComparison.Ordinal);
        if (start < 0) throw new Exception("No named util/touch module");
        var end = touch.IndexOf("\ndefine(", start, StringComparison.Ordinal);
        touch = end < 0 ? touch[start..] : touch[start..end];
        const string page = "https://game.granbluefantasy.jp/cache-startup-fixture";
        const string cdn = "https://prd-game-a-granbluefantasy.akamaized.net/assets/1791424018/js/";
        var scripts = new Dictionary<string, string>
        {
            [cdn + "vendor/require.js"] = ReadArgument("--requirejs-path"),
            [cdn + "lib/common.js"] = jquery,
            [cdn + "lib/locallib.js"] = touch,
            [page + "/dependency.js"] = File.ReadAllText(Path.Combine(AppContext.BaseDirectory, "game-touch-dependency.js"))
        };
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = page, CheckForUpdatesOnStartup = false, LocalCacheEnabled = true,
            CacheDirectory = Path.Combine(AppServices.ConfigurationDirectory, "StartupCache"),
            ChromeExtensionsEnabled = false, PrimaryBrowserZoom = 1, ProxyMode = ProxyMode.Direct
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        string? failure = null;
        core.ProcessFailed += (_, args) => failure = $"{args.ProcessFailedKind}; {args.Reason}; 0x{unchecked((uint)args.ExitCode):X8}";
        core.AddWebResourceRequestedFilter("*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, args) =>
        {
            if (args.Response is not null) return;
            var script = scripts.TryGetValue(args.Request.Uri, out var content);
            var html = args.Request.Uri == page;
            content ??= html ? $$"""
                <!doctype html><style>body{margin:0}#mobage-game-container,#wrapper{width:320px}canvas{width:320px;height:260px}</style>
                <div id="mobage-game-container"><div id="wrapper"><canvas class="prt-quest-canvas" width="640" height="520"></canvas></div></div>
                <script>window.fixtureErrors=[];addEventListener('error',e=>fixtureErrors.push(e.message));</script>
                <script src="{{cdn}}vendor/require.js"></script>
                <script src="{{cdn}}lib/common.js"></script>
                <script src="{{page}}/dependency.js"></script>
                <script>window.originalDefine=define;window.originalJQuery=jQuery;</script>
                <script src="{{cdn}}lib/locallib.js"></script>
                <script>require(['util/touch','jquery'],()=>{window.fixtureReady=true;},e=>fixtureErrors.push(String(e)));</script>
                """ : "";
            args.Response = core.Environment.CreateWebResourceResponse(new MemoryStream(Encoding.UTF8.GetBytes(content)).AsRandomAccessStream(),
                script || html ? 200 : 404, script || html ? "OK" : "Not Found",
                "Content-Type: " + (script ? "text/javascript" : "text/html") + "\r\nCache-Control: " +
                (script ? "public, max-age=31536000, immutable" : "no-store"));
        };
        async Task WaitReady()
        {
            for (var attempt = 0; attempt < 200; attempt++)
            {
                if (failure is not null) throw new Exception("Renderer failed: " + failure);
                if (await core.ExecuteScriptAsync("window.fixtureReady===true") == "true")
                {
                    if (await core.ExecuteScriptAsync("define===originalDefine&&jQuery===originalJQuery&&!Object.hasOwn(window,'__grancypherInputBoundary')") != "true")
                        throw new Exception("Global loader/dependency was replaced during cached startup");
                    if (await core.ExecuteScriptAsync("""
                        (()=>{
                            if (getComputedStyle(document.documentElement).zoom !== '1') return false;
                            const canvas=document.querySelector('canvas');let hits=0;
                            const received=()=>hits++;canvas.addEventListener('touchstart',received);
                            const rect=canvas.getBoundingClientRect();const x=rect.left+rect.width*.9;
                            canvas.dispatchEvent(new MouseEvent('mousedown',{bubbles:true,clientX:x,clientY:20}));
                            canvas.dispatchEvent(new MouseEvent('mouseup',{bubbles:true,clientX:x,clientY:20}));
                            canvas.removeEventListener('touchstart',received);return hits===1;
                        })()
                        """) != "true") throw new Exception("Cached module lost its edge input correction");
                    return;
                }
                await Task.Delay(100);
            }
            throw new Exception("Startup fixture timed out: " + await core.ExecuteScriptAsync("window.fixtureErrors"));
        }
        await WaitReady();
        Console.WriteLine($"STARTUP: nativeZoom={NativeBrowserZoom.IsEnabled}; mapFixRegistered={GameInputBoundaryService.IsRegistered(core)}; runtime={core.Environment.BrowserVersionString}; cache={JsonSerializer.Serialize(AppServices.ResourceCache.GetStatistics())}");
        for (var iteration = 0; iteration < 3; iteration++)
        {
            await Task.Delay(300);
            var done = new TaskCompletionSource();
            void Completed(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs args) => done.TrySetResult();
            core.NavigationCompleted += Completed;
            try { core.Reload(); await done.Task.WaitAsync(TimeSpan.FromSeconds(20)); }
            finally { core.NavigationCompleted -= Completed; }
            await WaitReady();
            if (await core.ExecuteScriptAsync("fixtureErrors.length===0") != "true") throw new Exception("Page error");
        }
        Console.WriteLine("PASS: three native HTTP-cache warm reloads");
        await core.CallDevToolsProtocolMethodAsync("Network.setCacheDisabled", "{\"cacheDisabled\":true}");
        for (var iteration = 0; iteration < 2; iteration++)
        {
            var done = new TaskCompletionSource();
            void Completed(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs args) => done.TrySetResult();
            core.NavigationCompleted += Completed;
            try { core.Reload(); await done.Task.WaitAsync(TimeSpan.FromSeconds(20)); }
            finally { core.NavigationCompleted -= Completed; }
            await WaitReady();
        }
        await AppServices.ResourceCache.FlushAsync();
        foreach (var path in Directory.EnumerateFiles(Path.Combine(AppServices.ConfigurationDirectory, "StartupCache", "ManagedResources"), "*.body", SearchOption.AllDirectories))
            if (File.ReadAllText(path).Contains("grancypher:displayed-input-boundary", StringComparison.Ordinal))
                throw new Exception("A rewritten response replaced the original persistent cache entry");
        if (AppServices.ResourceCache.GetStatistics().Hits == 0) throw new Exception("No managed disk-cache hit; warm-cache path untested");
        Console.WriteLine("PASS: two production managed-cache reloads; " + JsonSerializer.Serialize(AppServices.ResourceCache.GetStatistics()));
    }
}
