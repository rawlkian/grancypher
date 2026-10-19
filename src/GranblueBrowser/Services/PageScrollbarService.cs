using System.Runtime.CompilerServices;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

internal static class PageScrollbarService
{
    private static readonly ConditionalWeakTable<CoreWebView2, object> Views = new();

    public static async Task RegisterAsync(CoreWebView2 core)
    {
        if (Views.TryGetValue(core, out _)) return;
        Views.Add(core, new object());
        core.NavigationCompleted += async (_, _) =>
        {
            try { await ApplyAsync(core, AppServices.Settings.Current.HidePageScrollbars); }
            catch (Exception ex) { AppServices.Log($"Could not apply webpage scrollbar visibility: {ex.Message}"); }
        };
        await ApplyAsync(core, AppServices.Settings.Current.HidePageScrollbars);
    }

    public static Task ApplyToAllAsync() => Task.WhenAll(Views.Select(pair =>
        ApplyAsync(pair.Key, AppServices.Settings.Current.HidePageScrollbars)));

    public static void Unregister(CoreWebView2 core) => Views.Remove(core);

    private static async Task ApplyAsync(CoreWebView2 core, bool hidden)
    {
        // Native rendering override: keep scrolling enabled without injecting JS,
        // overriding extension CSS, or changing document overflow/layout rules.
        await core.CallDevToolsProtocolMethodAsync("Emulation.setScrollbarsHidden",
            hidden ? "{\"hidden\":true}" : "{\"hidden\":false}");
    }
}
