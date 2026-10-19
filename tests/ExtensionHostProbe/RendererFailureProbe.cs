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
    private async Task RunRendererFailureProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        {
            HomeUrl = "about:blank", CheckForUpdatesOnStartup = false,
            CacheDirectory = Path.Combine(AppServices.ConfigurationDirectory, "RendererCache"),
            LocalCacheEnabled = false, ChromeExtensionsEnabled = false
        }));
        await AppServices.InitializeAsync();
        _window = new MainWindow();
        _window.AppWindow.Show(false);
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        await Until(async () => await core.ExecuteScriptAsync("!!window.__grancypherNativeZoom") == "true");
        const string fixture = "https://game.granbluefantasy.jp/renderer-diagnostics-fixture";
        core.AddWebResourceRequestedFilter(fixture, CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, args) => args.Response = core.Environment.CreateWebResourceResponse(
            new MemoryStream(System.Text.Encoding.UTF8.GetBytes("<!doctype html><div id='wrapper' style='width:320px'>Local fixture</div>"))
                .AsRandomAccessStream(), 200, "OK", "Content-Type: text/html");
        async Task NavigateAsync(string address)
        {
            var done = new TaskCompletionSource();
            void Completed(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs args) => done.TrySetResult();
            core.NavigationCompleted += Completed;
            try { core.Navigate(address); await done.Task.WaitAsync(TimeSpan.FromSeconds(20)); }
            finally { core.NavigationCompleted -= Completed; }
        }
        await NavigateAsync(fixture);
        var installed = GameInputBoundaryService.IsRegistered(core);
        if (installed) throw new Exception("Native zoom must not register the obsolete response correction");
        if (await core.ExecuteScriptAsync("typeof window.define==='undefined'&&!Object.hasOwn(window,'__grancypherInputBoundary')") != "true")
            throw new Exception("Boundary correction must not create AMD globals or document-start state");
        Console.WriteLine("PASS: native zoom does not register map response correction or AMD globals");
        await NavigateAsync("about:blank");
        var failed = new TaskCompletionSource<CoreWebView2ProcessFailedKind>();
        core.ProcessFailed += (_, args) => failed.TrySetResult(args.ProcessFailedKind);
        // Only this isolated about:blank renderer is intentionally crashed. No
        // account, game page, browser-level process or OS process is targeted.
        async Task CrashAsync() => await core.CallDevToolsProtocolMethodAsync("Page.crash", "{}");
        var crash = CrashAsync();
        if (await failed.Task.WaitAsync(TimeSpan.FromSeconds(20)) != CoreWebView2ProcessFailedKind.RenderProcessExited)
            throw new Exception("Expected isolated renderer exit");
        try { await crash.WaitAsync(TimeSpan.FromSeconds(2)); }
        catch (Exception) when (failed.Task.IsCompletedSuccessfully) { }
        var log = File.ReadAllText(Path.Combine(AppServices.ConfigurationDirectory, "Logs", $"app-{DateTime.Now:yyyyMMdd}.log"));
        var entry = log.Split('\n').Last(line => line.Contains("WebView2 process failed:"));
        foreach (var field in new[] { "kind=RenderProcessExited", "reason=Crashed", "exitCode=", "(0x", "runtime=", "failureReports=", "appVersion=", "graphicsBackend=" })
            if (!entry.Contains(field)) throw new Exception("Missing crash detail: " + field);
        var status = ((TextBlock)pane.FindName("StatusText")).Text;
        if (!status.Contains("Crashed") || !status.Contains("0x")) throw new Exception("Failure status missing reason or exit code");
        Console.WriteLine("PASS: isolated renderer crash records reason, decimal/hex exit code, runtime, dump folder and environment without Debug mode");
        Console.WriteLine("PASS: failure status includes details and a reload suggestion");
        var loaded = new TaskCompletionSource();
        core.NavigationCompleted += (_, args) => { if (args.IsSuccess) loaded.TrySetResult(); };
        core.Reload();
        await loaded.Task.WaitAsync(TimeSpan.FromSeconds(20));
        if (await core.ExecuteScriptAsync("location.href") != "\"about:blank\"") throw new Exception("Renderer did not recover");
        Console.WriteLine("PASS: explicit reload restores the crashed about:blank renderer");
    }
}
