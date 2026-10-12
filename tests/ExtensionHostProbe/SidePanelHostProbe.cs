using System.Reflection;
using System.Text.Json;
using GranblueBrowser;
using GranblueBrowser.Controls;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;

namespace ExtensionHostProbe;

public partial class App
{
    private async Task RunSidePanelHostProbeAsync()
    {
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", ChromeExtensionsEnabled = true, LocalCacheEnabled = false, CheckForUpdatesOnStartup = false }));
        await AppServices.InitializeAsync();
        _window = new MainWindow(); _window.AppWindow.Show(false);
        var view = (WebView2)Field<BrowserPane>(_window, "PrimaryBrowser").FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var source = Path.Combine(AppServices.ConfigurationDirectory, "panel-fixture");
        Directory.CreateDirectory(source);
        File.WriteAllText(Path.Combine(source, "manifest.json"), """
            {"manifest_version":3,"name":"Generic panel host fixture","version":"1.0","action":{},
             "permissions":["sidePanel","storage","tabs"],"side_panel":{"default_path":"panel.html"},
             "background":{"service_worker":"worker.js"}}
            """);
        File.WriteAllText(Path.Combine(source, "worker.js"), """
            chrome.runtime.onInstalled.addListener(()=>chrome.sidePanel.setPanelBehavior({openPanelOnActionClick:true}));
            chrome.action.onClicked.addListener(tab=>chrome.storage.local.set({clicked:tab.id}));
            """);
        foreach (var page in new[] { "panel.html", "tab.html", "popup.html" })
            File.WriteAllText(Path.Combine(source, page), "<!doctype html><html><head></head><body>Generic panel host fixture</body></html>");
        var entry = await AppServices.Extensions.AddAsync(view.CoreWebView2.Profile, source);
        async Task<JsonElement> Evaluate(BrowserExtensionEntry extension, string expression)
        {
            return await (Task<JsonElement>)typeof(MainWindow).GetMethod("ExecuteExtensionAsync", BindingFlags.NonPublic | BindingFlags.Instance)!
                .Invoke(_window, [extension, expression])!;
        }
        Task Click(BrowserExtensionEntry extension) => (Task)typeof(MainWindow).GetMethod("OpenExtensionActionAsync", BindingFlags.NonPublic | BindingFlags.Instance)!
            .Invoke(_window, [extension])!;
        object[] Windows(BrowserExtensionEntry extension)
        {
            var all = (System.Collections.IEnumerable)typeof(BrowserPopupService).GetField("OpenWindows", BindingFlags.NonPublic | BindingFlags.Static)!.GetValue(null)!;
            return all.Cast<object>().Where(x =>
                (x.GetType().GetProperty("WebView")?.GetValue(x) as Microsoft.Web.WebView2.Core.CoreWebView2)?.Source.StartsWith($"chrome-extension://{extension.ExtensionId}/") == true).ToArray();
        }
        string Url(object window) => ((Microsoft.Web.WebView2.Core.CoreWebView2)window.GetType().GetProperty("WebView")!.GetValue(window)!).Source;
        await Until(async () => (await Evaluate(entry, "chrome.sidePanel.getPanelBehavior()")).GetProperty("openPanelOnActionClick").GetBoolean());
        await Click(entry);
        await Until(() => Task.FromResult(Windows(entry).Length == 1 && Url(Windows(entry)[0]).EndsWith("/panel.html")));
        await Click(entry);
        if (Windows(entry).Length != 1) throw new Exception("Repeated panel clicks created duplicate windows");
        BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
        var target = await Evaluate(entry, "(async()=>{const tabs=await chrome.tabs.query({});return tabs.find(t=>t.url==='about:blank') || tabs[0];})()");
        var tabId = target.GetProperty("id").GetInt32();
        await Evaluate(entry, $"chrome.sidePanel.setOptions({{tabId:{tabId},path:'tab.html',enabled:true}})");
        await Click(entry);
        await Until(() => Task.FromResult(Windows(entry).Length == 1 && Url(Windows(entry)[0]).EndsWith("/tab.html")));
        BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
        await Evaluate(entry, $"chrome.sidePanel.setOptions({{tabId:{tabId},enabled:false}})");
        await Click(entry);
        if (Windows(entry).Length != 0) throw new Exception("Disabled panel was opened");
        await Until(async () => (await Evaluate(entry, "chrome.storage.local.get('clicked')")).TryGetProperty("clicked", out _));
        await Evaluate(entry, "chrome.action.setPopup({popup:'popup.html'})");
        await Click(entry);
        await Until(() => Task.FromResult(Windows(entry).Length == 1 && Url(Windows(entry)[0]).EndsWith("/popup.html")));
        BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
        await Evaluate(entry, "chrome.action.setPopup({popup:''})");
        await Evaluate(entry, "chrome.sidePanel.setPanelBehavior({openPanelOnActionClick:false})");
        await Evaluate(entry, $"chrome.sidePanel.setOptions({{tabId:{tabId},path:'tab.html',enabled:true}})");
        await (Task)typeof(MainWindow).GetMethod("OpenExtensionPageAsync", BindingFlags.NonPublic | BindingFlags.Instance)!
            .Invoke(_window, [entry, "panel.html", false, false])!;
        await Until(() => Task.FromResult(Windows(entry).Any(x => Url(x).EndsWith("/panel.html"))));
        var caller = (Microsoft.Web.WebView2.Core.CoreWebView2)Windows(entry).Single(x => Url(x).EndsWith("/panel.html"))
            .GetType().GetProperty("WebView")!.GetValue(Windows(entry).Single(x => Url(x).EndsWith("/panel.html")))!;
        await caller.ExecuteScriptAsync($"chrome.sidePanel.open({{tabId:{tabId}}})");
        await Until(() => Task.FromResult(Windows(entry).Any(x => Url(x).EndsWith("/tab.html"))));
        BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
        Console.WriteLine("PASS: real host action opens panel, reuses window, honors tab path and disabled state, preserves callback and popup branches");
        var callbackSource = Path.Combine(AppServices.ConfigurationDirectory, "callback-fixture");
        Directory.CreateDirectory(callbackSource);
        File.WriteAllText(Path.Combine(callbackSource, "manifest.json"), """
            {"manifest_version":3,"name":"Plain callback fixture","version":"1.0","action":{},
             "permissions":["storage"],"background":{"service_worker":"worker.js"}}
            """);
        File.WriteAllText(Path.Combine(callbackSource, "worker.js"), "chrome.action.onClicked.addListener(()=>chrome.storage.local.set({clicked:true}));");
        var callbackEntry = await AppServices.Extensions.AddAsync(view.CoreWebView2.Profile, callbackSource);
        await Click(callbackEntry);
        await Until(async () => (await Evaluate(callbackEntry, "chrome.storage.local.get('clicked')")).TryGetProperty("clicked", out _));
        Console.WriteLine("PASS: explicit tab-specific open and action callbacks without sidePanel permission");
        var args = Environment.GetCommandLineArgs();
        var realIndex = Array.IndexOf(args, "--real-extension");
        if (realIndex >= 0)
        {
            var real = await AppServices.Extensions.AddAsync(view.CoreWebView2.Profile, args[realIndex + 1]);
            await Until(async () => (await Evaluate(real, "chrome.sidePanel.getPanelBehavior()")).GetProperty("openPanelOnActionClick").GetBoolean());
            await Click(real);
            await Until(() => Task.FromResult(Windows(real).Length == 1 && Url(Windows(real)[0]).EndsWith("/" + real.SidePanelPage)));
            await Click(real);
            if (Windows(real).Length != 1) throw new Exception("Real extension created duplicate panels");
            BrowserPopupService.CloseExtensionWindows(real.ExtensionId);
            Console.WriteLine("PASS: real arcarum extension toolbar opens its panel in the production host");
        }
        _window.Close();
        Environment.Exit(0);
    }
}
