using System.Text.Json;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;

internal sealed partial class ProbeForm
{
    private readonly List<Bookmark> ProbeBookmarks =
    [
        new() { Id = "folder-a", Title = "Games", IsFolder = true },
        new() { Id = "bookmark-a", ParentId = "folder-a", Title = "Granblue Wiki", Url = "https://gbf.wiki/", ShowInSidebar = false },
        new() { Id = "bookmark-b", Title = "Home", Url = "https://example.com/" }
    ];

    private async Task RunBookmarksProbeAsync(BrowserExtensionEntry entry)
    {
        var result = await EvaluateAsync("""
            (async()=>{
              const tree=await new Promise(resolve=>chrome.bookmarks.getTree(resolve));
              const folder=tree[0].children[0].children[0];
              const children=await chrome.bookmarks.getChildren(folder.id);
              const subtree=await chrome.bookmarks.getSubTree(folder.id);
              const found=await chrome.bookmarks.search('granblue wiki');
              const exact=await chrome.bookmarks.search({title:'Granblue Wiki',url:'https://gbf.wiki/'});
              const partial=await chrome.bookmarks.search({title:'Granblue'});
              const multiple=await chrome.bookmarks.get(['bookmark-b','bookmark-a']);
              let error;try{await chrome.bookmarks.get('missing');}catch(e){error=e.message;}
              const callbackError=await new Promise(resolve=>chrome.bookmarks.get('missing',value=>resolve({error:chrome.runtime.lastError?.message,undefined:value===undefined})));
              let writeError;try{await chrome.bookmarks.remove('bookmark-a');}catch(e){writeError=e.message;}
              return {tree,children,subtree,found,exact,partial,multiple,error,callbackError,writeError,lastErrorClear:chrome.runtime.lastError===undefined};
            })()
            """);
        Assert(result["tree"]![0]!["children"]![0]!["children"]!.AsArray().Count == 2, "Bookmark root order");
        Assert(result["children"]!.AsArray().Count == 1 && result["children"]![0]!["children"] is null, "Children are flat");
        Assert(result["subtree"]![0]!["children"]![0]!["id"]!.GetValue<string>() == "bookmark-a", "Subtree preserves folder structure");
        Assert(result["found"]!.AsArray().Count == 1 && result["exact"]!.AsArray().Count == 1 && result["partial"]!.AsArray().Count == 0, "Search query versus exact title/url");
        Assert(result["multiple"]![0]!["id"]!.GetValue<string>() == "bookmark-b", "get preserves requested ID order");
        Assert(result["error"]!.GetValue<string>().Contains("find bookmark") && result["callbackError"]!["undefined"]!.GetValue<bool>() && result["callbackError"]!["error"] is not null && result["lastErrorClear"]!.GetValue<bool>(), "Promise and callback error lifetime");
        Assert(result["writeError"]!.GetValue<string>().Contains("read-only"), "Writes must not reach unrelated Chromium store");
        ProbeBookmarks.Add(new Bookmark { Id = "live", Title = "Live update", Url = "https://live.example/" });
        Assert((await EvaluateAsync("chrome.bookmarks.search('Live update')")).AsArray().Count == 1, "Read fresh host bookmarks");
        entry.Permissions.Remove("bookmarks");
        Assert((await EvaluateAsync("chrome.bookmarks.getTree().then(()=>false,e=>e.message.includes('permission'))")).GetValue<bool>(), "Recheck permissions on every host request");
        entry.OptionalPermissions.Add("bookmarks");
        entry.GrantedOptionalPermissions.Add("bookmarks");
        Assert((await EvaluateAsync("chrome.bookmarks.get('live')")).AsArray().Count == 1, "Granted optional permission");
        entry.Permissions.Add("bookmarks");
        Console.WriteLine("Bookmark standard API: tree, children, subtree, search, get, callbacks, Promises, live reads and permissions passed.");
    }

    private async Task RunShortkeysAsync(string source)
    {
        ProbeBookmarks.RemoveAll(x => x.Id == "live");
        var service = new ExtensionService();
        await service.RegisterViewAsync(_view.CoreWebView2);
        var entry = await service.AddAsync(_view.CoreWebView2.Profile, source);
        var manager = _manager.CoreWebView2;
        manager.WebMessageReceived += (_, args) =>
        {
            using var document = JsonDocument.Parse(args.WebMessageAsJson);
            var message = document.RootElement;
            if (args.Source == $"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html" &&
                message.GetProperty("type").GetString() == "grancypher:bookmarks" && message.GetProperty("token").GetString() == entry.ActionToken)
                manager.PostWebMessageAsJson(ExtensionBookmarks.Reply(entry, ProbeBookmarks, message).ToJsonString());
        };
        var ready = new TaskCompletionSource<bool>();
        void Completed(object? sender, CoreWebView2NavigationCompletedEventArgs args) => ready.TrySetResult(args.IsSuccess);
        manager.NavigationCompleted += Completed;
        manager.Navigate($"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html");
        Assert(await ready.Task.WaitAsync(TimeSpan.FromSeconds(15)), "Shortkeys controller failed");
        manager.NavigationCompleted -= Completed;
        await NavigateAsync($"chrome-extension://{entry.ExtensionId}/options.html");
        await Task.Delay(1500);
        await RunBookmarksProbeAsync(entry);
        await EvaluateAsync("(()=>{Array.from(document.querySelectorAll('button')).find(e=>e.innerText.startsWith('Skip')).click();return true;})()");
        await Task.Delay(1000);
        await EvaluateAsync("(()=>{Array.from(document.querySelectorAll('button')).find(e=>e.innerText.includes('Create your first shortcut')).click();return true;})()");
        await Task.Delay(200);
        await EvaluateAsync("(()=>{Array.from(document.querySelectorAll('button')).find(e=>e.innerText.startsWith('Choose action')).click();return true;})()");
        await Task.Delay(200);
        await EvaluateAsync("(()=>{Array.from(document.querySelectorAll('*')).find(e=>e.children.length===0&&e.textContent.trim()==='Open bookmark in current tab').click();return true;})()");
        await Task.Delay(200);
        await EvaluateAsync("(()=>{Array.from(document.querySelectorAll('button')).find(e=>e.innerText.startsWith('Search bookmarks')).click();return true;})()");
        await Task.Delay(200);
        Assert((await EvaluateAsync("Array.from(document.querySelectorAll('*')).some(e=>e.children.length===0&&e.textContent.trim()==='Granblue Wiki')")).GetValue<bool>(), "Real Shortkeys bookmark picker is empty");
        Console.WriteLine("PASS: actual Shortkeys 5.0.1 bookmark picker displays host bookmark choices, with callback and Promise API support.");
    }
}
