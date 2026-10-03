using System.Text.Json;
using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;

internal sealed partial class ProbeForm
{
    private async Task RunActionVisualProbeAsync(BrowserExtensionEntry entry)
    {
        async Task<JsonNode> Read(string source)
        {
            var ready = new TaskCompletionSource<JsonNode>();
            void Handler(object? sender, CoreWebView2WebMessageReceivedEventArgs args)
            {
                var message = JsonNode.Parse(args.WebMessageAsJson)!;
                if (message["command"]?.GetValue<string>() == "state") ready.TrySetResult(message["state"]!.DeepClone());
            }
            _view.CoreWebView2.WebMessageReceived += Handler;
            try
            {
                await _view.CoreWebView2.ExecuteScriptAsync(ExtensionActionStateScript.Build(source, entry.ActionToken));
                return await ready.Task.WaitAsync(TimeSpan.FromSeconds(10));
            }
            finally { _view.CoreWebView2.WebMessageReceived -= Handler; }
        }
        await EvaluateAsync("(async()=>{const image=new ImageData(new Uint8ClampedArray([255,0,0,255]),1,1);await chrome.action.setIcon({imageData:image});await chrome.action.setBadgeText({text:'2'});await chrome.action.setBadgeBackgroundColor({color:'#ff0000'});await chrome.action.setTitle({title:'Two scripts active'});})()");
        await Task.Delay(100);
        var global = await Read("https://no-matching-tab.invalid/");
        Assert(global["iconUrl"]!.GetValue<string>().StartsWith("data:image/png;base64,"), "ImageData action icon was lost");
        Assert(global["text"]!.GetValue<string>() == "2" && global["title"]!.GetValue<string>() == "Two scripts active", "Global badge or title was lost");
        Assert(global["background"]![0]!.GetValue<int>() == 255 && global["background"]![3]!.GetValue<int>() == 255 &&
            global["foreground"]![3]!.GetValue<int>() == 255, "Badge colors were transparent or incorrect");
        var page = $"chrome-extension://{entry.ExtensionId}/popup.html";
        await EvaluateAsync("(async()=>{const tab=(await chrome.tabs.query({})).find(t=>t.url===" + JsonSerializer.Serialize(page) + ");await chrome.action.setBadgeText({tabId:tab.id,text:'3'});await chrome.action.setIcon({tabId:tab.id,imageData:new ImageData(new Uint8ClampedArray([0,255,0,255]),1,1)});})()");
        await Task.Delay(100);
        var scoped = await Read(page);
        Assert(scoped["text"]!.GetValue<string>() == "3", "Current tab badge was lost");
        Assert(scoped["iconUrl"]!.GetValue<string>() != global["iconUrl"]!.GetValue<string>(), "Current tab icon was lost");
        Assert((await Read("https://other-page.invalid/"))["text"]!.GetValue<string>() == "2", "Tab-specific badge leaked into another page");
        await EvaluateAsync("chrome.action.setBadgeText({text:''})");
        Assert((await Read("https://other-page.invalid/"))["text"]!.GetValue<string>() == "", "Cleared badge remained visible");
        await EvaluateAsync("chrome.runtime.sendMessage({visualPath:true})");
        await Task.Delay(100);
        var pathIcon = await Read("https://other-page.invalid/");
        Assert(pathIcon["iconUrl"]!.GetValue<string>().StartsWith("data:image/png;base64,"), "Worker path icon was lost");
        Assert(pathIcon["iconUrl"]!.GetValue<string>() != global["iconUrl"]!.GetValue<string>(), "Worker path icon did not update");
        await EvaluateAsync("(async()=>{const image=await chrome.storage.session.get('__grancypherActionIcon:global');const path=image['__grancypherActionIcon:global'].path;await chrome.action.setIcon({path:typeof path==='string'?chrome.runtime.getURL(path):Object.fromEntries(Object.entries(path).map(([size,url])=>[size,chrome.runtime.getURL(url)]))});})()");
        await Task.Delay(100);
        Assert((await Read("https://other-page.invalid/"))["iconUrl"]!.GetValue<string>() == pathIcon["iconUrl"]!.GetValue<string>(), "Absolute extension icon URLs were resolved twice");
        await EvaluateAsync("(async()=>{await chrome.action.setBadgeText({text:'7'});try{await chrome.action.setIcon({path:'missing-icon.png'});}catch{}})()");
        await Task.Delay(100);
        Assert((await Read("https://other-page.invalid/"))["text"]!.GetValue<string>() == "7", "An unavailable action icon discarded the badge state");
        Console.WriteLine("PASS: dynamic ImageData icons, badge text/colors/title, per-tab state and clearing");
        Console.WriteLine("PASS: absolute extension icon URLs and badge updates despite an unavailable icon");
    }
}
