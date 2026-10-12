using System.Text.Json;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private sealed record ExtensionController(WebView2 View, string Folder);
    private readonly Dictionary<string, ExtensionController> _extensionControllers = [];
    private readonly SemaphoreSlim _extensionControllerGate = new(1, 1);
    private bool _extensionHostClosed;
    private bool _extensionWindowEventsRegistered;
    private WebView2? _captureHelperView;
    private ExtensionCaptureBroker? _captureBroker;
    private readonly Dictionary<int, CoreWebView2> _audioTabs = [];

    private async Task RefreshExtensionControllersAsync()
    {
        if (_extensionHostClosed) return;
        if (!_extensionWindowEventsRegistered)
        {
            BrowserPopupService.ExtensionWindowEvent += OnExtensionWindowEvent;
            _extensionWindowEventsRegistered = true;
        }
        await _extensionControllerGate.WaitAsync();
        try
        {
            if (_extensionHostClosed) return;
            var entries = AppServices.Settings.Current.Extensions.Where(x => !ExtensionService.IsTarou(x) && ExtensionService.IsEffective(x)).ToArray();
            if (entries.Length > 0) await EnsureCaptureHelperAsync();
            if (_captureBroker is not null) await _captureBroker.StopDisabledAsync();
            foreach (var id in _extensionControllers.Keys.ToArray())
            {
                if (entries.Any(x => x.Id == id && x.LoadedFolderPath == _extensionControllers[id].Folder)) continue;
                var controller = _extensionControllers[id];
                controller.View.Close();
                RootGrid.Children.Remove(controller.View);
                _extensionControllers.Remove(id);
            }
            foreach (var entry in entries)
            {
                if (_extensionControllers.ContainsKey(entry.Id)) continue;
                var view = new WebView2 { Width = 1, Height = 1, Opacity = 0, IsHitTestVisible = false, IsTabStop = false };
                RootGrid.Children.Add(view);
                try
                {
                    await view.EnsureCoreWebView2Async(await AppServices.BrowserEnvironment.GetAsync());
                    if (_extensionHostClosed) throw new ObjectDisposedException(nameof(MainWindow));
                    view.CoreWebView2.Settings.IsStatusBarEnabled = false;
                    view.CoreWebView2.NewWindowRequested += BrowserPopupService.OnNewWindowRequested;
                    view.CoreWebView2.WebMessageReceived += async (sender, args) => await OnExtensionActionMessageAsync(entry, args, sender);
                    var url = $"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html";
                    // EnableAsync may return before the extension resource loader
                    // is ready. Wait for a successful navigation, with bounded retries.
                    for (var attempt = 0; attempt < 3; attempt++)
                    {
                        var ready = new TaskCompletionSource<bool>();
                        void Completed(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs args) => ready.TrySetResult(args.IsSuccess);
                        view.CoreWebView2.NavigationCompleted += Completed;
                        bool success;
                        try { view.CoreWebView2.Navigate(url); success = await ready.Task.WaitAsync(TimeSpan.FromSeconds(5)); }
                        finally { view.CoreWebView2.NavigationCompleted -= Completed; }
                        if (success) break;
                        if (attempt == 2) throw new InvalidOperationException("插件界面尚未就绪，请重新加载插件。");
                        await Task.Delay(200);
                    }
                    _extensionControllers[entry.Id] = new ExtensionController(view, entry.LoadedFolderPath);
                }
                catch (Exception ex)
                {
                    view.Close();
                    RootGrid.Children.Remove(view);
                    AppServices.Log($"Extension controller failed: {entry.Name}: {ex.Message}");
                }
            }
        }
        finally { _extensionControllerGate.Release(); }
        StartExtensionVisualUpdates();
    }

    private async Task<JsonElement> ExecuteExtensionAsync(BrowserExtensionEntry entry, string expression)
    {
        await RefreshExtensionControllersAsync();
        if (!_extensionControllers.TryGetValue(entry.Id, out var controller)) throw new InvalidOperationException("插件界面尚未就绪，请重新加载插件。");
        var variable = "grancypher" + Guid.NewGuid().ToString("N");
        await controller.View.CoreWebView2.ExecuteScriptAsync($$$"""
            (async()=>{try{globalThis['{{{variable}}}']=JSON.stringify({ok:true,value:await ({{{expression}}})});}
            catch(error){globalThis['{{{variable}}}']=JSON.stringify({ok:false,error:String(error)});}})();
            """);
        for (var attempt = 0; attempt < 600; attempt++)
        {
            var json = await controller.View.CoreWebView2.ExecuteScriptAsync($"globalThis['{variable}'] ?? null");
            if (json != "null")
            {
                await controller.View.CoreWebView2.ExecuteScriptAsync($"delete globalThis['{variable}']");
                using var document = JsonDocument.Parse(JsonSerializer.Deserialize<string>(json)!);
                var result = document.RootElement;
                if (!result.GetProperty("ok").GetBoolean()) throw new InvalidOperationException(result.GetProperty("error").GetString());
                return result.TryGetProperty("value", out var value) ? value.Clone() : JsonSerializer.SerializeToElement((object?)null);
            }
            await Task.Delay(50);
        }
        throw new TimeoutException("插件操作超时。");
    }

    private async Task<string> GetExtensionPopupAsync(BrowserExtensionEntry entry)
    {
        await EnsureCaptureHelperAsync();
        var tabId = ActiveBrowser.CoreWebView is { } view ? await _captureBroker!.GetTabIdAsync(view) : null;
        var result = await ExecuteExtensionAsync(entry, $$"""
            (async()=>{
              const tabs=await chrome.tabs.query({});const tab=tabs.find(t=>t.id==={{JsonSerializer.Serialize(tabId)}});
              return (chrome.action || chrome.browserAction || chrome.pageAction)?.getPopup(tab?{tabId:tab.id}:{}) ?? '';
            })()
            """);
        return result.ValueKind == JsonValueKind.String ? result.GetString() ?? string.Empty : entry.PopupPage;
    }

    private async Task<JsonElement> SetExtensionTargetAsync(BrowserExtensionEntry entry)
    {
        await EnsureCaptureHelperAsync();
        var tabId = ActiveBrowser.CoreWebView is { } view ? await _captureBroker!.GetTabIdAsync(view) : null;
        var token = JsonSerializer.Serialize(entry.ActionToken);
        var result = await ExecuteExtensionAsync(entry, $$"""
            (async()=>{
              const tab=(await chrome.tabs.query({})).find(t=>t.id==={{JsonSerializer.Serialize(tabId)}});
              if(tab){globalThis.__grancypherSetActionTarget(tab);await chrome.runtime.sendMessage({type:'grancypher:extension-action',token:{{token}},command:'target',tab}).catch(()=>null);}
              return tab;
            })()
            """);
        if (result.ValueKind == JsonValueKind.Object && ActiveBrowser.CoreWebView is { } core)
            _audioTabs[result.GetProperty("id").GetInt32()] = core;
        return result;
    }

    private async Task TriggerExtensionActionAsync(BrowserExtensionEntry entry)
    {
        var target = await SetExtensionTargetAsync(entry);
        var token = JsonSerializer.Serialize(entry.ActionToken);
        await ExecuteExtensionAsync(entry, $$"""
            (async()=>{
              const tab={{target.GetRawText()}} || {};
              return chrome.runtime.sendMessage({type:'grancypher:extension-action',token:{{token}},command:'click',tab});
            })()
            """);
    }

    private async Task<string> GetExtensionSidePanelAsync(BrowserExtensionEntry entry, JsonElement options, bool actionClick)
    {
        var result = await ExecuteExtensionAsync(entry,
            $"globalThis.__grancypherResolveSidePanel({options.GetRawText()}, {(actionClick ? "true" : "false")})");
        return result.ValueKind == JsonValueKind.String ? result.GetString() ?? string.Empty : string.Empty;
    }

    private Task OpenExtensionSidePanelAsync(BrowserExtensionEntry entry, string page) =>
        BrowserPopupService.OpenUrlAsync(GetExtensionPageUri(entry, page).AbsoluteUri,
            $"Grancypher · {entry.Name}", reuse: true);

    private async Task OnExtensionActionMessageAsync(BrowserExtensionEntry entry, CoreWebView2WebMessageReceivedEventArgs args, CoreWebView2 core)
    {
        try
        {
            if (!ExtensionService.IsEffective(entry) || args.Source != $"chrome-extension://{entry.ExtensionId}/grancypher-compat/controller.html") return;
            using var document = JsonDocument.Parse(args.WebMessageAsJson);
            var message = document.RootElement;
            if (message.ValueKind == JsonValueKind.Object && message.TryGetProperty("type", out var windowType) &&
                windowType.GetString() == "grancypher:windows" && message.TryGetProperty("token", out var windowToken) &&
                windowToken.GetString() == entry.ActionToken && ActiveBrowser.CoreWebView is { } ownerView)
            {
                var reply = await BrowserPopupService.HandleExtensionWindowRequestAsync(entry, message, this, ownerView,
                    view => ResolveExtensionWindowTabAsync(entry, view));
                if (!_extensionHostClosed) core.PostWebMessageAsJson(reply.ToJsonString());
                return;
            }
            if (message.TryGetProperty("type", out var audioType) && audioType.GetString() == "grancypher:tab-audio" &&
                message.TryGetProperty("token", out var audioToken) && audioToken.GetString() == entry.ActionToken)
            {
                await HandleExtensionAudioAsync(entry, core, message);
                return;
            }
            if (message.TryGetProperty("type", out var bookmarkType) && bookmarkType.GetString() == "grancypher:bookmarks" &&
                message.TryGetProperty("token", out var bookmarkToken) && bookmarkToken.GetString() == entry.ActionToken)
            {
                core.PostWebMessageAsJson(ExtensionBookmarks.Reply(entry, AppServices.Settings.Current.Bookmarks, message).ToJsonString());
                return;
            }
            if (message.TryGetProperty("type", out var portType) && portType.GetString() == "grancypher:userscript-port" &&
                message.TryGetProperty("token", out var portToken) && portToken.GetString() == entry.ActionToken)
            {
                await AppServices.Extensions.DeliverUserScriptPortAsync(message.GetProperty("portId").GetString()!,
                    message.GetProperty("message"), message.GetProperty("closed").GetBoolean());
                return;
            }
            if (message.ValueKind != JsonValueKind.Object ||
                !message.TryGetProperty("type", out var type) || type.GetString() != "grancypher:extension-action" ||
                !message.TryGetProperty("token", out var token) || token.GetString() != entry.ActionToken) return;
            var command = message.GetProperty("command").GetString();
            if (command == "state")
            {
                await ApplyExtensionVisualAsync(entry, message.GetProperty("state"));
                return;
            }
            if (command == "sidePanel")
            {
                var options = message.TryGetProperty("options", out var requested) && requested.ValueKind == JsonValueKind.Object
                    ? requested : JsonSerializer.SerializeToElement(new { });
                var panel = await GetExtensionSidePanelAsync(entry, options, actionClick: false);
                if (!string.IsNullOrWhiteSpace(panel)) await OpenExtensionSidePanelAsync(entry, panel);
                return;
            }
            var page = command switch
            {
                "popup" => await GetExtensionPopupAsync(entry),
                "options" => entry.OptionsPage,
                _ => string.Empty
            };
            if (!string.IsNullOrWhiteSpace(page)) await OpenExtensionPageAsync(entry, page, command == "popup");
        }
        catch (Exception ex) { AppServices.Log($"Extension UI request failed: {ex.Message}"); StatusText.Text = ex.Message; }
    }

    private async Task<JsonElement> ForwardExtensionUserScriptMessageAsync(BrowserExtensionEntry entry, JsonElement request)
    {
        if (!ExtensionService.IsEffective(entry) || !entry.AllowUserScripts) throw new InvalidOperationException("User script permission is disabled");
        return await ExecuteExtensionAsync(entry, ExtensionUserScriptRuntime.BuildNativeMessageExpression(request, entry.ActionToken));
    }

    private async Task<JsonElement> ResolveExtensionWindowTabAsync(BrowserExtensionEntry entry, CoreWebView2 view)
    {
        await EnsureCaptureHelperAsync();
        var id = await _captureBroker!.GetTabIdAsync(view) ?? throw new InvalidOperationException("Window tab is not ready.");
        return await ExecuteExtensionAsync(entry, $"globalThis.__grancypherGetWindowTab({id})");
    }

    private void OnExtensionWindowEvent(string name, object? value)
    {
        if (_extensionHostClosed) return;
        foreach (var entry in AppServices.Settings.Current.Extensions.Where(ExtensionService.IsEffective))
            if (_extensionControllers.TryGetValue(entry.Id, out var controller))
                try { controller.View.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(new
                { type = "grancypher:windows", token = entry.ActionToken, @event = name, value })); }
                catch (Exception ex) { AppServices.Debug($"Window event delivery failed: {ex.Message}"); }
    }
}
