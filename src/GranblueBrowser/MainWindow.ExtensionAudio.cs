using System.Text.Json;
using GranblueBrowser.Models;
using GranblueBrowser.Services;
using Microsoft.UI.Xaml.Controls;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser;

public sealed partial class MainWindow
{
    private readonly Dictionary<CoreWebView2, string> _audioMuteOwners = [];
    private readonly SemaphoreSlim _captureHelperGate = new(1, 1);
    private async Task EnsureCaptureHelperAsync()
    {
        await _captureHelperGate.WaitAsync();
        try { await CreateCaptureHelperAsync(); }
        finally { _captureHelperGate.Release(); }
    }

    private async Task CreateCaptureHelperAsync()
    {
        if (_captureBroker is not null) return;
        var view = new WebView2 { Width = 1, Height = 1, Opacity = 0, IsHitTestVisible = false, IsTabStop = false };
        RootGrid.Children.Add(view);
        try
        {
            await view.EnsureCoreWebView2Async(await AppServices.BrowserEnvironment.GetAsync());
            var folder = ExtensionCaptureBroker.Prepare(AppServices.ConfigurationDirectory);
            var installed = await view.CoreWebView2.Profile.AddBrowserExtensionAsync(folder);
            if (installed.Id != ExtensionCaptureBroker.ExtensionId) throw new InvalidOperationException("Host capture identity mismatch.");
            await installed.EnableAsync(true);
            var ready = new TaskCompletionSource<bool>();
            void Completed(CoreWebView2 sender, CoreWebView2NavigationCompletedEventArgs args) => ready.TrySetResult(args.IsSuccess);
            view.CoreWebView2.NavigationCompleted += Completed;
            try
            {
                view.CoreWebView2.Navigate($"chrome-extension://{installed.Id}/controller.html");
                if (!await ready.Task.WaitAsync(TimeSpan.FromSeconds(10))) throw new InvalidOperationException("Host capture helper failed to load.");
            }
            finally { view.CoreWebView2.NavigationCompleted -= Completed; }
            _captureHelperView = view;
            _captureBroker = new(view.CoreWebView2);
            _captureBroker.StatusChanged += (entry, info) =>
            {
                if (_extensionControllers.TryGetValue(entry.Id, out var controller))
                    controller.View.CoreWebView2.PostWebMessageAsJson(JsonSerializer.Serialize(new
                    { type = "grancypher:tab-audio", token = entry.ActionToken, captureInfo = info }));
            };
        }
        catch { view.Close(); RootGrid.Children.Remove(view); throw; }
    }

    private async Task<CoreWebView2?> FindAudioTabAsync(BrowserExtensionEntry entry, int id)
    {
        if (_audioTabs.TryGetValue(id, out var known)) return known;
        await EnsureCaptureHelperAsync();
        foreach (var view in new[] { PrimaryBrowser.CoreWebView, SecondaryBrowser.CoreWebView })
            if (view is not null && await _captureBroker!.GetTabIdAsync(view) is { } nativeId)
                _audioTabs[nativeId] = view;
        return _audioTabs.GetValueOrDefault(id);
    }

    private async Task HandleExtensionAudioAsync(BrowserExtensionEntry entry, CoreWebView2 core, JsonElement message)
    {
        object? value = null;
        string? error = null;
        try
        {
            switch (message.GetProperty("method").GetString())
            {
                case "states":
                    var states = new Dictionary<int, object>();
                    foreach (var tab in message.GetProperty("tabIds").EnumerateArray())
                        if (await FindAudioTabAsync(entry, tab.GetInt32()) is { } view)
                        {
                            if (!view.IsMuted) _audioMuteOwners.Remove(view);
                            object muteInfo = view.IsMuted
                                ? _audioMuteOwners.TryGetValue(view, out var owner)
                                    ? new { muted = true, reason = "extension", extensionId = owner }
                                    : new { muted = true, reason = "extension" }
                                : new { muted = false };
                            states[tab.GetInt32()] = new { audible = view.IsDocumentPlayingAudio, mutedInfo = muteInfo };
                        }
                    value = states;
                    break;
                case "setMute":
                    var target = await FindAudioTabAsync(entry, message.GetProperty("tabId").GetInt32()) ?? throw new InvalidOperationException("The requested tab is not a Grancypher page.");
                    var isMuted = message.GetProperty("isMuted").GetBoolean();
                    if (isMuted) _audioMuteOwners[target] = entry.ExtensionId; else _audioMuteOwners.Remove(target);
                    target.IsMuted = isMuted;
                    break;
                default:
                    await EnsureCaptureHelperAsync();
                    value = await _captureBroker!.ExecuteAsync(entry, message);
                    break;
            }
        }
        catch (Exception ex) { error = ex.Message; AppServices.Log($"Extension audio {message.GetProperty("method").GetString()}: {ex.Message}"); }
        core.PostWebMessageAsJson(JsonSerializer.Serialize(new { type = "grancypher:tab-audio", requestId = message.GetProperty("requestId").GetString(), value, error }));
    }
}
