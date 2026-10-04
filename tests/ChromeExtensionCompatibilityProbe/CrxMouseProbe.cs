using System.Text.Json;
using GranblueBrowser.Services;
using Microsoft.Web.WebView2.Core;

internal sealed partial class ProbeForm
{
    private async Task RunCrxMouseAsync(string directory)
    {
        var service = new ExtensionService();
        await service.RegisterViewAsync(_view.CoreWebView2);
        var entry = await service.AddAsync(_view.CoreWebView2.Profile, directory);
        await NavigateAsync("https://example.com/");
        await Task.Delay(1500);
        var manager = _manager.CoreWebView2;
        manager.Navigate($"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html");
        await Task.Delay(800);
        await EvaluateOnCoreAsync(manager, "(async()=>{const tab=(await chrome.tabs.query({})).find(t=>t.url==='https://example.com/');return chrome.runtime.sendMessage({type:'grancypher:extension-action',command:'target',token:" + JsonSerializer.Serialize(entry.ActionToken) + ",tab});})()");
        manager.Navigate($"chrome-extension://{entry.ExtensionId}/popup.html");
        await Task.Delay(2000);
        // Only seed the isolated test profile; never change the user's consent.
        await EvaluateOnCoreAsync(manager, "chrome.storage.sync.set({optedin:true,optInModalCompleted:true})");
        manager.Reload();
        await Task.Delay(2000);
        await NavigateAsync("https://example.com/");
        await Task.Delay(1500);
        Console.WriteLine("Crx popup: " + await EvaluateOnCoreAsync(manager, "({body:document.body.getBoundingClientRect().height,panel:document.querySelector('.crx-popup')?.getBoundingClientRect().height,cards:document.querySelectorAll('.popup-cursor-card').length})"));
        await EvaluateOnCoreAsync(manager, "document.querySelector('.popup-cursor-card').click()");
        await Task.Delay(1500);
        var cursor = await EvaluateAsync("document.body.style.cursor");
        Console.WriteLine("Crx cursor after popup click: " + cursor);
        Assert(cursor.GetValue<string>().StartsWith("url("), "CrxMouse cursor setting did not reach the content script");
        var childCursor = await EvaluateAsync("(()=>{const child=document.createElement('div');child.id='cursor-probe';child.style.cursor='pointer';document.body.append(child);return getComputedStyle(child).cursor;})()");
        Assert(childCursor.GetValue<string>() == "pointer", "Host changed the extension's CSS cascade on page controls");
        var image = await EvaluateAsync("new Promise(resolve=>{const url=document.body.style.cursor.match(/url\\([\"']?(.*?)[\"']?\\)/)[1];const image=new Image();image.onload=()=>resolve({width:image.width,height:image.height});image.onerror=()=>resolve('failed');image.src=url;})");
        Assert(image["width"]!.GetValue<int>() == 32, "Selected cursor image did not load");
        await EvaluateOnCoreAsync(manager, "document.querySelector('.popup-cursor-card').click()");
        await Task.Delay(700);
        Assert((await EvaluateAsync("document.body.style.cursor")).GetValue<string>() == "", "Custom cursor could not be cleared");
        Assert((await EvaluateAsync("getComputedStyle(document.querySelector('#cursor-probe')).cursor")).GetValue<string>() == "pointer", "Original page cursor was not restored");
        Console.WriteLine("PASS: real CrxMouse popup selection, cursor image load, standard CSS cascade and clearing");
    }
}
