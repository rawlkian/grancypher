using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using GranblueBrowser.Services;

internal sealed partial class ProbeForm
{
    private async Task RunSidePanelsAsync(string? realDirectory)
    {
        var source = Path.Combine(_root, "side-panel-source");
        Directory.CreateDirectory(source);
        File.WriteAllText(Path.Combine(source, "manifest.json"), """
            {"manifest_version":3,"name":"Independent panel fixture","version":"1.0",
             "permissions":["storage","sidePanel","tabs"],"action":{},
             "side_panel":{"default_path":"panel.html"},"background":{"service_worker":"worker.js"}}
            """);
        foreach (var page in new[] { "panel.html", "tab.html", "changed.html" })
            File.WriteAllText(Path.Combine(source, page), "<!doctype html><html><head></head><body>Panel fixture</body></html>");
        File.WriteAllText(Path.Combine(source, "worker.js"), "chrome.action.onClicked.addListener(tab=>chrome.storage.local.set({clicked:tab.id}));");
        var entry = new BrowserExtensionEntry { FolderPath = source };
        var folder = ExtensionManifestPolicy.Prepare(entry, _root);
        entry.LoadedFolderPath = folder;
        var native = await _view.CoreWebView2.Profile.AddBrowserExtensionAsync(folder);
        async Task LoadController(string id)
        {
            for (var attempt = 0; ; attempt++)
            {
                try { await NavigateAsync($"chrome-extension://{id}/grancypher-compat/controller.html"); return; }
                catch when (attempt < 2) { await Task.Delay(250); }
            }
        }
        async Task<string> Resolve(string options = "{}", bool click = true) =>
            (await EvaluateAsync($"__grancypherResolveSidePanel({options},{(click ? "true" : "false")})")).GetValue<string>();
        await LoadController(native.Id);
        void ReplyAudio(object? sender, Microsoft.Web.WebView2.Core.CoreWebView2WebMessageReceivedEventArgs args)
        {
            var message = JsonNode.Parse(args.WebMessageAsJson);
            if (message?["type"]?.GetValue<string>() == "grancypher:tab-audio")
                _view.CoreWebView2.PostWebMessageAsJson(new JsonObject { ["type"] = "grancypher:tab-audio",
                    ["requestId"] = message["requestId"]!.DeepClone(), ["value"] = new JsonObject() }.ToJsonString());
        }
        _view.CoreWebView2.WebMessageReceived += ReplyAudio;
        Assert(await Resolve() == "", "Default behavior must leave action callbacks in control");
        Assert(await Resolve(click: false) == "panel.html", "Explicit open must not depend on action behavior");
        await EvaluateAsync("chrome.sidePanel.setPanelBehavior({openPanelOnActionClick:true})");
        Assert(await Resolve() == "panel.html", "Native action behavior must resolve manifest default path");
        await EvaluateAsync("chrome.sidePanel.setOptions({path:'changed.html',enabled:true})");
        Assert(await Resolve() == "changed.html", "Global dynamic path ignored");
        var tabs = (await EvaluateAsync("chrome.tabs.query({})")).AsArray();
        var tabId = tabs.First(x => x?["id"] is not null)!["id"]!.GetValue<int>();
        var options = new JsonObject { ["tabId"] = tabId }.ToJsonString();
        await EvaluateAsync($"chrome.sidePanel.setOptions({{tabId:{tabId},path:'tab.html',enabled:true}})");
        Assert(await Resolve(options) == "tab.html", "Tab-specific path ignored");
        await EvaluateAsync($"chrome.sidePanel.setOptions({{tabId:{tabId},enabled:false}})");
        Assert(await Resolve(options) == "", "Disabled tab panel must not open");
        Assert(await Resolve() == "changed.html", "Tab-specific state changed global panel");
        await EvaluateAsync("chrome.sidePanel.setPanelBehavior({openPanelOnActionClick:false})");
        Assert(await Resolve() == "", "Behavior false ignored");
        await EvaluateAsync("chrome.sidePanel.setPanelBehavior({openPanelOnActionClick:true})");
        await native.EnableAsync(false);
        ExtensionManifestPolicy.Prepare(entry, _root, restore: true);
        await native.EnableAsync(true);
        await LoadController(native.Id);
        Assert((await EvaluateAsync("chrome.sidePanel.getPanelBehavior()"))["openPanelOnActionClick"]!.GetValue<bool>(),
            "Persisted action behavior lost on extension restore");
        Assert(await Resolve() == "panel.html", "Native options must return to manifest defaults after unloading");
        JsonObject? request = null;
        void Receive(object? sender, Microsoft.Web.WebView2.Core.CoreWebView2WebMessageReceivedEventArgs args)
        {
            var message = JsonNode.Parse(args.WebMessageAsJson)?.AsObject();
            if (message?["command"]?.GetValue<string>() == "sidePanel") request = message;
        }
        _view.CoreWebView2.WebMessageReceived += Receive;
        try
        {
            await NavigateAsync($"chrome-extension://{native.Id}/panel.html");
            var ready = new TaskCompletionSource<bool>();
            void Loaded(object? s, Microsoft.Web.WebView2.Core.CoreWebView2NavigationCompletedEventArgs a) => ready.TrySetResult(a.IsSuccess);
            _manager.CoreWebView2.NavigationCompleted += Loaded;
            _manager.CoreWebView2.WebMessageReceived += Receive;
            try
            {
                _manager.CoreWebView2.Navigate($"chrome-extension://{native.Id}/grancypher-compat/controller.html");
                Assert(await ready.Task.WaitAsync(TimeSpan.FromSeconds(10)), "Panel controller failed");
                await EvaluateAsync($"chrome.sidePanel.open({options})");
                for (var attempt = 0; request is null && attempt < 40; attempt++) await Task.Delay(25);
                Assert(request?["options"]?["tabId"]?.GetValue<int>() == tabId, "Explicit open lost tab context");
            }
            finally { _manager.CoreWebView2.NavigationCompleted -= Loaded; _manager.CoreWebView2.WebMessageReceived -= Receive; }
        }
        finally { _view.CoreWebView2.WebMessageReceived -= Receive; }
        await native.RemoveAsync();
        _view.CoreWebView2.WebMessageReceived -= ReplyAudio;
        Console.WriteLine("PASS: side panel default/true/false behavior, dynamic and tab paths, disabled panels, persisted behavior, native options reset, explicit open context");

        if (realDirectory is null) return;
        var original = File.ReadAllText(Path.Combine(realDirectory, "manifest.json"));
        var real = new BrowserExtensionEntry { FolderPath = realDirectory };
        var realFolder = ExtensionManifestPolicy.Prepare(real, _root);
        var installed = await _view.CoreWebView2.Profile.AddBrowserExtensionAsync(realFolder);
        await LoadController(installed.Id);
        var expected = JsonNode.Parse(original)?["side_panel"]?["default_path"]?.GetValue<string>();
        string resolved = "";
        for (var attempt = 0; attempt < 40; attempt++)
        {
            resolved = await Resolve();
            if (resolved == expected) break;
            await Task.Delay(50);
        }
        Assert(!string.IsNullOrEmpty(expected) && resolved == expected, "Real extension action did not resolve panel");
        Assert(File.ReadAllText(Path.Combine(realDirectory, "manifest.json")) == original, "Real source manifest changed");
        await NavigateAsync($"chrome-extension://{installed.Id}/{resolved}");
        Assert((await EvaluateAsync("document.body.innerText.length")).GetValue<int>() > 0, "Real panel failed to render content");
        await installed.RemoveAsync();
        Console.WriteLine($"PASS: immutable real extension, installed action behavior, {resolved} loaded with content");
    }
}
