using System.Reflection;
using System.Runtime.InteropServices;
using System.Text.Json;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace ExtensionPopupProbe;

public partial class App : Application
{
    private Window? _owner;
    public App() => InitializeComponent();

    protected override async void OnLaunched(LaunchActivatedEventArgs args)
    {
        try
        {
            _owner = new Window { Content = new Grid(), Title = "Isolated extension popup regression" };
            _owner.Activate();
            await VerifyRememberedTarouSizeAsync();
            var root = Path.Combine(Path.GetTempPath(), "Grancypher-Popup-" + Guid.NewGuid().ToString("N"));
            var folder = Path.Combine(root, "extension");
            Directory.CreateDirectory(folder);
            File.WriteAllText(Path.Combine(folder, "manifest.json"), """
                {"manifest_version":3,"name":"Popup regression","version":"1.0","action":{"default_popup":"action.html"}}
                """);
            File.WriteAllText(Path.Combine(folder, "action.html"), """
                <!doctype html><html><head><style>body{margin:0 auto;font:13.6px sans-serif}#menu{width:279.9px}</style></head><body><script src="action.js"></script></body></html>
                """);
            File.WriteAllText(Path.Combine(folder, "action.js"), """
                setTimeout(()=>{document.body.innerHTML='<div id="menu"><div style="height:70px">Loading</div></div>';},20);
                setTimeout(()=>{document.querySelector('#menu').innerHTML='<div style="height:280px">Complete menu</div>';},60);
                location.hash='active-tab';
                // Continuous same-size measurements must not starve first reveal.
                setInterval(()=>window.__grancypherPopupLayoutReport?.(),60);
                """);
            File.WriteAllText(Path.Combine(folder, "options.html"), "<!doctype html><html><body id='dashboard'>Dashboard loaded</body></html>");
            AppServices.BrowserEnvironment.Environment = await CoreWebView2Environment.CreateWithOptionsAsync(null,
                Path.Combine(root, "profile"), new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true });
            var manager = new WebView2();
            ((Grid)_owner.Content).Children.Add(manager);
            await manager.EnsureCoreWebView2Async(AppServices.BrowserEnvironment.Environment);
            var extension = await manager.CoreWebView2.Profile.AddBrowserExtensionAsync(folder);
            var url = $"chrome-extension://{extension.Id}/action.html";

            for (var round = 0; round < 4; round++)
            {
                _owner.Activate();
                await Task.Delay(500);
                await BrowserPopupService.OpenUrlAsync(url, "Probe", compact:true, extensionPopup:true, anchor:_owner.AppWindow);
                var core = AppServices.Extensions.Views.Last();
                Assert(Opacity(core) == 0, "Loading popup was visible before initial layout");
                await UntilAsync(async () => await core.ExecuteScriptAsync("document.querySelector('#menu')?.textContent === 'Complete menu'") == "true");
                await Task.Delay(500);
                await UntilAsync(() => Task.FromResult(Opacity(core) == 255));
                var firstSize = ClientSize(core);
                await Task.Delay(400);
                Assert(ClientSize(core) == firstSize, "Popup size did not settle");
                Assert(firstSize.Height > 250, "Async menu remained clipped to its partial height");
                Assert(await core.ExecuteScriptAsync("Math.abs(innerWidth-document.body.getBoundingClientRect().width)<=1") == "true", "Auto margins made the centered menu expand into empty space");
                Console.WriteLine("PASS: async menu settles at " + firstSize);

                await core.ExecuteScriptAsync("document.querySelector('#menu').innerHTML='<div id=scroll style=\"height:70px;overflow:auto\"><div style=\"height:350px\">Scrollable menu</div></div>'");
                await Task.Delay(400);
                var scrollSize = ClientSize(core);
                Assert(scrollSize.Height < firstSize.Height, "Authored scroll viewport was expanded into empty space");
                await core.ExecuteScriptAsync("document.querySelector('#scroll').firstElementChild.style.height='420px'");
                await Task.Delay(400);
                Assert(ClientSize(core) == scrollSize, "Hidden scrolling content changed the popup viewport");
                Console.WriteLine("PASS: authored scroll viewport remains stable without blank space");

                // Request a real native new window, then close its opener while the
                // destination is still initializing. This used to crash set_NewWindow.
                await core.ExecuteScriptAsync(round % 2 == 0
                    ? "window.open('options.html');setTimeout(()=>window.close(),50)"
                    : "chrome.tabs.create({url:chrome.runtime.getURL('options.html')});setTimeout(()=>window.close(),50)");
                await UntilAsync(async () =>
                {
                    foreach (var view in AppServices.Extensions.Views.ToArray())
                        if (view.Source.Contains("options.html") && await view.ExecuteScriptAsync("!!document.querySelector('#dashboard')") == "true") return true;
                    return false;
                });
                await Task.Delay(400);
                Assert(!AppServices.Extensions.Views.Contains(core), "Opener did not close after handoff");
                Console.WriteLine("PASS: dashboard loads after opener closes during initialization");
                BrowserPopupService.CloseExtensionWindows(extension.Id);
                await Task.Delay(500);
            }
            manager.Close();
            Console.WriteLine("PASS: native WinUI popup regressions; isolated artifacts: " + root);
        }
        catch (Exception ex) { Console.Error.WriteLine(ex); Environment.ExitCode = 1; }
        finally { _owner?.Close(); Exit(); }
    }

    private static async Task VerifyRememberedTarouSizeAsync()
    {
        const string key = "/probe/tarou.html";
        var settings = AppServices.Settings.Current;
        var originalDpi = settings.HighDpiOptimizationEnabled;
        Window Create() => (Window)Activator.CreateInstance(
            typeof(BrowserPopupService).GetNestedType("BrowserPopupWindow", BindingFlags.NonPublic)!,
            new object?[] { "Tarou size regression", true, true, key, false })!;
        try
        {
            foreach (var dpiEnabled in new[] { false, true })
            {
                settings.HighDpiOptimizationEnabled = dpiEnabled;
                foreach (var tall in new[] { false, true })
                {
                    settings.TarouWindowSizes.Remove(key);
                    var first = Create();
                    first.Activate();
                    await Task.Delay(150);
                    var work = Microsoft.UI.Windowing.DisplayArea.GetFromWindowId(first.AppWindow.Id,
                        Microsoft.UI.Windowing.DisplayAreaFallback.Primary).WorkArea;
                    first.AppWindow.Resize(new Windows.Graphics.SizeInt32(
                        tall ? work.Width : Math.Min(440, work.Width - 100),
                        tall ? work.Height : Math.Min(600, work.Height - 100)));
                    await Task.Delay(200);
                    var actual = first.AppWindow.Size;
                    var scale = dpiEnabled ? GranblueBrowser.Interop.WindowInterop.GetDpiScale(
                        WinRT.Interop.WindowNative.GetWindowHandle(first)) : 1;
                    first.Close();
                    await Task.Delay(100);
                    var saved = settings.TarouWindowSizes[key];
                    Assert(saved.Width == (int)Math.Round(actual.Width / scale) &&
                        saved.Height == (int)Math.Round(actual.Height / scale), "Tarou bounds were not saved");
                    var second = Create();
                    second.Activate();
                    await Task.Delay(200);
                    var reopened = second.AppWindow.Size;
                    second.Close();
                    Assert(Math.Abs(reopened.Width - actual.Width) <= 1 &&
                        Math.Abs(reopened.Height - actual.Height) <= 1,
                        $"Tarou bounds changed after reopening: {actual.Width}x{actual.Height} -> {reopened.Width}x{reopened.Height}");
                    Console.WriteLine($"PASS: Tarou size restored: {actual.Width}x{actual.Height}; DPI optimization={dpiEnabled}");
                }
            }
        }
        finally
        {
            settings.HighDpiOptimizationEnabled = originalDpi;
            settings.TarouWindowSizes.Remove(key);
        }
    }

    private static Windows.Graphics.SizeInt32 ClientSize(CoreWebView2 core)
        => PopupWindow(core).AppWindow.ClientSize;

    private static byte Opacity(CoreWebView2 core)
    {
        GetLayeredWindowAttributes(WinRT.Interop.WindowNative.GetWindowHandle(PopupWindow(core)), out _, out var alpha, out _);
        return alpha;
    }

    private static Window PopupWindow(CoreWebView2 core)
    {
        var service = typeof(BrowserPopupService);
        var windows = (System.Collections.IEnumerable)service.GetField("OpenWindows", BindingFlags.Static | BindingFlags.NonPublic)!.GetValue(null)!;
        foreach (Window window in windows)
            if (ReferenceEquals(window.GetType().GetProperty("WebView")!.GetValue(window), core)) return window;
        throw new Exception("Popup window missing");
    }
    private static async Task UntilAsync(Func<Task<bool>> condition)
    {
        for (var attempt = 0; attempt < 100; attempt++) { if (await condition()) return; await Task.Delay(100); }
        throw new TimeoutException("Popup did not reach expected state");
    }
    private static void Assert(bool success, string message) { if (!success) throw new Exception(message); }
    [DllImport("user32.dll")] private static extern bool GetLayeredWindowAttributes(nint hwnd, out uint color, out byte alpha, out uint flags);
}
