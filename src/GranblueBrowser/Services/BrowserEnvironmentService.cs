using GranblueBrowser.Models;
using Microsoft.Web.WebView2.Core;

namespace GranblueBrowser.Services;

public sealed class BrowserEnvironmentService
{
    private readonly string _userDataDirectory;
    private readonly SettingsService _settings;
    private readonly bool _cacheEnabled;
    private readonly SemaphoreSlim _gate = new(1, 1);
    private CoreWebView2Environment? _environment;
    private bool _initialCacheClearDone;

    public BrowserEnvironmentService(string appDataDirectory, SettingsService settings)
    {
        _settings = settings;
        _cacheEnabled = settings.Current.LocalCacheEnabled;
        _userDataDirectory = Path.Combine(appDataDirectory, "WebView2");
    }

    public async Task<CoreWebView2Environment> GetAsync()
    {
        if (_environment is not null)
        {
            return _environment;
        }

        await _gate.WaitAsync();
        try
        {
            if (_environment is not null)
            {
                return _environment;
            }

            Directory.CreateDirectory(_userDataDirectory);
            var options = new CoreWebView2EnvironmentOptions
            {
                AdditionalBrowserArguments = CreateBrowserArguments(_settings.Current),
                AreBrowserExtensionsEnabled = true,
                ScrollBarStyle = CoreWebView2ScrollbarStyle.FluentOverlay
            };

            _environment = await CoreWebView2Environment.CreateWithOptionsAsync(
                browserExecutableFolder: null,
                userDataFolder: _userDataDirectory,
                options);

            return _environment;
        }
        finally
        {
            _gate.Release();
        }
    }

    public async Task ConfigureCacheAsync(CoreWebView2 webView)
    {
        if (_cacheEnabled) return;

        // Disable the HTTP cache before the first navigation, without discarding cookies.
        await webView.CallDevToolsProtocolMethodAsync("Network.setCacheDisabled", "{\"cacheDisabled\":true}");
        if (_initialCacheClearDone) return;

        await _gate.WaitAsync();
        try
        {
            if (_initialCacheClearDone) return;
            await webView.Profile.ClearBrowsingDataAsync(
                CoreWebView2BrowsingDataKinds.DiskCache | CoreWebView2BrowsingDataKinds.CacheStorage);
            _initialCacheClearDone = true;
        }
        finally { _gate.Release(); }
    }

    private static string CreateBrowserArguments(AppSettings settings) => settings.ProxyMode switch
    {
        ProxyMode.Direct => "--no-proxy-server",
        ProxyMode.Manual when IsValidProxy(settings.ManualProxy) => $"--proxy-server={settings.ManualProxy}",
        ProxyMode.Pac when IsValidPacUrl(settings.PacUrl) => $"--proxy-pac-url={settings.PacUrl}",
        _ => string.Empty
    };

    private static bool IsValidProxy(string value) =>
        Uri.TryCreate(value, UriKind.Absolute, out var uri) &&
        uri.Scheme is "http" or "https" or "socks4" or "socks5" &&
        !string.IsNullOrWhiteSpace(uri.Host);

    private static bool IsValidPacUrl(string value) =>
        Uri.TryCreate(value, UriKind.Absolute, out var uri) &&
        uri.Scheme is "http" or "https" && !string.IsNullOrWhiteSpace(uri.Host);
}
