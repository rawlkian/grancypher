using System.Text.Json;
using System.Text.Json.Nodes;
using GranblueBrowser.Models;
using Microsoft.UI.Windowing;
using Microsoft.UI.Xaml;
using Microsoft.Web.WebView2.Core;
using Windows.Graphics;
using WinRT.Interop;
using GranblueBrowser.Interop;
using System.Runtime.InteropServices;

namespace GranblueBrowser.Services;

internal static partial class BrowserPopupService
{
    private sealed record ExtensionWindow(Window Window, CoreWebView2 View, int Id, string Type, string? OwnerExtensionId = null);
    private static readonly Dictionary<int, ExtensionWindow> ExtensionWindows = [];
    internal static event Action<string, object?>? ExtensionWindowEvent;
    private static int? LastFocusedExtensionWindow;
    [DllImport("user32.dll")] private static extern nint GetForegroundWindow();

    private static void TrackExtensionWindow(ExtensionWindow window)
    {
        if (ExtensionWindows.ContainsKey(window.Id)) return;
        ExtensionWindows.Add(window.Id, window);
        window.Window.AppWindow.Changed += (_, args) =>
        {
            if (args.DidPositionChange || args.DidSizeChange || args.DidPresenterChange)
                ExtensionWindowEvent?.Invoke("onBoundsChanged", WindowSnapshot(window, null));
        };
        window.Window.Activated += (_, args) =>
        {
            if (args.WindowActivationState == WindowActivationState.Deactivated)
            {
                window.Window.DispatcherQueue.TryEnqueue(() =>
                {
                    var foreground = GetForegroundWindow();
                    if (ExtensionWindows.Count > 0 && !ExtensionWindows.Values.Any(w => WindowNative.GetWindowHandle(w.Window) == foreground))
                        ExtensionWindowEvent?.Invoke("onFocusChanged", -1);
                });
                return;
            }
            LastFocusedExtensionWindow = window.Id;
            ExtensionWindowEvent?.Invoke("onFocusChanged", window.Id);
        };
        window.Window.Closed += (_, _) =>
        {
            ExtensionWindows.Remove(window.Id);
            if (LastFocusedExtensionWindow == window.Id) LastFocusedExtensionWindow = null;
            ExtensionWindowEvent?.Invoke("onRemoved", window.Id);
        };
    }

    private static JsonObject WindowSnapshot(ExtensionWindow window, JsonElement? tab)
    {
        var app = window.Window.AppWindow;
        var hwnd = WindowNative.GetWindowHandle(window.Window);
        var scale = WindowInterop.GetDpiScale(hwnd);
        var presenter = app.Presenter as OverlappedPresenter;
        var result = new JsonObject
        {
            ["id"] = window.Id, ["type"] = window.Type,
            ["focused"] = GetForegroundWindow() == hwnd,
            ["incognito"] = false, ["alwaysOnTop"] = presenter?.IsAlwaysOnTop ?? false,
            ["state"] = presenter?.State switch { OverlappedPresenterState.Maximized => "maximized", OverlappedPresenterState.Minimized => "minimized", _ => "normal" },
            ["left"] = (int)Math.Round(app.Position.X / scale), ["top"] = (int)Math.Round(app.Position.Y / scale),
            ["width"] = (int)Math.Round(app.Size.Width / scale), ["height"] = (int)Math.Round(app.Size.Height / scale)
        };
        if (tab is { ValueKind: JsonValueKind.Object } value) result["tabs"] = new JsonArray(JsonNode.Parse(value.GetRawText()));
        return result;
    }

    // Native Chromium tab/window identities are retained so windows results can
    // be passed straight to tabs.get/query/sendMessage without identity translation.
    internal static async Task<JsonObject> HandleExtensionWindowRequestAsync(BrowserExtensionEntry entry, JsonElement request,
        Window owner, CoreWebView2 ownerView, Func<CoreWebView2, Task<JsonElement>> resolveTab)
    {
        var reply = new JsonObject { ["type"] = "grancypher:windows", ["token"] = entry.ActionToken,
            ["requestId"] = request.GetProperty("requestId").GetString() };
        try
        {
            var requestToken = request.GetProperty("token").GetString();
            if (!entry.Enabled || !entry.IsLoaded || !AppServices.Settings.Current.ChromeExtensionsEnabled || requestToken != entry.ActionToken)
                throw new InvalidOperationException("Extension is disabled.");
            var ownerTab = await resolveTab(ownerView);
            var ownerId = ownerTab.GetProperty("windowId").GetInt32();
            TrackExtensionWindow(new(owner, ownerView, ownerId, "normal"));
            var method = request.GetProperty("method").GetString();
            var args = request.GetProperty("args");
            var options = args.GetArrayLength() > 0 ? args[0] : JsonSerializer.SerializeToElement(new { });
            var currentId = request.TryGetProperty("currentWindowId", out var current) && current.TryGetInt32(out var id) && ExtensionWindows.ContainsKey(id) ? id : ownerId;
            if (request.TryGetProperty("background", out var background) && background.GetBoolean()) currentId = LastFocusedExtensionWindow ?? ownerId;
            bool Populate(JsonElement info) => info.ValueKind == JsonValueKind.Object && info.TryGetProperty("populate", out var p) && p.GetBoolean();
            async Task<JsonObject> Snapshot(ExtensionWindow w, bool populate) => WindowSnapshot(w, populate ? await resolveTab(w.View) : null);
            ExtensionWindow Find(int windowId) => ExtensionWindows.GetValueOrDefault(windowId == -2 ? currentId : windowId)
                ?? throw new InvalidOperationException($"No window with id: {windowId}.");
            if (method == "create")
            {
                if (options.ValueKind != JsonValueKind.Object) throw new ArgumentException("Window create data must be an object.");
                foreach (var property in options.EnumerateObject())
                    if (property.Name is not ("url" or "type" or "width" or "height" or "left" or "top" or "focused" or "state"))
                        throw new NotSupportedException($"Window creation property '{property.Name}' is not supported.");
                var type = options.TryGetProperty("type", out var t) ? t.GetString()! : "normal";
                if (type is not ("normal" or "popup")) throw new NotSupportedException("Only normal and popup windows are supported.");
                var url = options.TryGetProperty("url", out var u) ? u : JsonSerializer.SerializeToElement("about:blank");
                if (url.ValueKind == JsonValueKind.Array)
                {
                    if (url.GetArrayLength() != 1) throw new NotSupportedException("Only one tab per new window is supported.");
                    url = url[0];
                }
                if (url.ValueKind != JsonValueKind.String) throw new ArgumentException("Window URL must be a string.");
                var uri = new Uri(new Uri($"chrome-extension://{entry.ExtensionId}/"), url.GetString()!);
                if (uri.Scheme is not ("http" or "https" or "chrome-extension" or "about")) throw new ArgumentException("Unsupported window URL scheme.");
                var popup = new BrowserPopupWindow("Grancypher · " + entry.Name, false);
                OpenWindows.Add(popup);
                popup.Closed += (_, _) => OpenWindows.Remove(popup);
                try
                {
                    await popup.InitializeAsync(await AppServices.BrowserEnvironment.GetAsync());
                    var tab = await resolveTab(popup.WebView);
                    if (!entry.Enabled || !entry.IsLoaded || !AppServices.Settings.Current.ChromeExtensionsEnabled || requestToken != entry.ActionToken)
                        throw new InvalidOperationException("Extension is disabled.");
                    var host = new ExtensionWindow(popup, popup.WebView, tab.GetProperty("windowId").GetInt32(), type, entry.ExtensionId);
                    TrackExtensionWindow(host);
                    ApplyWindowChanges(host, options, creating: true);
                    popup.WebView.Navigate(uri.AbsoluteUri);
                    if (!options.TryGetProperty("focused", out var focused) || focused.GetBoolean()) FocusExtensionWindow(host);
                    else popup.AppWindow.Show(false);
                    reply["value"] = await Snapshot(host, true);
                    // Broadcast geometry only. Tab URL/title visibility is
                    // determined separately for each requesting extension.
                    ExtensionWindowEvent?.Invoke("onCreated", WindowSnapshot(host, null));
                }
                catch { popup.Close(); throw; }
            }
            else if (method == "getAll")
            {
                var windows = new JsonArray();
                foreach (var window in ExtensionWindows.Values.ToArray())
                {
                    if (options.ValueKind == JsonValueKind.Object && options.TryGetProperty("windowTypes", out var types) &&
                        !types.EnumerateArray().Any(x => x.GetString() == window.Type)) continue;
                    windows.Add(await Snapshot(window, Populate(options)));
                }
                reply["value"] = windows;
            }
            else
            {
                var windowId = method switch
                {
                    "getCurrent" => currentId,
                    "getLastFocused" => LastFocusedExtensionWindow ?? ownerId,
                    _ => options.GetInt32()
                };
                var window = Find(windowId);
                if (method == "remove") { window.Window.Close(); reply["value"] = null; }
                else if (method == "update") { ApplyWindowChanges(window, args[1]); reply["value"] = await Snapshot(window, false); }
                else if (method is "get" or "getCurrent" or "getLastFocused")
                    reply["value"] = await Snapshot(window, Populate(method == "get" && args.GetArrayLength() > 1 ? args[1] : options));
                else throw new NotSupportedException("Unsupported window method.");
            }
        }
        catch (Exception ex) { reply["error"] = ex.Message; }
        return reply;
    }

    private static void ApplyWindowChanges(ExtensionWindow window, JsonElement options, bool creating = false)
    {
        var app = window.Window.AppWindow;
        var scale = WindowInterop.GetDpiScale(WindowNative.GetWindowHandle(window.Window));
        int Read(string name, int fallback) => options.TryGetProperty(name, out var v) ? (int)Math.Round(v.GetInt32() * scale) : fallback;
        foreach (var property in options.EnumerateObject())
            if (property.Name is not ("width" or "height" or "left" or "top" or "focused" or "state") &&
                !(creating && property.Name is "url" or "type"))
                throw new NotSupportedException($"Window update property '{property.Name}' is not supported.");
        var width = Read("width", app.Size.Width); var height = Read("height", app.Size.Height);
        if (width <= 0 || height <= 0) throw new ArgumentException("Window dimensions must be positive.");
        if (options.TryGetProperty("state", out var state) && state.GetString() is not ("normal" or "minimized" or "maximized"))
            throw new NotSupportedException("Unsupported window state.");
        if (state.ValueKind == JsonValueKind.String && state.GetString() != "normal" &&
            new[] { "left", "top", "width", "height" }.Any(name => options.TryGetProperty(name, out _)))
            throw new ArgumentException("Non-normal window states cannot be combined with bounds.");
        if (options.TryGetProperty("focused", out var requestedFocus)) _ = requestedFocus.GetBoolean();
        app.MoveAndResize(new RectInt32(Read("left", app.Position.X), Read("top", app.Position.Y), width, height));
        if (app.Presenter is OverlappedPresenter presenter && options.TryGetProperty("state", out state))
            switch (state.GetString()) { case "normal": presenter.Restore(); break; case "minimized": presenter.Minimize(); break; case "maximized": presenter.Maximize(); break; }
        if (options.TryGetProperty("focused", out var focus) && focus.GetBoolean()) FocusExtensionWindow(window);
    }

    private static void FocusExtensionWindow(ExtensionWindow window)
    {
        window.Window.Activate();
        WindowInterop.SetVisible(WindowNative.GetWindowHandle(window.Window), true);
    }
}
