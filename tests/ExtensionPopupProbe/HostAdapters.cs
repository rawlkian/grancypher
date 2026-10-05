using GranblueBrowser.Models;
using Microsoft.UI.Xaml;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

// Keep the real WinUI popup and native WebView2 handoff; isolate unrelated services.
internal static class AppServices
{
    public static ProbeSettings Settings { get; } = new();
    public static ProbeEnvironment BrowserEnvironment { get; } = new();
    public static ProbeExtensions Extensions { get; } = new();
    public static void Log(string message) => Console.WriteLine(message);
    public static void Debug(string message) => Console.WriteLine(message);
}
internal sealed class ProbeSettings
{
    public AppSettings Current { get; } = new();
    public void Save() { }
}
internal sealed class ProbeEnvironment
{
    public CoreWebView2Environment Environment { get; set; } = null!;
    public Task<CoreWebView2Environment> GetAsync() => Task.FromResult(Environment);
    public Task ConfigureCacheAsync(CoreWebView2 view) => Task.CompletedTask;
    public void ConfigureUserAgent(CoreWebView2 view) => BrowserUserAgentService.Apply(view, BrowserUserAgentMode.Default);
    public void AttachPopup(CoreWebView2NewWindowRequestedEventArgs request, CoreWebView2 popup) =>
        BrowserUserAgentService.AttachPopup(request, popup, BrowserUserAgentMode.Default);
}
internal sealed class ProbeExtensions
{
    public List<CoreWebView2> Views { get; } = [];
    public Task RegisterViewAsync(CoreWebView2 view) { Views.Add(view); return Task.CompletedTask; }
    public void UnregisterView(CoreWebView2 view) => Views.Remove(view);
}
internal static class AppearanceService
{
    public static void Apply(AppSettings settings, FrameworkElement root) { }
    public static void ApplyBackdrop(Window window, AppSettings settings) { }
    public static ElementTheme ResolveTheme(AppSettings settings) => ElementTheme.Light;
}
internal static class TarouCompatibilityService
{
    public const string MessageType = "probe";
    public static void RemoveTarouWindowMenus(object menus) { }
}
internal static class PageCustomizationService
{
    public static Task<string> RegisterInteractionSettingsAsync(CoreWebView2 view, bool enabled) => Task.FromResult("");
}
internal static class UserScriptService
{
    // Deliberately widen the initialization race that destroyed the opener.
    public static async Task RegisterAsync(CoreWebView2 view, object scripts) => await Task.Delay(300);
}
