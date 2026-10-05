using System.Reflection;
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
    private async Task RunSolomonisHostProbeAsync()
    {
        var arguments = Environment.GetCommandLineArgs();
        var source = arguments[Array.IndexOf(arguments, "--solomonis-probe") + 1];
        if (!File.Exists(Path.Combine(source, "manifest.json"))) throw new Exception("Pass an unpacked Solomonis directory after --solomonis-probe");
        Directory.CreateDirectory(AppServices.ConfigurationDirectory);
        File.WriteAllText(Path.Combine(AppServices.ConfigurationDirectory, "settings.json"), JsonSerializer.Serialize(new AppSettings
        { HomeUrl = "about:blank", ChromeExtensionsEnabled = true, CheckForUpdatesOnStartup = false, LocalCacheEnabled = false }));
        await AppServices.InitializeAsync();
        _window = new MainWindow(); _window.Activate();
        var pane = Field<BrowserPane>(_window, "PrimaryBrowser");
        var view = (WebView2)pane.FindName("GameView");
        await Until(() => Task.FromResult(view.CoreWebView2 is not null));
        var core = view.CoreWebView2;
        var exceptions = new List<string>();
        core.GetDevToolsProtocolEventReceiver("ServiceWorker.workerErrorReported").DevToolsProtocolEventReceived += (_, e) => exceptions.Add(e.ParameterObjectAsJson);
        await core.CallDevToolsProtocolMethodAsync("ServiceWorker.enable", "{}");
        var env = core.Environment;
        var intercepted = new HashSet<CoreWebView2>();
        void Intercept(CoreWebView2 target)
        {
            if (!intercepted.Add(target)) return;
            target.AddWebResourceRequestedFilter("https://game.granbluefantasy.jp/*", CoreWebView2WebResourceContext.All, CoreWebView2WebResourceRequestSourceKinds.All);
            target.AddWebResourceRequestedFilter("https://prd-game-a-granbluefantasy.akamaized.net/*", CoreWebView2WebResourceContext.All, CoreWebView2WebResourceRequestSourceKinds.All);
            target.WebResourceRequested += (_, e) =>
            {
                if (e.Request.Uri.StartsWith("https://prd-game-a-granbluefantasy.akamaized.net/"))
                {
                    e.Response = env.CreateWebResourceResponse(new MemoryStream(Convert.FromBase64String("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a3ioAAAAASUVORK5CYII=")).AsRandomAccessStream(), 200, "OK", "Content-Type: image/png");
                    return;
                }
                var data = e.Request.Uri.Contains("party_status") ? "[{\"hp\":17,\"max_hp\":20}]" : e.Request.Uri.Contains("spacebook_status_list") ? "{\"status_list\":[]}" : "<!doctype html><html><body>Isolated game fixture</body></html>";
                e.Response = env.CreateWebResourceResponse(new MemoryStream(Encoding.UTF8.GetBytes(data)).AsRandomAccessStream(), 200, "OK", "Content-Type: " + (data.StartsWith('<') ? "text/html" : "application/json"));
            };
        }
        Intercept(core);
        var entry = await AppServices.Extensions.AddAsync(core.Profile, source, new BrowserExtensionEntry { PinnedToToolbar = true });
        var controllers = Field<System.Collections.IDictionary>(_window, "_extensionControllers");
        await Until(() => Task.FromResult(controllers.Contains(entry.Id)));
        Intercept(((WebView2)controllers[entry.Id]!.GetType().GetProperty("View")!.GetValue(controllers[entry.Id])!).CoreWebView2);
        var execute = typeof(MainWindow).GetMethod("ExecuteExtensionAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
        Task<JsonElement> Extension(string expression) => (Task<JsonElement>)execute.Invoke(_window, [entry, expression])!;
        void Check(bool passed, string message) { if (!passed) throw new Exception(message); Console.WriteLine("PASS: " + message); }
        var state = await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:get-state'})");
        Check(state.GetProperty("map").ValueKind == JsonValueKind.Null, "module background starts and returns initial state");
        await (Task)typeof(MainWindow).GetMethod("OpenExtensionActionAsync", BindingFlags.Instance | BindingFlags.NonPublic)!.Invoke(_window, [entry])!;
        var windows = (System.Collections.IEnumerable)typeof(BrowserPopupService).GetField("OpenWindows", BindingFlags.Static | BindingFlags.NonPublic)!.GetValue(null)!;
        List<Window> Popups() => windows.Cast<Window>().ToList();
        CoreWebView2 Core(Window window) => (CoreWebView2)window.GetType().GetProperty("WebView")!.GetValue(window)!;
        bool IsMap(Window window) => Core(window)?.Source?.EndsWith("window/index.html") == true;
        var interceptorTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(5) };
        interceptorTimer.Tick += (_, _) => { foreach (var w in Popups()) if (Core(w) is { } target) Intercept(target); };
        interceptorTimer.Start();
        _window.Closed += (_, _) => interceptorTimer.Stop();
        await Until(() => Task.FromResult(Popups().Any(w => Core(w).Source.EndsWith("popup/popup.html"))));
        var popup = Popups().Single(w => Core(w).Source.EndsWith("popup/popup.html"));
        await Until(() => Task.FromResult((bool)popup.GetType().GetField("_popupShown", BindingFlags.NonPublic | BindingFlags.Instance)!.GetValue(popup)!));
        Check(true, "real toolbar menu becomes visible");
        await Core(popup).ExecuteScriptAsync("document.getElementById('btn-open').click()");
        await Until(() => Task.FromResult(Popups().Any(IsMap)));
        var map = Popups().Single(IsMap);
        await Until(async () => await Core(map).ExecuteScriptAsync("!!document.querySelector('canvas')") == "true");
        Check(!Popups().Contains(popup), "menu closes while background creates the actual map window");
        var managed = await Extension("chrome.windows.getAll({populate:true})");
        Console.WriteLine("managed windows: " + managed.GetRawText());
        var mapId = managed.EnumerateArray().Single(w => w.GetProperty("tabs")[0].TryGetProperty("url", out var url) && url.GetString()!.EndsWith("window/index.html")).GetProperty("id").GetInt32();
        Check((await Extension($"chrome.windows.get({mapId},{{populate:true}})")).GetProperty("tabs")[0].GetProperty("windowId").GetInt32() == mapId, "window results contain interoperable native tab identities");
        await Core(map).ExecuteScriptAsync("chrome.windows.getCurrent({populate:true}).then(w=>globalThis.windowCurrentProbe=w.id)");
        await Until(async () => await Core(map).ExecuteScriptAsync("globalThis.windowCurrentProbe") == mapId.ToString());
        Check(true, "getCurrent from an extension page returns that page's host window");
        var lastFocused = await Extension("chrome.windows.getLastFocused({populate:true})");
        Check(managed.EnumerateArray().Any(w => w.GetProperty("id").GetInt32() == lastFocused.GetProperty("id").GetInt32()), "getLastFocused returns a visible host identity, excluding controller windows");
        await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:open-window'})");
        await Task.Delay(600);
        Check(Popups().Count(IsMap) == 1, "reopening focuses the existing map instead of duplicating it");
        await Extension($"chrome.windows.update({mapId},{{width:910,height:690,left:60,top:60}})");
        await Until(async () => (await Extension("chrome.storage.local.get('gbfHelperWindowSize')")).TryGetProperty("gbfHelperWindowSize", out var size) && size.GetProperty("width").GetInt32() == 910);
        Check(true, "real native bounds changes reach background and persist window size");
        await Extension($"new Promise(resolve=>chrome.windows.get({mapId},{{populate:true}},resolve))");
        Check((await Extension("new Promise(resolve=>chrome.windows.get(2147483647,()=>resolve(chrome.runtime.lastError?.message)))")).GetString()!.Contains("No window"), "callback errors expose runtime.lastError");
        Check(await Core(map).ExecuteScriptAsync("typeof chrome.windows.getCurrent==='function'") == "true", "window API is injected into the extension page");
        await Core(map).ExecuteScriptAsync("chrome.runtime.onMessage.addListener(m=>{if(m.channel==='gbf-helper:window-data')globalThis.receivedGameData=m;});");
        pane.Navigate("https://game.granbluefantasy.jp/");
        await Until(() => Task.FromResult(core.Source == "https://game.granbluefantasy.jp/"));
        await Task.Delay(500);
        await core.ExecuteScriptAsync("fetch('/rest/arcarum3/dungeon/party_status?fixture-data').then(r=>r.json()).then(r=>globalThis.fixtureFetch=r)");
        await Until(async () => (await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:get-state'})")).GetProperty("partyStatus").ValueKind == JsonValueKind.Array);
        state = await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:get-state'})");
        Check(state.GetProperty("partyStatus")[0].GetProperty("hp").GetInt32() == 17, "MAIN fetch hook reaches isolated relay and background");
        await Until(async () => await Core(map).ExecuteScriptAsync("document.querySelector('.party-hpval')?.textContent==='17'") == "true");
        Check(true, "background broadcast renders real party status in map UI");
        await Until(async () => (await Extension("chrome.storage.session.get('gbfHelperSessionState')")).TryGetProperty("gbfHelperSessionState", out var snapshot) && snapshot.GetProperty("partyStatus").ValueKind == JsonValueKind.Array);
        Check(true, "game state persists to session storage");
        await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:fetch-book-icons',iconTypes:[999999]})");
        await Until(async () => (await Extension("chrome.storage.local.get('gbf-helper-book-icons')")).TryGetProperty("gbf-helper-book-icons", out var icons) && icons.TryGetProperty("999999", out _));
        Check(true, "background fetches mocked CDN image, encodes data URL and persists icon cache");
        await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:game-data',type:'partyStatus',data:[]})");
        await core.ExecuteScriptAsync("const x=new XMLHttpRequest();x.open('GET','/rest/arcarum3/dungeon/party_status?fixture-data');x.send();");
        await Until(async () => (await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:get-state'})")).GetProperty("partyStatus").GetArrayLength() == 1);
        Check(true, "MAIN XHR hook also preserves native response and relays state");
        Check((await Extension("chrome.system.display.getInfo()")).GetArrayLength() > 0, "native display work area query succeeds");
        await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:open-guidebook-tab'})");
        await Until(() => Task.FromResult(Popups().Any(w => Core(w)?.Source?.Contains("#arcarum3/book") == true)));
        var guidebook = Popups().Single(w => Core(w)?.Source?.Contains("#arcarum3/book") == true);
        await Until(async () => await Core(guidebook).ExecuteScriptAsync("document.body?.textContent.includes('Isolated game fixture')") == "true");
        await Core(guidebook).ExecuteScriptAsync("fetch('/rest/arcarum3/dungeon/spacebook_status_list?fixture-data')");
        await Until(() => Task.FromResult(!Popups().Contains(guidebook)));
        Check(true, "guidebook creates a real game tab, receives mocked response and automatically closes it");
        await Extension($"chrome.windows.remove({mapId})");
        Check(!Popups().Contains(map), "remove closes the actual window and delivers lifecycle events");
        await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:open-window'})");
        await Until(() => Task.FromResult(Popups().Any(IsMap)));
        Check(true, "map reopens after onRemoved clears the old identity");
        Check(exceptions.Count == 0, "no background registration or execution errors");
        BrowserPopupService.CloseExtensionWindows(entry.ExtensionId);
        var stableId = entry.ExtensionId;
        await AppServices.Extensions.ReloadAsync(core.Profile, entry);
        await Extension("chrome.runtime.sendMessage({channel:'gbf-helper:get-state'})");
        Check(entry.ExtensionId == stableId && (await Extension("chrome.storage.local.get('gbfHelperWindowSize')")).GetProperty("gbfHelperWindowSize").GetProperty("width").GetInt32() == 910, "reload preserves extension identity, stored window size and module startup");
        await RunStandardWindowProbeAsync(core);
        interceptorTimer.Stop();
        Console.WriteLine("Artifacts: " + AppServices.ConfigurationDirectory);
    }

    private async Task RunStandardWindowProbeAsync(CoreWebView2 core)
    {
        var execute = typeof(MainWindow).GetMethod("ExecuteExtensionAsync", BindingFlags.Instance | BindingFlags.NonPublic)!;
        var controllers = Field<System.Collections.IDictionary>(_window!, "_extensionControllers");
        for (var variant = 0; variant < 2; variant++)
        {
            var folder = Path.Combine(AppServices.ConfigurationDirectory, "standard-windows-" + variant);
            Directory.CreateDirectory(Path.Combine(folder, "nested"));
            File.WriteAllText(Path.Combine(folder, "manifest.json"), variant == 0 ? """
                {"manifest_version":3,"name":"Independent window fixture A","version":"1.0","permissions":["storage"],"background":{"service_worker":"worker.js","type":"module"},"action":{"default_popup":"page.html"}}
                """ : """
                {"manifest_version":3,"name":"Independent window fixture B","version":"1.0","permissions":["storage"],"background":{"service_worker":"nested/worker.js"},"action":{"default_popup":"page.html"}}
                """);
            File.WriteAllText(Path.Combine(folder, "page.html"), "<!doctype html><html><head></head><body>Independent window</body></html>");
            File.WriteAllText(Path.Combine(folder, variant == 0 ? "worker.js" : "nested/worker.js"), """
                const events=[];
                for(const name of ['onCreated','onRemoved','onBoundsChanged','onFocusChanged'])chrome.windows[name].addListener(value=>events.push({name,value}));
                chrome.runtime.onMessage.addListener((m,s,reply)=>{
                  if(!m.windowProbe)return;
                  if(m.windowProbe==='events'){reply(events);return;}
                  chrome.windows[m.windowProbe](...(m.args||[])).then(value=>reply({value}),error=>reply({error:error.message}));return true;
                });
                """);
            var entry = await AppServices.Extensions.AddAsync(core.Profile, folder);
            await Until(() => Task.FromResult(controllers.Contains(entry.Id)));
            Task<JsonElement> Extension(string expression) => (Task<JsonElement>)execute.Invoke(_window, [entry, expression])!;
            void Check(bool value, string message) { if (!value) throw new Exception(message); }
            var created = await Extension("chrome.runtime.sendMessage({windowProbe:'create',args:[{url:'page.html',type:'popup',width:620,height:460,left:80,top:80}]})");
            if (created.TryGetProperty("error", out var error)) throw new Exception(error.GetString());
            var id = created.GetProperty("value").GetProperty("id").GetInt32();
            var tabId = created.GetProperty("value").GetProperty("tabs")[0].GetProperty("id").GetInt32();
            var updated = await Extension($"chrome.runtime.sendMessage({{windowProbe:'update',args:[{id},{{width:640,height:480}}]}})");
            Check(updated.GetProperty("value").GetProperty("width").GetInt32() == 640, "Standard window bounds not applied");
            var all = await Extension("chrome.windows.getAll({populate:true,windowTypes:['popup']})");
            Check(all.EnumerateArray().All(w => w.GetProperty("type").GetString() == "popup") && all.EnumerateArray().Any(w => w.GetProperty("id").GetInt32() == id), "Window type filter failed");
            Check((await Extension($"chrome.tabs.get({tabId})")).GetProperty("windowId").GetInt32() == id, "Standard window tab is not native");
            Check((await Extension($"new Promise(resolve=>chrome.windows.get({id},resolve))")).GetProperty("id").GetInt32() == id, "Window callback failed");
            Check((await Extension($"chrome.windows.update({id},{{state:'minimized'}})")).GetProperty("state").GetString() == "minimized", "Minimize state failed");
            Check((await Extension($"chrome.windows.update({id},{{state:'normal'}})")).GetProperty("state").GetString() == "normal", "Restore state failed");
            Check((await Extension("chrome.windows.get(2147483647).then(()=>false,()=>true)")).GetBoolean(), "Promise error did not reject");
            Check((await Extension("chrome.windows.create({url:['about:blank','about:blank']}).then(()=>false,e=>e.message.includes('one tab'))")).GetBoolean(), "Unsupported multiple tabs were silently accepted");
            await Extension($"chrome.runtime.sendMessage({{windowProbe:'remove',args:[{id}]}})");
            await Task.Delay(300);
            var events = await Extension("chrome.runtime.sendMessage({windowProbe:'events'})");
            foreach (var name in new[] { "onCreated", "onBoundsChanged", "onRemoved" })
                Check(events.EnumerateArray().Any(e => e.GetProperty("name").GetString() == name), "Window event missing: " + name);
            var blank = await Extension("chrome.windows.create({url:'about:blank',focused:false})");
            var blankId = blank.GetProperty("id").GetInt32();
            await AppServices.Extensions.SetEnabledAsync(core.Profile, entry, false);
            var hosts = (System.Collections.IDictionary)typeof(BrowserPopupService).GetField("ExtensionWindows", BindingFlags.Static | BindingFlags.NonPublic)!.GetValue(null)!;
            Check(!hosts.Contains(blankId), "Disabling extension left its non-extension window open");
            await AppServices.Extensions.RemoveAsync(core.Profile, entry);
            Console.WriteLine("PASS: standard windows API under independent identity " + variant + "; background, native tabs, callbacks, Promise errors, type filtering, bounds/lifecycle events and disabled HTTP/blank-window cleanup");
        }
    }
}
