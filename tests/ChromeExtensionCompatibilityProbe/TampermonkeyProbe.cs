using System.Text.Json;
using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using GranblueBrowser.Services;

internal sealed partial class ProbeForm
{
    private async Task RunTampermonkeyAsync(string source)
    {
        using var manifest = JsonDocument.Parse(File.ReadAllText(Path.Combine(source, "manifest.json")));
        var entry = new BrowserExtensionEntry
        {
            FolderPath = Path.GetFullPath(source), Name = "Tampermonkey", AllowUserScripts = true,
            SiteAccess = ExtensionSiteAccess.SelectedSites, AllowedSites = ["https://example.com/*"], RequestedSites = ["<all_urls>"],
            Permissions = manifest.RootElement.GetProperty("permissions").EnumerateArray().Select(x => x.GetString()!).ToList()
        };
        var service = new ExtensionService();
        await service.RegisterViewAsync(_view.CoreWebView2);
        service.UserScriptMessageHandler = async (extensionEntry, request) =>
        {
            var result = await EvaluateOnCoreAsync(_manager.CoreWebView2, ExtensionUserScriptRuntime.BuildNativeMessageExpression(request, extensionEntry.ActionToken));
            using var document = JsonDocument.Parse(result.ToJsonString());
            return document.RootElement.Clone();
        };
        entry = await service.AddAsync(_view.CoreWebView2.Profile, source, entry);
        var ready = new TaskCompletionSource<bool>();
        void Completed(object? sender, Microsoft.Web.WebView2.Core.CoreWebView2NavigationCompletedEventArgs args) => ready.TrySetResult(args.IsSuccess);
        _manager.CoreWebView2.NavigationCompleted += Completed;
        try
        {
            _manager.CoreWebView2.Navigate($"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html");
            Assert(await ready.Task.WaitAsync(TimeSpan.FromSeconds(15)), "Tampermonkey controller did not load");
        }
        finally { _manager.CoreWebView2.NavigationCompleted -= Completed; }
        _manager.CoreWebView2.WebMessageReceived += async (_, args) =>
        {
            using var document = JsonDocument.Parse(args.WebMessageAsJson);
            var message = document.RootElement;
            if (message.GetProperty("type").GetString() == "grancypher:userscript-port")
                await service.DeliverUserScriptPortAsync(message.GetProperty("portId").GetString()!, message.GetProperty("message"), message.GetProperty("closed").GetBoolean());
        };
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/options.html");
        await Task.Delay(1500);
        var code = """
            // ==UserScript==
            // @name         Grancypher real Tampermonkey probe
            // @namespace    grancypher-test
            // @version      1
            // @match        https://example.com/*
            // @run-at       document-end
            // @grant        GM_setValue
            // @grant        GM_getValue
            // @grant        GM_registerMenuCommand
            // ==/UserScript==
            GM_setValue('grancypher', 42);
            GM_registerMenuCommand('Grancypher menu command probe', () => {
                document.documentElement.dataset.menuCommandClicked = 'yes';
            });
            document.documentElement.dataset.realTampermonkey=String(GM_getValue('grancypher', 0));
            """;
        var installed = await EvaluateAsync("chrome.runtime.sendMessage({method:'saveScript',origin:'options',uuid:'new-user-script',new_script:true,reload:false,code:" + JsonSerializer.Serialize(code) + "})");
        Console.WriteLine("Tampermonkey install: " + installed);
        for (var attempt = 0; attempt < 40; attempt++)
        {
            var scripts = await EvaluateAsync("chrome.userScripts.getScripts()");
            if (scripts.AsArray().Count > 0) break;
            await Task.Delay(100);
        }
        Console.WriteLine("Tampermonkey registrations: " + (await EvaluateAsync("chrome.userScripts.getScripts()")).AsArray().Count);
        await NavigateAsync("https://example.com/");
        for (var attempt = 0; attempt < 60; attempt++)
        {
            var value = JsonSerializer.Deserialize<string>(await _view.CoreWebView2.ExecuteScriptAsync("document.documentElement.dataset.realTampermonkey ?? ''"));
            if (value == "42")
            {
                JsonNode? menu = null;
                for (var menuAttempt = 0; menuAttempt < 30 && menu is null; menuAttempt++)
                {
                    var tree = await EvaluateOnCoreAsync(_manager.CoreWebView2, """
                        (async()=>{
                          const tab=(await chrome.tabs.query({})).find(t=>t.url==='https://example.com/');
                          await chrome.runtime.sendMessage({type:'grancypher:extension-action',token:__grancypherActionToken,command:'target',tab});
                          return chrome.runtime.sendMessage({method:'loadTree',origin:'action',referrer:'actions',layout:true,tabId:tab.id,url:tab.url});
                        })()
                        """);
                    menu = FindMenu(tree);
                    if (menu is null) await Task.Delay(100);
                }
                Assert(menu is not null, "GM_registerMenuCommand missing from the real Tampermonkey popup tree");
                await EvaluateOnCoreAsync(_manager.CoreWebView2, "chrome.runtime.sendMessage({method:'execMenuCmd',origin:'action',id:" + menu!["id"]!.ToJsonString() + ",event:{}})");
                for (var clickAttempt = 0; clickAttempt < 30; clickAttempt++)
                {
                    if (await _view.CoreWebView2.ExecuteScriptAsync("document.documentElement.dataset.menuCommandClicked === 'yes'") == "true") break;
                    await Task.Delay(100);
                }
                Assert(await _view.CoreWebView2.ExecuteScriptAsync("document.documentElement.dataset.menuCommandClicked === 'yes'") == "true", "Menu callback did not reach the script");
                Console.WriteLine("PASS: real Tampermonkey menu command appears and invokes its script callback.");
                var actionState = await EvaluateOnCoreAsync(_manager.CoreWebView2, """
                    (async()=>{const tab=(await chrome.tabs.query({})).find(t=>t.url==='https://example.com/');
                      const storage=chrome.storage.session||chrome.storage.local;
                      const icons=await storage.get(['__grancypherActionIcon:global','__grancypherActionIcon:'+tab.id]);
                      return {badge:await chrome.action.getBadgeText({tabId:tab.id}),icon:Object.keys(icons).length>0};})()
                    """);
                Assert(actionState["badge"]!.GetValue<string>() == "1" && actionState["icon"]!.GetValue<bool>(), "Real Tampermonkey active-script badge or dynamic icon missing");
                Console.WriteLine("PASS: real Tampermonkey reports dynamic icon and one active script badge.");
                await NavigateAsync("about:blank");
                _manager.CoreWebView2.Navigate("about:blank");
                await Task.Delay(200);
                var originalFolder = entry.LoadedFolderPath;
                service.UnregisterView(_view.CoreWebView2);
                service = new ExtensionService();
                service.UserScriptMessageHandler = async (extensionEntry, request) =>
                {
                    var result = await EvaluateOnCoreAsync(_manager.CoreWebView2, ExtensionUserScriptRuntime.BuildNativeMessageExpression(request, extensionEntry.ActionToken));
                    using var document = JsonDocument.Parse(result.ToJsonString());
                    return document.RootElement.Clone();
                };
                await service.RegisterViewAsync(_view.CoreWebView2);
                entry.IsLoaded = false;
                await service.LoadConfiguredAsync(_view.CoreWebView2);
                var controllerReady = new TaskCompletionSource<bool>();
                void Restored(object? sender, Microsoft.Web.WebView2.Core.CoreWebView2NavigationCompletedEventArgs args) => controllerReady.TrySetResult(args.IsSuccess);
                _manager.CoreWebView2.NavigationCompleted += Restored;
                try
                {
                    _manager.CoreWebView2.Navigate($"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html");
                    Assert(await controllerReady.Task.WaitAsync(TimeSpan.FromSeconds(10)), "Restored controller did not load");
                }
                finally { _manager.CoreWebView2.NavigationCompleted -= Restored; }
                await NavigateAsync("https://example.com/");
                for (var restoreAttempt = 0; restoreAttempt < 60; restoreAttempt++)
                {
                    if (await _view.CoreWebView2.ExecuteScriptAsync("document.documentElement.dataset.realTampermonkey === '42'") == "true") break;
                    await Task.Delay(100);
                }
                Assert(entry.LoadedFolderPath == originalFolder &&
                    await _view.CoreWebView2.ExecuteScriptAsync("document.documentElement.dataset.realTampermonkey === '42'") == "true",
                    "Fresh service failed to restore Tampermonkey script execution with a new bridge endpoint");
                Console.WriteLine("PASS: fresh host restores real Tampermonkey registrations and bridge endpoint.");
                await NavigateAsync("about:blank");
                await service.RemoveAsync(_view.CoreWebView2.Profile, entry);
                service.UnregisterView(_view.CoreWebView2);
                Console.WriteLine("PASS: real Tampermonkey installed a script, ran it on a permitted page, and used GM_setValue / GM_getValue.");
                return;
            }
            await Task.Delay(100);
        }
        throw new InvalidOperationException("Real Tampermonkey script did not execute; inspect isolated artifacts: " + _root);
    }

    private static JsonNode? FindMenu(JsonNode? node)
    {
        if (node is JsonObject obj)
        {
            if (obj["name"]?.GetValue<string>() == "Grancypher menu command probe" && obj["id"] is not null) return obj;
            foreach (var property in obj) { if (FindMenu(property.Value) is { } found) return found; }
        }
        if (node is JsonArray array)
            foreach (var item in array) { if (FindMenu(item) is { } found) return found; }
        return null;
    }
}
