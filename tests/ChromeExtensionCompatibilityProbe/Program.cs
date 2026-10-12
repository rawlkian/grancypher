using System.Net;
using System.Net.Sockets;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;
using Microsoft.Web.WebView2.WinForms;

internal static class Program
{
    [STAThread]
    private static void Main(string[] args)
    {
        ApplicationConfiguration.Initialize();
        using var form = new ProbeForm(args.FirstOrDefault() == "--side-panel" ? null : args.FirstOrDefault(), args.FirstOrDefault() == "--side-panel" ? args.ElementAtOrDefault(1) : null);
        Application.Run(form);
        if (form.Error is { } error) { Console.Error.WriteLine(error); Environment.ExitCode = 1; }
    }
}

internal sealed partial class ProbeForm : Form
{
    private readonly WebView2 _view = new() { Dock = DockStyle.Fill };
    private readonly WebView2 _manager = new() { Width = 1, Height = 1 };
    private readonly string _root = Path.Combine(Path.GetTempPath(), "Grancypher-Extension-" + Guid.NewGuid().ToString("N"));
    public Exception? Error { get; private set; }

    public ProbeForm(string? realExtensionDirectory, string? sidePanelDirectory = null)
    {
        Width = 500; Height = 400; ShowInTaskbar = false; WindowState = FormWindowState.Minimized;
        Controls.Add(_view);
        Controls.Add(_manager);
        Shown += async (_, _) => { try { await RunAsync(); await RunServiceLifecycleAsync(); await RunModuleWorkersAsync(); await RunSidePanelsAsync(sidePanelDirectory); if (realExtensionDirectory is not null) { if (File.Exists(Path.Combine(realExtensionDirectory, "contentRedesign.js"))) await RunCrxMouseAsync(realExtensionDirectory); else if (File.ReadAllText(Path.Combine(realExtensionDirectory, "manifest.json")).Contains("Shortkeys")) await RunShortkeysAsync(realExtensionDirectory); else await RunTampermonkeyAsync(realExtensionDirectory); } } catch (Exception ex) { Error = ex; } finally { Close(); } };
    }

    private async Task NavigateAsync(string url)
    {
        var loaded = new TaskCompletionSource<bool>();
        void Handler(object? sender, CoreWebView2NavigationCompletedEventArgs args) => loaded.TrySetResult(args.IsSuccess);
        _view.CoreWebView2.NavigationCompleted += Handler;
        _view.CoreWebView2.Navigate(url);
        try { Assert(await loaded.Task.WaitAsync(TimeSpan.FromSeconds(15)), "Navigation failed: " + url); }
        finally { _view.CoreWebView2.NavigationCompleted -= Handler; }
    }

    private async Task<JsonNode> EvaluateAsync(string script)
        => await EvaluateOnCoreAsync(_view.CoreWebView2, script);

    private async Task<JsonNode> EvaluateOnCoreAsync(CoreWebView2 core, string script)
    {
        var id = "p" + Guid.NewGuid().ToString("N");
        await core.ExecuteScriptAsync($$$"""
            (async()=>{try{globalThis['{{{id}}}']=JSON.stringify({ok:true,value:await ({{{script}}})});}
            catch(e){globalThis['{{{id}}}']=JSON.stringify({ok:false,error:String(e)});}})();
            """);
        for (var i = 0; i < 100; i++)
        {
            var result = await core.ExecuteScriptAsync($"globalThis['{id}'] ?? null");
            if (result != "null")
            {
                var value = JsonNode.Parse(JsonSerializer.Deserialize<string>(result)!)!;
                if (value["ok"]!.GetValue<bool>()) return value["value"] ?? JsonValue.Create(true)!;
                throw new Exception(value["error"]!.GetValue<string>());
            }
            await Task.Delay(50);
        }
        throw new TimeoutException("Script evaluation did not finish");
    }

    private async Task RunAsync()
    {
        var source = Path.Combine(_root, "source");
        Directory.CreateDirectory(source);
        Directory.CreateDirectory(Path.Combine(source, "worker"));
        var manifest = """
            {"manifest_version":3,"name":"Grancypher compatibility probe","version":"1.0.0",
             "action":{"default_popup":"popup.html"},"background":{"service_worker":"worker/background.js"},
             "permissions":["storage","scripting","userScripts","cookies","bookmarks"],
             "optional_permissions":["downloads"],"host_permissions":["<all_urls>"],
             "optional_host_permissions":["https://*/*"],
             "content_scripts":[{"matches":["https://*.example.com/path/*"],"js":["static.js"]},
               {"matches":["https://example.com/*"],"js":["static.js"]}]}
            """;
        File.WriteAllText(Path.Combine(source, "manifest.json"), manifest);
        File.WriteAllText(Path.Combine(source, "popup.html"), "<html><head></head><body>Probe</body></html>");
        File.WriteAllText(Path.Combine(source, "static.js"), "document.documentElement.dataset.staticProbe='yes';");
        File.WriteAllBytes(Path.Combine(source, "icon.png"), Convert.FromBase64String("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAQAAAC1HAwCAAAAC0lEQVR42mP8/x8AAwMCAO+a3ioAAAAASUVORK5CYII="));
        File.WriteAllText(Path.Combine(source, "worker", "dependency.js"), "globalThis.__dependencyLoaded=true;");
        File.WriteAllText(Path.Combine(source, "worker", "background.js"), """
            importScripts('dependency.js');
            if(chrome.runtime.onUserScriptMessage) chrome.runtime.onUserScriptMessage.addListener((message,sender,reply)=>{
              reply({echo:message,worldId:sender.userScriptWorldId,dependency:!!globalThis.__dependencyLoaded});
            });
            chrome.action.onClicked.addListener(tab=>chrome.storage.local.set({actionTab:tab.id, actionUrl:tab.url}));
            chrome.runtime.onUserScriptConnect.addListener(port=>port.onMessage.addListener(message=>port.postMessage({echoPort:message})));
            chrome.runtime.onMessage.addListener((message,sender,reply)=>{if(message.visualPath){chrome.action.setIcon({path:{16:'icon.png',32:'icon.png'}});reply({ok:true});}});
            """);
        var entry = new BrowserExtensionEntry { FolderPath = source, AllowUserScripts = true,
            Permissions = ["storage", "scripting", "userScripts", "cookies", "bookmarks"], SiteAccess = ExtensionSiteAccess.SelectedSites,
            RequestedSites = ["<all_urls>"],
            AllowedSites = ["https://example.com/*", "https://sub.example.com/*"], GrantedOptionalPermissions = ["downloads"] };
        var policy = ExtensionManifestPolicy.Apply(JsonNode.Parse(manifest)!.AsObject(), entry);
        Assert(!policy["host_permissions"]!.ToJsonString().Contains("all_urls"), "Scope must narrow all_urls");
        Assert(policy["content_scripts"]![0]!["matches"]!.ToJsonString().Contains("sub.example.com/path/*"), "Keep static script path scope");
        Assert(policy["permissions"]!.ToJsonString().Contains("downloads"), "Optional permission must be granted");
        Assert(!ExtensionManifestPolicy.Apply(JsonNode.Parse(manifest)!.AsObject(), new BrowserExtensionEntry { SiteAccess = ExtensionSiteAccess.NoSites })
            ["content_scripts"]!.AsArray().Any(), "No-sites must remove static scripts");
        try { ExtensionManifestPolicy.NormalizeSite("https://example.com:8123/"); throw new Exception("Port validation failed"); }
        catch (ArgumentException) { }
        using var bridge = new ExtensionUserScriptsBridge();
        var folder = ExtensionManifestPolicy.Prepare(entry, _root, bridge);
        entry.LoadedFolderPath = folder;
        var stableId = entry.ExtensionId;
        Assert(File.ReadAllText(Path.Combine(source, "manifest.json")) == manifest, "Original manifest changed");
        var environment = await CoreWebView2Environment.CreateAsync(null, Path.Combine(_root, "profile"),
            new CoreWebView2EnvironmentOptions { AreBrowserExtensionsEnabled = true, AdditionalBrowserArguments = "--allowlisted-extension-id=" + ExtensionCaptureBroker.ExtensionId });
        await _view.EnsureCoreWebView2Async(environment);
        await _manager.EnsureCoreWebView2Async(environment);
        var core = _view.CoreWebView2;
        await core.CallDevToolsProtocolMethodAsync("Runtime.enable", "{}");
        core.GetDevToolsProtocolEventReceiver("Runtime.exceptionThrown").DevToolsProtocolEventReceived += (_, args) => Console.Error.WriteLine(args.ParameterObjectAsJson);
        var extension = await core.Profile.AddBrowserExtensionAsync(folder);
        Assert(extension.Id == stableId, "Manifest identity not stable");
        entry.ExtensionId = extension.Id;
        entry.IsLoaded = true;
        await bridge.Runtime.RegisterViewAsync(core);
        await bridge.Runtime.ConfigureAsync(entry, folder);
        var managerReady = new TaskCompletionSource<bool>();
        _manager.CoreWebView2.NavigationCompleted += (_, args) => managerReady.TrySetResult(args.IsSuccess);
        _manager.CoreWebView2.Navigate($"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html");
        Assert(await managerReady.Task.WaitAsync(TimeSpan.FromSeconds(15)), "Manager page failed");
        _manager.CoreWebView2.WebMessageReceived += async (_, args) =>
        {
            using var document = JsonDocument.Parse(args.WebMessageAsJson);
            var message = document.RootElement;
            if (message.GetProperty("type").GetString() == "grancypher:tab-audio")
                _manager.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(new { type = "grancypher:tab-audio", requestId = message.GetProperty("requestId").GetString(), value = new Dictionary<string, object>() }));
            if (message.GetProperty("type").GetString() == "grancypher:bookmarks" && message.GetProperty("token").GetString() == entry.ActionToken)
                _manager.CoreWebView2.PostWebMessageAsJson(ExtensionBookmarks.Reply(entry, ProbeBookmarks, message).ToJsonString());
            if (message.GetProperty("type").GetString() == "grancypher:userscript-port")
                await bridge.Runtime.DeliverPortAsync(message.GetProperty("portId").GetString()!, message.GetProperty("message"), message.GetProperty("closed").GetBoolean());
        };
        bridge.Runtime.NativeMessage = async (extensionEntry, request) =>
        {
            var result = await EvaluateOnCoreAsync(_manager.CoreWebView2,
                ExtensionUserScriptRuntime.BuildNativeMessageExpression(request, extensionEntry.ActionToken));
            using var document = JsonDocument.Parse(result.ToJsonString());
            return document.RootElement.Clone();
        };
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await RunBookmarksProbeAsync(entry);
        Assert((await EvaluateAsync("typeof chrome.userScripts")).GetValue<string>() == "object", "Compatibility API missing");
        await RunActionVisualProbeAsync(entry);
        await EvaluateAsync("chrome.runtime.sendMessage({type:'grancypher:extension-action',token:" + JsonSerializer.Serialize(entry.ActionToken) + ",command:'click',tab:{id:37,url:'https://example.com/'}})");
        Assert((await EvaluateAsync("chrome.storage.local.get('actionTab')"))["actionTab"]!.GetValue<int>() == 37, "Toolbar action click did not reach extension listener");
        await EvaluateAsync("chrome.userScripts.unregister()");
        await EvaluateAsync("chrome.userScripts.configureWorld({messaging:true,worldId:'probe',csp:\"script-src 'self' 'unsafe-eval';\"})");
        await EvaluateAsync("""
            chrome.userScripts.register([{id:'probe',worldId:'probe',matches:['https://example.com/*'],runAt:'document_end',
              js:[{code:"chrome.runtime.onMessage.addListener((message,sender,reply)=>reply({fromExtension:message}));document.documentElement.dataset.evalResult=String(eval('6*7'));document.documentElement.dataset.started='yes';chrome.runtime.sendMessage('hello',r=>{document.documentElement.dataset.compatibility=JSON.stringify({...(r||{}),error:globalThis.chrome.runtime.lastError?.message});});"}]}])
            """);
        Assert((await EvaluateAsync("chrome.userScripts.getScripts()")).AsArray().Count == 1, "Registration missing");
        var restarted = new ExtensionUserScriptRuntime();
        await restarted.ConfigureAsync(entry, folder);
        using (var query = JsonDocument.Parse("{\"operation\":\"getScripts\"}"))
            Assert((await restarted.ExecuteAsync(entry, query.RootElement))!.AsArray().Count == 1, "Script registrations did not survive runtime restart");
        // Avoid internet dependence: fulfill test origins directly inside WebView2.
        core.AddWebResourceRequestedFilter("https://*.example.com/*", CoreWebView2WebResourceContext.All);
        core.AddWebResourceRequestedFilter("https://example.com/*", CoreWebView2WebResourceContext.All);
        core.AddWebResourceRequestedFilter("https://blocked.test/*", CoreWebView2WebResourceContext.All);
        core.WebResourceRequested += (_, args) => args.Response = environment.CreateWebResourceResponse(
            new MemoryStream(Encoding.UTF8.GetBytes("<!doctype html><html><head></head><body>fixture</body></html>")), 200, "OK", "Content-Type: text/html");
        await NavigateAsync("https://example.com/");
        JsonNode? echo = null;
        for (var i = 0; i < 60; i++)
        {
            var value = await core.ExecuteScriptAsync("document.documentElement.dataset.compatibility ?? null");
            if (value != "null") { echo = JsonNode.Parse(JsonSerializer.Deserialize<string>(value)!); break; }
            await Task.Delay(100);
        }
        Assert(echo?["echo"]?.GetValue<string>() == "hello", "User script to background messaging failed: " + echo);
        Assert(echo?["dependency"]?.GetValue<bool>() == true, "Background relative imports broke");
        Assert(echo?["worldId"]?.GetValue<string>() == "probe", "User script world identity missing");
        Assert(JsonSerializer.Deserialize<string>(await core.ExecuteScriptAsync("document.documentElement.dataset.evalResult")) == "42", "Configured eval CSP did not work");
        var immediate = await EvaluateOnCoreAsync(_manager.CoreWebView2, """
            (async()=>{const tabs=await chrome.tabs.query({});const tab=tabs.find(t=>t.url==='https://example.com/');
              if(!tab)throw Error('Native tab not found');return chrome.userScripts.execute({target:{tabId:tab.id},worldId:'probe',js:[{code:'6*7'}]});})()
            """);
        Assert(immediate[0]!["result"]!.GetValue<int>() == 42, "Immediate user script execution failed");
        var reverse = await EvaluateOnCoreAsync(_manager.CoreWebView2, """
            (async()=>{const tabs=await chrome.tabs.query({});const tab=tabs.find(t=>t.url==='https://example.com/');
              return chrome.tabs.sendMessage(tab.id, 'from-background');})()
            """);
        Assert(reverse["fromExtension"]!.GetValue<string>() == "from-background", "Extension to user script messaging failed");
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await EvaluateAsync("""
            chrome.userScripts.register([{id:'port',worldId:'probe',matches:['https://example.com/*'],runAt:'document_end',js:[{code:
              "const port=chrome.runtime.connect({name:'probe-port'});port.onMessage.addListener(value=>{document.documentElement.dataset.portResult=JSON.stringify(value);port.disconnect();});port.postMessage('connected');"}]}])
            """);
        await NavigateAsync("https://example.com/");
        for(var i=0;i<40;i++){
            if(JsonSerializer.Deserialize<string>(await core.ExecuteScriptAsync("document.documentElement.dataset.portResult ?? ''")) is { Length: > 0 })break;
            await Task.Delay(100);
        }
        Assert(JsonSerializer.Deserialize<string>(await core.ExecuteScriptAsync("document.documentElement.dataset.portResult ?? ''"))?.Contains("connected") == true, "User script port messaging failed");
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await EvaluateAsync("chrome.userScripts.unregister({ids:['port']})");
        await EvaluateAsync("""
            chrome.userScripts.register([{id:'world-a',worldId:'a',matches:['https://example.com/*'],runAt:'document_start',js:[{code:'globalThis.privateValue=42;'}]},
              {id:'world-b',worldId:'b',matches:['https://example.com/*'],runAt:'document_end',js:[{code:"document.documentElement.dataset.isolated=String(globalThis.privateValue===undefined);"}]}])
            """);
        await NavigateAsync("https://example.com/");
        Assert(JsonSerializer.Deserialize<string>(await core.ExecuteScriptAsync("document.documentElement.dataset.isolated ?? ''")) == "true", "User script worlds share globals");
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await EvaluateAsync("chrome.userScripts.unregister({ids:['world-a','world-b']})");
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await EvaluateAsync("""
            chrome.userScripts.update([{id:'probe',js:[{code:"document.documentElement.dataset.updated='yes';"}]}])
            """);
        await NavigateAsync("https://example.com/");
        Assert(JsonSerializer.Deserialize<string>(await core.ExecuteScriptAsync("document.documentElement.dataset.updated ?? ''")) == "yes", "Update did not execute");
        AppServices.Settings.Current.ChromeExtensionsEnabled = false;
        await bridge.Runtime.RebuildAsync();
        await NavigateAsync("https://example.com/off");
        Assert(JsonSerializer.Deserialize<string>(await core.ExecuteScriptAsync("document.documentElement.dataset.updated ?? ''")) == "", "Experimental master switch kept future script injections");
        AppServices.Settings.Current.ChromeExtensionsEnabled = true;
        await bridge.Runtime.RebuildAsync();
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await EvaluateAsync("chrome.userScripts.register([{id:'denied',matches:['https://blocked.test/*'],js:[{code:\"document.documentElement.dataset.outsideScope='yes';\"}]}])");
        await NavigateAsync("https://blocked.test/");
        Assert(JsonSerializer.Deserialize<string>(await core.ExecuteScriptAsync("document.documentElement.dataset.outsideScope ?? ''")) == "", "Native host permissions did not deny injection outside scope");
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        await EvaluateAsync("chrome.userScripts.unregister({ids:['denied']})");
        await EvaluateAsync("chrome.userScripts.unregister({ids:['probe']})");
        Assert((await EvaluateAsync("chrome.userScripts.getScripts()")).AsArray().Count == 0, "Unregister failed");
        await extension.EnableAsync(false);
        entry.AllowUserScripts = false;
        await bridge.Runtime.RebuildAsync();
        folder = ExtensionManifestPolicy.Prepare(entry, _root, bridge);
        var updated = await core.Profile.AddBrowserExtensionAsync(folder);
        Assert(updated.Id == stableId, "Reload changed extension identity");
        await updated.EnableAsync(true);
        await Task.Delay(500);
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/popup.html");
        Assert((await EvaluateAsync("typeof chrome.userScripts")).GetValue<string>() == "undefined", "Revoking permission kept the compatibility API");
        await updated.EnableAsync(false);
        Assert(!updated.IsEnabled, "Disable did not reach runtime");
        await updated.RemoveAsync();
        Assert(!(await core.Profile.GetBrowserExtensionsAsync()).Any(x => x.Id == stableId), "Remove did not reach runtime");
        Console.WriteLine("PASS: scope, optional grants, stable identity, original files, popup, action clicks, registration, update, isolated worlds, eval, messages, ports, immediate execution, relative imports, denial, revocation, disable, removal.");
        Console.WriteLine("Isolated artifacts: " + _root);
    }

    private static void Assert(bool condition, string message) { if (!condition) throw new Exception(message); }
}

namespace GranblueBrowser.Services
{
    internal static class AppServices
    {
        public static ProbeSettings Settings { get; } = new();
        public static string ConfigurationDirectory { get; set; } = string.Empty;
        public static void Log(string message) => Console.Error.WriteLine(message);
    }
    internal sealed class ProbeSettings
    {
        public AppSettings Current { get; } = new() { ChromeExtensionsEnabled = true };
        public Task SaveAsync() => Task.CompletedTask;
    }
    internal static class TarouCompatibilityService { public static void Prepare(BrowserExtensionEntry entry) { } }
    internal static class BrowserPopupService
    {
        public static HashSet<string> ClosedExtensionIds { get; } = [];
        public static void CloseExtensionWindows(string id) => ClosedExtensionIds.Add(id);
    }
}
